#include "../dev_input.h"
#include "../reforge_fx.h"
#include "../newcomer.h"
#include "../reforge_sky.h"
#include "../reforge_trails.h"
#include "../gfxsettings.h"
#include "../display_layout.h"
#include "../fmtlib/printf.h"
#include "glapi.h"
#ifdef UA_VR_ENABLED
#include "../vr/vr.h" // perf sub-timers
#endif
#include "../common/inorder.h"
#include <SDL2/SDL_image.h>

#if defined(__APPLE__) && defined(__MACH__)
#include <stack>
#include <algorithm>
#else
#include <queue>
#include <stack>
#include <algorithm>
#endif

#include <cstring>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include "gfx.h"
#include "../display_modes.h"
#include "../render_scale.h"
#include "../screen_sync.h"
#include "../frame_limit.h"
#include "fade_shape.h"
#include "fill_clip.h"
#include "../game_clock.h"
#include "gfx_glow.h"
#include "atmos.h"
#include "../utils.h"
#include "common/common.h"
#include "../ini.h"
#include <atomic>

extern std::atomic<int> g_statsShaderFailures; // main.cpp (anonymous usage stats)
#include "../gui/root.h"
#include "../title_picture.h"
#include "../backdrop.h"
#include "../bitmap.h"
#include "../ilbm.h"
#include "../log.h"
#include "../font.h"
#include "inivals.h"
#include "glfuncs.h"
#include "tform.h"
#include "perf.h"

// Every SDL blit of this file goes through these: a blit into the 2D layer with a blend mode other than
// NONE is destination-dependent, and the tiles it touched are never composed by the window/map reuse
// (GFXEngine::NoteBlit). They behave exactly like SDL_UpperBlit / SDL_UpperBlitScaled otherwise.
namespace GFX { int UaBlit(SDL_Surface *s, const SDL_Rect *sr, SDL_Surface *d, SDL_Rect *dr);
                int UaBlitScaled(SDL_Surface *s, const SDL_Rect *sr, SDL_Surface *d, SDL_Rect *dr); }
#undef SDL_BlitSurface
#define SDL_BlitSurface GFX::UaBlit
#undef SDL_BlitScaled
#define SDL_BlitScaled GFX::UaBlitScaled

namespace GFX
{   
GFXEngine GFXEngine::Instance;
static bool s_keepModeFile = false;
void KeepModeFile(bool keep) { s_keepModeFile = keep; }
bool ModeFileKept() { return s_keepModeFile; }

int GFXEngine::can_srcblend;
int GFXEngine::can_destblend;
int GFXEngine::can_stippling;
uint32_t GFXEngine::FpsMaxTicks = 1000/60;
uint32_t GFXEngine::FpsMaxHz = 60;
bool GFXEngine::FpsCapFollowsDisplay = false;
uint32_t GFXEngine::FpsScreenHz = 0;

SDL_PixelFormat *GFXEngine::_pixfmt = NULL;
GLint GFXEngine::_glPixfmt, GFXEngine::_glPixtype;
bool GFXEngine::_staticInited = false;

const std::array<vec3d, 8> GFXEngine::_clrEff 
{   vec3d(1.0,  1.0,  1.0)
,   vec3d(1.21, 0.0,  0.29)
,   vec3d(0.13, 0.43, 2.17)
,   vec3d(0.0,  1.60, 1.60)
,   vec3d(1.0,  1.0,  1.0)
,   vec3d(0.57, 0.59, 0.59)
,   vec3d(1.4,  1.08,  1.12)
,   vec3d(0.3,  0.60, 0.7)};

std::vector<TGFXDeviceInfo> GFXEngine::_devices
{
    TGFXDeviceInfo("Opengl", "<primary>")         
};

// Allocates a 2D texture with no initial data. Its texels are then UNDEFINED:
// Apple's GL hands back zeros, but Windows drivers commonly hand back recycled
// video memory (old frames, old textures). Anything sampled from such a
// texture before every texel was written shows that garbage.
//
// Dev aid: UA_GL_UNDEFINED_TEX=1 fills these allocations with noise instead,
// so a Mac run shows exactly what such a driver would show.
// UA_GL_UNDEFINED_TEX=check leaves the allocations alone and logs, for the 2D
// screen and text layers, how many texels of the new texture are not zero
// (CheckNewLayerTexture), which measures what the real driver hands back.
// Inert unless set.
static int UndefinedTexMode()
{
    static int mode = -1;
    if ( mode < 0 )
    {
        const char *v = getenv("UA_GL_UNDEFINED_TEX");
        if ( !v || !v[0] || v[0] == '0' )
            mode = 0;
        else if ( !strcmp(v, "check") )
            mode = 2;
        else
            mode = 1;
    }
    return mode;
}

// UA_GL_UNDEFINED_TEX=check: read the bound, just allocated texture back.
static void CheckNewLayerTexture(const char *what, int w, int h)
{
#ifndef UA_GLES
    if ( UndefinedTexMode() != 2 || w <= 0 || h <= 0 )
        return;
    std::vector<uint32_t> px((size_t)w * h);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    size_t nz = 0;
    for ( uint32_t p : px )
        if ( p )
            nz++;
    fmt::printf("gfx: UA_GL_UNDEFINED_TEX=check: new %s texture %dx%d: %d of %d texels not zero\n",
                what, w, h, (int)nz, (int)px.size());
#else
    (void)what; (void)w; (void)h;
#endif
}

static void TexImageNoData(GLint internalFmt, int w, int h, GLenum fmt, GLenum type)
{
    const bool poison = UndefinedTexMode() == 1;

    if ( poison && w > 0 && h > 0 && (fmt == GL_RGBA || fmt == GL_BGRA) )
    {
        // Every pixel format reaching here is 4 bytes per pixel.
        std::vector<uint32_t> noise((size_t)w * h);
        uint32_t x = 0x9E3779B9u ^ (uint32_t)(w * 73856093) ^ (uint32_t)(h * 19349663);
        for ( uint32_t &px : noise )
        {
            x ^= x << 13; x ^= x >> 17; x ^= x << 5;
            px = x;
        }
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        glTexImage2D(GL_TEXTURE_2D, 0, internalFmt, w, h, 0, fmt, type, noise.data());
        fmt::printf("gfx: UA_GL_UNDEFINED_TEX: %dx%d texture allocated with noise\n", w, h);
        return;
    }

    glTexImage2D(GL_TEXTURE_2D, 0, internalFmt, w, h, 0, fmt, type, NULL);
}

// (Re)allocates the bound texture as a copy of a 2D layer's CPU surface. The
// screen and text layers are blended over the whole window but afterwards only
// get partial uploads (dirty text rects, written tiles), so their texture must
// start out holding the surface's own (cleared) pixels. Allocating them with
// no data left the texels undefined: after a resolution change the text layer
// showed the driver's recycled video memory (garbled menus and loading screens
// on Windows; Apple's GL zero-fills, so Macs never showed it).
static void TexImageFromSurface(SDL_Surface *s, GLenum fmt, GLenum type)
{
    glPixelStorei(GL_UNPACK_ROW_LENGTH, s->pitch / s->format->BytesPerPixel);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, s->w, s->h, 0, fmt, type, s->pixels);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
}


bool TRenderNode::CompareSolid(TRenderNode *a, TRenderNode *b)
{
    // grouped by texture (common/inorder.h); queued nodes always have a mesh
    return Common::TexOrderLess(a, b);
}

bool TRenderNode::CompareTransparent(TRenderNode* a, TRenderNode* b)
{
    // back to front, NaN distances last (common/inorder.h)
    return Common::DistanceOrderGreater(a, b);
}

bool TRenderNode::CompareDistance(TRenderNode* a, TRenderNode* b)
{
    return a->Distance < b->Distance;
}

bool TRenderParams::operator==(const TRenderParams &b)
{
    if (Flags != b.Flags)
        return false;

    if (Pbr != b.Pbr)
        return false;

    if (Flags & RFLAGS_DYNAMIC_TEXTURE)
        return TexSource->IsSameRes( b.TexSource );

    return Tex == b.Tex;
}

void GFXEngine::StaticInit()
{
    if (_staticInited)
        return;

    _staticInited = true;
    
#ifdef UA_GLES
    // GLES has no BGRA upload format in core: keep every SDL surface in RGBA
    // byte order (ABGR8888 on little endian) and upload as GL_RGBA. Android has
    // no SDL video subsystem to ask for the display format anyway.
    _pixfmt = SDL_AllocFormat( SDL_PIXELFORMAT_ABGR8888 );
    _glPixfmt = GL_RGBA;
    _glPixtype = GL_UNSIGNED_BYTE;
    return;
#endif

    SDL_DisplayMode curr;
    SDL_GetCurrentDisplayMode(0, &curr);
    
    switch(curr.format)
    {
        case SDL_PIXELFORMAT_RGB888:
        case SDL_PIXELFORMAT_ARGB8888:
            _pixfmt = SDL_AllocFormat( SDL_PIXELFORMAT_ARGB8888 );
            _glPixfmt = GL_BGRA;
            _glPixtype = GL_UNSIGNED_BYTE;
            break;
        
        case SDL_PIXELFORMAT_BGR888:
        case SDL_PIXELFORMAT_ABGR8888:
        default:
            _pixfmt = SDL_AllocFormat( SDL_PIXELFORMAT_ABGR8888 );
            _glPixfmt = GL_RGBA;
            _glPixtype = GL_UNSIGNED_BYTE;
            break;
    }
}

GFXEngine::GFXEngine()
{
    for(TileMap *&t : _tiles)
        t = NULL;
    
    for(SDL_Color &c : _palette)
        c = {0, 0, 0, 0};
    
    _forcesoftcursor = 0;
    _field_38 = 0;
    _txt16bit = 0;
    _use_simple_d3d = 0;
    _disable_lowres = 0;
    _export_window_mode = 0;
    _flags = 0;

    _dither = 0;
    _filter = 0;
    _antialias = 0;
    _alpha = 255;
    _zbuf_when_tracy = 0;
    _colorkey = 0;

    _sceneBeginned = 0;

    _corrIW = _corrW = 1.0;
    _corrIH = _corrH = 1.0;

    _solidFont = true;
    
    _setFrustumClip(1.0, 8192.0);
    
    _normClr = vec3d(1.0, 1.0, 1.0);
    _invClr = vec3d(0.0, 0.0, 0.0);
}

std::string read_guid(const std::string &filename)
{
    FSMgr::FileHandle *fil = uaOpenFileAlloc(filename, "r");
    if ( !fil )
        return "";
    
    std::string guid;
    fil->ReadLine(&guid);
    delete fil;
    return guid;
}

bool out_guid_to_file(const std::string &filename, const std::string &name)
{
    FSMgr::FileHandle *fil = uaOpenFileAlloc(filename, "w");
    if ( !fil )
        return false;
    
    fil->puts(name);
    delete fil;
    return true;
}

void out_yes_no_status(const char *filename, int val)
{
    FSMgr::FileHandle *fil = uaOpenFileAlloc(filename, "w");
    if ( fil )
    {
        if ( val )
            fil->puts("yes");
        else
            fil->puts("no");
        delete fil;
    }
}

int GFXEngine::TextWidth(const std::string &text)
{
    if ( !_font.ttfFont )
        return -1;
    const int fb = FallbackFor(text);
    TTF_Font *f = fb >= 0 ? _fbFont[fb] : _font.ttfFont;
    int cx = 0, cy = 0;
    if ( TTF_SizeUTF8(f, text.c_str(), &cx, &cy) != 0 )
        return -1;
    return cx;
}

// the code points of a UTF-8 text above ASCII (stops at a broken sequence)
static void NonAscii(const std::string &text, std::vector<uint32_t> *out)
{
    size_t i = 0;
    while ( i < text.size() )
    {
        const uint8_t c = (uint8_t)text[i];
        if ( c < 0x80 )
        {
            i++;
            continue;
        }
        const size_t len = (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
        if ( !len || i + len > text.size() )
            return;
        uint32_t cp = len == 2 ? (c & 0x1F) : len == 3 ? (c & 0x0F) : (c & 0x07);
        for ( size_t k = 1; k < len; k++ )
            cp = (cp << 6) | ((uint8_t)text[i + k] & 0x3F);
        out->push_back(cp);
        i += len;
    }
}

bool GFXEngine::TextNeedsFallback(const std::string &text)
{
    if ( !_font.ttfFont )
        return false;
    std::vector<uint32_t> cps;
    NonAscii(text, &cps);
    for ( uint32_t cp : cps )
        if ( !TTF_GlyphIsProvided32(_font.ttfFont, cp) )
            return true;
    return false;
}

int GFXEngine::FallbackFor(const std::string &text)
{
    if ( !TextNeedsFallback(text) )
        return -1;
    std::vector<uint32_t> cps;
    NonAscii(text, &cps);
    for ( int i = 0; i < 2; i++ )
    {
        if ( !EnsureFallbackFont(i) )
            continue;
        bool all = true;
        for ( uint32_t cp : cps )
            if ( !TTF_GlyphIsProvided32(_fbFont[i], cp) )
            {
                all = false;
                break;
            }
        if ( all || i == 1 )   // (Textar as the last resort)
            return i;
    }
    return -1;
}

bool GFXEngine::EnsureFallbackFont(int i)
{
    if ( _fbFont[i] && _fbHeight[i] == _font.height )
        return true;
    if ( _fbMissing[i] && _fbHeight[i] == _font.height )
        return false;
    if ( _fbFont[i] )
        TTF_CloseFont(_fbFont[i]);
    if ( _fbFontHi[i] )
        TTF_CloseFont(_fbFontHi[i]);
    _fbFontHi[i] = NULL;
    _fbHiHeight[i] = 0;
    _fbHeight[i] = _font.height;
    _fbFont[i] = System::LoadFont(i == 0 ? "Liberation Sans" : "Textar", _font.height);
    _fbMissing[i] = !_fbFont[i];
    if ( _fbFont[i] )
        TTF_SetFontHinting(_fbFont[i], _solidFont ? TTF_HINTING_MONO : TTF_HINTING_LIGHT);
    return _fbFont[i] != NULL;
}

void GFXEngine::ReleaseFallbackFont()
{
    for ( int i = 0; i < 2; i++ )
    {
        if ( _fbFont[i] )
            TTF_CloseFont(_fbFont[i]);
        if ( _fbFontHi[i] )
            TTF_CloseFont(_fbFontHi[i]);
        _fbFont[i] = _fbFontHi[i] = NULL;
        _fbHeight[i] = _fbHiHeight[i] = 0;
        _fbMissing[i] = false;
    }
}

void GFXEngine::DrawTextEntry(const ScreenText *txt)
{
    const int fb = (!_font.ttfFont || (txt->flag & 0x20) || txt->string.empty()) ? -1 : FallbackFor(txt->string);
    if ( fb < 0 )
    {
        DrawTextEntryFont(txt);
        return;
    }
    // this text with the fallback face: the same layout code, the fallback's faces in place of the UI font's
    TTF_Font *f = _font.ttfFont, *fh = _font.ttfFontHi;
    const int hh = _font.hiHeight;
    const std::string face = _font.face;
    _font.ttfFont = _fbFont[fb];
    _font.ttfFontHi = _fbFontHi[fb];
    _font.hiHeight = _fbHiHeight[fb];
    _font.face = fb == 0 ? "Liberation Sans" : "Textar";
    DrawTextEntryFont(txt);
    _fbFontHi[fb] = _font.ttfFontHi;   // (EnsureHiFont may have opened it at the drawable's size)
    _fbHiHeight[fb] = _font.hiHeight;
    _font.ttfFont = f;
    _font.ttfFontHi = fh;
    _font.hiHeight = hh;
    _font.face = face;
}

void GFXEngine::DrawTextEntryFont(const ScreenText *txt)
{
    if ( _font.ttfFont )
    {
        if ( txt->flag & 0x20 )
        {
            _font.r = txt->p1;
            _font.g = txt->p2;
            _font.b = txt->p3;
        }
        else
        {
            if (!txt->string.empty())
            {

                int cx = 0, cy = 0;

                if ( txt->flag & 0xE )
                {
                    TTF_SizeUTF8(_font.ttfFont, txt->string.c_str(), &cx, &cy);
                }

                int p1 = txt->p1;
                int p2 = txt->p2;
                int p3 = txt->p3;
                int p4 = txt->p4;

                if ( txt->flag & 8 )
                    p3 = cx * p3 / 100;

                SDL_Rect clipRect;

                clipRect.x = p1;
                clipRect.w = p3 + 4;
                clipRect.h = p4 + 1;
                clipRect.y = p2;

                if ( txt->flag & 2 )
                {
                    if ( txt->flag & 8 )
                    {
                        p1 -= cx;
                        clipRect.x = p1;
                        clipRect.w = p3 + 4;
                    }
                    else
                    {
                        p1 += (p3 - cx);
                    }
                }
                else if ( txt->flag & 4 )
                {
                    if ( txt->flag & 8 )
                    {
                        p1 -= cx / 2;
                        clipRect.x = p1;
                        clipRect.w = p3 + 4;
                    }
                    else
                    {
                        p1 += (p3 - cx) / 2;
                    }
                }

                int v10 = ((p4 - _font.height) / 2) - 2 + p2;
                if ( txt->flag & 0x10 )
                {
                    v10++;
                    p1++;
                }

                SDL_Color clr;
                clr.a = 255;
                clr.r = 0;
                clr.g = 0;
                clr.b = 0;

                // ---- hi-res text layer -------------------------------------
                // Everything above ran in logical pixels with the 1x font, so
                // the clip box, alignment and baseline are exactly what the
                // classic path computes. Only the glyph RASTER changes: it is
                // produced by the hi-res twin and blitted into a surface the
                // size of the real drawable, scaled to the very same footprint
                // (w1 x h1 logical pixels). Layout boxes therefore cannot move
                // - which is what killed the first "just scale the font" hack.
                // Which surface takes the glyphs, and at what density:
                //   TextSurface        - the hi-res text layer, drawable resolution
                //   Screen() at n > 1  - the hi-density UI surface, when the
                //                        text layer is explicitly off but the
                //                        bitmap layer is on (1x glyphs would
                //                        otherwise land n times too small)
                SDL_Surface *hiDst = NULL;
                double hsx = 1.0, hsy = 1.0;

                if ( TextSurface && EnsureHiFont(TextSurface->h) )
                {
                    hiDst = TextSurface;
                    hsx = (double)TextSurface->w / (double)_resolution.x;
                    hsy = (double)TextSurface->h / (double)_resolution.y;
                }
                else if ( !TextSurface && UiScale() > 1 && EnsureHiFont(_resolution.y * _uiScale) )
                {
                    hiDst = Screen();
                    hsx = hsy = (double)_uiScale;
                }
                if ( !hiDst && (TextSurface || UiScale() > 1) )
                    _drawFail = true;   // the hi-res font could not be made: the classic fallback is not what a good frame shows

                if ( hiDst )
                {
                    const double sx = hsx;
                    const double sy = hsy;

                    int w1 = 0, h1 = 0;
                    TTF_SizeUTF8(_font.ttfFont, txt->string.c_str(), &w1, &h1);

                    // Map EDGES, never (origin, size): rounding an origin and a
                    // size independently can shave a pixel off the far edge and
                    // clip the last glyph.
                    SDL_Rect hClip;
                    hClip.x = (int)(clipRect.x * sx + 0.5);
                    hClip.y = (int)(clipRect.y * sy + 0.5);
                    hClip.w = (int)((clipRect.x + clipRect.w) * sx + 0.5) - hClip.x;
                    hClip.h = (int)((clipRect.y + clipRect.h) * sy + 0.5) - hClip.y;

                    SDL_SetClipRect(hiDst, &hClip);

                    // shadow, then the coloured copy one logical pixel up/left
                    for (int pass = 0; pass < 2; pass++)
                    {
                        if (pass)
                        {
                            clr.r = _font.r;
                            clr.g = _font.g;
                            clr.b = _font.b;
                        }

                        if ( _vrMode )
                        {
                            // perf: cached strip, pre-scaled to the same footprint.
                            const int lx = p1 + (pass ? 1 : 2);
                            const int ly = v10 + (pass ? 0 : 1);
                            SDL_Rect dst;
                            dst.x = (int)(lx * sx + 0.5);
                            dst.y = (int)(ly * sy + 0.5);
                            dst.w = (int)((lx + w1) * sx + 0.5) - dst.x;
                            dst.h = (int)((ly + h1) * sy + 0.5) - dst.y;
                            if ( SDL_Surface *strip = HiTextStripFor(txt->string, clr, dst.w, dst.h, hiDst->format->format) )
                            {
                                if ( SDL_BlitSurface(strip, NULL, hiDst, &dst) < 0 )
                                    _drawFail = true;
                                continue;
                            }
                        }

                        SDL_Surface *hi = DrawFailAid(DRAWFAIL_GLYPH) ? NULL : TTF_RenderUTF8_Blended(_font.ttfFontHi, txt->string.c_str(), clr);
                        if (!hi)
                        {
                            _drawFail = true;   // this pass is missing: a retained window or map must not keep this drawing
                            continue;
                        }

                        SDL_SetSurfaceBlendMode(hi, SDL_BLENDMODE_BLEND);

                        const int lx = p1 + (pass ? 1 : 2);
                        const int ly = v10 + (pass ? 0 : 1);

                        SDL_Rect dst;
                        dst.x = (int)(lx * sx + 0.5);
                        dst.y = (int)(ly * sy + 0.5);
                        dst.w = (int)((lx + w1) * sx + 0.5) - dst.x;
                        dst.h = (int)((ly + h1) * sy + 0.5) - dst.y;

                        if ( hiDst == ScreenSurface )
                            MarkScreen(dst);
                        if ( SDL_BlitScaled(hi, NULL, hiDst, &dst) < 0 )
                            _drawFail = true;
                        SDL_FreeSurface(hi);
                    }

                    SDL_SetClipRect(hiDst, NULL);

                    if ( hiDst == TextSurface )
                        TextLayerDirty(hClip);
                    return;
                }
                // ---- classic path (logical-resolution glyphs) ---------------
                // Untouched at uiScale 1 (byte-identical to the original
                // build). It is only reachable at uiScale > 1 if the hi font
                // failed to open, in which case scaling the boxes at least
                // keeps the text where the layout put it.
                const int tn = UiScale();
                if ( tn > 1 )
                {
                    clipRect.w = (clipRect.x + clipRect.w) * tn - clipRect.x * tn;
                    clipRect.h = (clipRect.y + clipRect.h) * tn - clipRect.y * tn;
                    clipRect.x *= tn;
                    clipRect.y *= tn;
                    p1  *= tn;
                    v10 *= tn;
                }

                SDL_SetClipRect(Screen(), &clipRect);

                SDL_Surface *tmp;

                if ( DrawFailAid(DRAWFAIL_GLYPH) )
                    tmp = NULL;
                else if (_solidFont)
                {
                    tmp = TTF_RenderUTF8_Solid(_font.ttfFont, txt->string.c_str(), clr);
                    SDL_SetSurfaceBlendMode(tmp, SDL_BLENDMODE_NONE);
                }
                else
                {
                    tmp = TTF_RenderUTF8_Blended(_font.ttfFont, txt->string.c_str(), clr);
                    SDL_SetSurfaceBlendMode(tmp, SDL_BLENDMODE_BLEND);
                }
                if ( !tmp )
                    _drawFail = true;

                if (tmp)
                {
                    SDL_Rect want;
                    want.w = tmp->w;
                    want.h = tmp->h;
                    want.x = p1 + 2;
                    want.y = v10 + 1;

                    MarkScreen(want);   // before the write (the retained map region clears on first mark)
                    if ( SDL_BlitSurface(tmp, NULL, Screen(), &want) < 0 )
                        _drawFail = true;

                    clr.a = 255;
                    clr.r = _font.r;
                    clr.g = _font.g;
                    clr.b = _font.b;

                    if (_solidFont)
                    {
                        SDL_SetPaletteColors(tmp->format->palette, &clr, 1, 1);
                    }
                    else
                    {
                        SDL_FreeSurface(tmp);
                        tmp = DrawFailAid(DRAWFAIL_GLYPH) ? NULL : TTF_RenderUTF8_Blended(_font.ttfFont, txt->string.c_str(), clr);
                        if ( tmp )
                            SDL_SetSurfaceBlendMode(tmp, SDL_BLENDMODE_BLEND);
                    }

                    if ( tmp )
                    {
                        want.w = tmp->w;
                        want.h = tmp->h;
                        want.x = p1 + 1;
                        want.y = v10;

                        MarkScreen(want);   // before the write (the retained map region clears on first mark)
                        if ( SDL_BlitSurface(tmp, NULL, Screen(), &want) < 0 )
                            _drawFail = true;
                        SDL_FreeSurface(tmp);
                    }
                    else
                        _drawFail = true;   // (the coloured pass could not be rendered; it used to be read anyway)
                }
                SDL_SetClipRect(Screen(), NULL);   // also when a render failed (the clip used to stay installed)
            }
        }
    }
}

// perf (VR only): TTF_RenderUTF8_Blended + a scaled, blended SDL_BlitScaled runs
// SDL's generic per-pixel SDL_Blit_Slow (~3.5 ms/frame for the VR controls card on
// the Quest). The strip is rendered and nearest-scaled to (w, h) once (a plain copy,
// no blending), then blitted unscaled with alpha blending, the optimised SDL path.
// Same footprint and glyph raster; sampling/blend rounding may differ by 1 LSB / px.
// Entries unused for 120 frames are dropped once the cache holds 512 strings.
// UA_VR_TEXT_CACHE=0: off (A/B).
void GFXEngine::ClearHiTextCache()
{
    for (auto &e : _hiTextCache)
        SDL_FreeSurface(e.second.surf);
    _hiTextCache.clear();
}

SDL_Surface *GFXEngine::HiTextStripFor(const std::string &text, const SDL_Color &clr, int w, int h, uint32_t fmt)
{
    if ( _hiTextCacheOn < 0 )
    {
        const char *v = getenv("UA_VR_TEXT_CACHE");
        _hiTextCacheOn = (v && v[0] == '0') ? 0 : 1;
    }
    if ( !_hiTextCacheOn || w <= 0 || h <= 0 || w > 8192 || h > 1024 )
        return NULL;

    char head[64];
    snprintf(head, sizeof(head), "%p|%02x%02x%02x|%d|%d|%x|", (void *)_font.ttfFontHi, clr.r, clr.g, clr.b, w, h, fmt);
    std::string key(head);
    key += text;

    auto it = _hiTextCache.find(key);
    if ( it != _hiTextCache.end() )
    {
        it->second.lastUse = _hiTextFrame;
        return it->second.surf;
    }

    if ( _hiTextCache.size() >= 512 )
    {
        for (auto e = _hiTextCache.begin(); e != _hiTextCache.end();)
        {
            if ( _hiTextFrame - e->second.lastUse > 120 )
            {
                SDL_FreeSurface(e->second.surf);
                e = _hiTextCache.erase(e);
            }
            else
                ++e;
        }
        if ( _hiTextCache.size() >= 2048 )
            return NULL; // pathological churn: draw uncached
    }

    SDL_Surface *hi = TTF_RenderUTF8_Blended(_font.ttfFontHi, text.c_str(), clr);
    if ( !hi )
        return NULL;
    // In the destination's pixel format: the per-frame blend is then SDL's same-format
    // ARGB path instead of a converting one.
    SDL_Surface *strip = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_BITSPERPIXEL(fmt) == 32 ? fmt : hi->format->format);
    if ( !strip )
    {
        SDL_FreeSurface(hi);
        return NULL;
    }
    SDL_SetSurfaceBlendMode(hi, SDL_BLENDMODE_NONE);
    SDL_BlitScaled(hi, NULL, strip, NULL);
    SDL_FreeSurface(hi);
    SDL_SetSurfaceBlendMode(strip, SDL_BLENDMODE_BLEND);
    _hiTextCache[key] = HiTextStrip{strip, _hiTextFrame};
    return strip;
}

void GFXEngine::AddScreenText(const std::string &string, int p1, int p2, int p3, int p4, int flag)
{
    ScreenText *v8;
    if ( !_font.spare.empty() )
    {
        v8 = _font.spare.back();   // a record drawn before: its string keeps its room
        _font.spare.pop_back();
    }
    else
        v8 = new ScreenText;
    v8->string.assign(string);
    v8->p1 = p1;
    v8->p2 = p2;
    v8->p3 = p3;
    v8->p4 = p4;
    v8->flag = flag;

    if ( !_fontNodes.empty() )
    {
        _fontNodes.front() = v8;
        _font.entries.splice(_font.entries.end(), _fontNodes, _fontNodes.begin());
    }
    else
        _font.entries.push_back(v8);
}

void GFXEngine::DrawScreenText()
{
    _font.r = 255;
    _font.g = 255;
    _font.b = 0;


    for ( std::list<ScreenText *>::iterator it = _font.entries.begin(); it != _font.entries.end(); it++ )
    {
        DrawTextEntry(*it);
        if ( _font.spare.size() < 4096 )
            _font.spare.push_back(*it);   // reused by the next frame's texts
        else
            delete (*it);
    }

    // the list's nodes: spliced into a kept list and taken back from it (no node allocated per text in a steady frame)
    _fontNodes.splice(_fontNodes.end(), _font.entries);
}

void GFXEngine::initPolyEngine()
{
    _states = GfxStates();
    _states.LinearFilter = (_filter != 0);

    SetRenderStates(1);

    glEnable(GL_CULL_FACE);

#ifndef UA_GLES
    glEnable(GL_MULTISAMPLE); // harmless without an MSAA framebuffer
#endif

    if (_dither)
        glEnable(GL_DITHER);
    else
        glDisable(GL_DITHER);
}

int GFXEngine::LoadFontByDescr(const std::string &fontname)
{
    std::vector<std::string> splt = Stok::Split(fontname, ",");

    std::string facename;
    std::string s_height;
    
    if (splt.size() > 0)
        facename = splt[0];
    
    if (splt.size() > 1)
        s_height = splt[1];
    //const char *s_weight = strtok(0, ",");
    //const char *s_charset = strtok(0, ",");

    int height;//, weight, charset;
    if ( !facename.empty() && !s_height.empty() )//&& s_weight && s_charset )
    {
        height = std::stoi(s_height);
        //weight = atoi(s_weight);
        //charset = atoi(s_charset);
    }
    else
    {
        height = 12;
        //charset = 0;
        facename = "MS Sans Serif";
        //weight = 400;
    }

    if ( _font.ttfFont )
    {
        TTF_CloseFont(_font.ttfFont);
        _font.ttfFont = NULL;
    }

    if ( _font.ttfFontHi )
    {
        TTF_CloseFont(_font.ttfFontHi);
        _font.ttfFontHi = NULL;
        ClearHiTextCache();
    }
    _font.hiHeight = 0;
    ReleaseFallbackFont();

    _font.height = height;
    _font.face = facename;
    _uiArtGen++;
    _font.ttfFont = System::LoadFont(facename, height);

    if ( _font.ttfFont )
    {
        if (!_solidFont)
            TTF_SetFontHinting(_font.ttfFont, TTF_HINTING_LIGHT);
        else
            TTF_SetFontHinting(_font.ttfFont, TTF_HINTING_MONO);

        return 1;
    }

    printf("Can't load font\n");

    return 0;
}


size_t GFXEngine::windd_func0(IDVList &stak)
{
    int txt16bit_def = read_yes_no_status("env/txt16bit.def", 1);
    int drawprim_def = read_yes_no_status("env/drawprim.def", 0);
    _export_window_mode = System::IniConf::GfxExportWindowMode.Get<bool>();     // gfx.export_window_mode

    switch(System::IniConf::GfxBlending.Get<int>())
    {
        case 0:
        {
            can_srcblend = 1;
            can_destblend = 0;
            can_stippling = 0;
        }
        break;
        
        default:
        case 1:
        {
            can_srcblend = 1;
            can_destblend = 1;
            can_stippling = 0;
        }
        break;
    
        case 2:
        {
            can_srcblend = 0;
            can_destblend = 0;
            can_stippling = 1;
        }
        break;
    }

    SetResVariables( Common::Point(stak.Get<int32_t>(ATT_WIDTH, DEFAULT_WIDTH), stak.Get<int32_t>(ATT_HEIGHT, DEFAULT_HEIGHT)) );

    _forcesoftcursor = 0;
    _disable_lowres = System::IniConf::GfxDisableLowres.Get<bool>();
    _txt16bit = txt16bit_def;
    _use_simple_d3d = drawprim_def;

    _solidFont = System::IniConf::GfxSolidFont.Get<bool>();

    ApplyFramePacing();

    LoadFontByDescr("MS Sans Serif,12,400,0");

    //win3d->field_54______rsrc_field4 = (bitmap_intern *)getRsrc_pData();
    return 1;
}


bool GFXEngine::SetResVariables(Common::Point res)
{
    _resolution = res;   //stak.Get<int32_t>(ATT_WIDTH, 0);
    
    _clip = _resolution - Common::Point(1, 1);

    _field_54c = _resolution.x / 2;
    _field_550 = _resolution.y / 2;

    _field_554 = _resolution.x / 2;
    _field_558 = _resolution.y / 2;
    
    return true;
}

size_t GFXEngine::func0(IDVList &stak)
{
    System::IniConf::ReadFromNucleusIni();
    ResolveDisplayLayoutEnv();
    _aspectApplied = _aspectMode;

    if ( !windd_func0(stak) )
        return 0;

    _dither = System::IniConf::GfxDither.Get<bool>();
    _filter = System::IniConf::GfxFilter.Get<bool>();
    _antialias = System::IniConf::GfxAntialias.Get<bool>();
    _zbuf_when_tracy = System::IniConf::GfxZbufWhenTracy.Get<bool>();
    _colorkey = System::IniConf::GfxColorkey.Get<bool>();

    if ( can_srcblend )
        _alpha = 192;
    else
        _alpha = 128;

    ApplyResolution();

    return 1;
}

void GFXEngine::ApplyResolution()
{
    UpdateAspectCorrection();

    initPolyEngine();
}

void GFXEngine::UpdateAspectCorrection()
{
    // The 3D scene renders into the real drawable (glViewport uses
    // System::GetResolution()), while _resolution is only the logical 2D
    // resolution. Base the FOV/aspect correction on the drawable, otherwise
    // a 4:3 logical mode on a widescreen display renders stretched 3D.
    Common::Point real = System::GetResolution();
    if (!real)
        real = _resolution;
    else if ( FrameBoxed() )
    {
        // Keep 4:3 / Fill / TV mode: the 3D view is the frame box, not the whole drawable.
        int bx, by, bw, bh;
        FrameBox(&bx, &by, &bw, &bh);
        if ( bw > 0 && bh > 0 )
            real = Common::Point(bw, bh);
    }

    if ( (float)real.x / (float)real.y >= 1.4 )
    {
        int half = (real.x + real.y) / 2;
        _corrW = (float)half * 1.1429 / (float)real.x;
        _corrH = (float)half * 0.85715 / (float)real.y;
        _corrIW = 1.0 / _corrW;
        _corrIH = 1.0 / _corrH;
    }
    else //No correction
    {
        _corrIW = _corrW = 1.0;
        _corrIH = _corrH = 1.0;
    }
}


// A logical 2D line is one logical pixel wide. On the hi-density surface that
// has to stay one LOGICAL pixel wide - a hairline would make the briefing map
// and the radar cross thinner than the classic look, not crisper - so the
// scaled line is stamped over an n x n footprint, which is exactly what a
// magnified 1px line is.
void GFXEngine::DrawLineUI(const Common::Line &line, uint8_t r, uint8_t g, uint8_t b)
{
    const int n = UiScale();

    if ( n <= 1 )
    {
        DrawLine(Screen(), line, r, g, b);
        return;
    }

    // perf (VR only): the n x n shifted Bresenham lines are the same pixel
    // pattern translated (DrawLine depends only on the deltas), so their union is
    // one Bresenham walk stamping an n x n block per point: same pixels, one walk
    // instead of n*n. Taken only when every shifted copy would pass DrawLine's
    // bounds test (else the classic loop decides per copy).
    SDL_Surface *scr = Screen();
    if ( _vrMode && scr && scr->format->BytesPerPixel == 4 && !(line.Width() == 0 && line.Height() == 0) )
    {
        const int x1 = line.x1 * n, y1 = line.y1 * n, x2 = line.x2 * n, y2 = line.y2 * n;
        if ( x1 >= 0 && y1 >= 0 && x2 >= 0 && y2 >= 0 && x1 + n - 1 < scr->w && x2 + n - 1 < scr->w &&
             y1 + n - 1 < scr->h && y2 + n - 1 < scr->h )
        {
            const uint32_t color = SDL_MapRGBA(scr->format, r, g, b, 255);
            const int xc = std::abs(x2 - x1), yc = std::abs(y2 - y1);
            const int sx = x2 <= x1 ? -1 : 1, sy = y2 <= y1 ? -1 : 1;
            const bool yMajor = xc <= yc;
            const int steps = yMajor ? yc : xc, sub = yMajor ? xc : yc;
            const int incr1 = 2 * sub, incr2 = 2 * (sub - steps);
            int t = 2 * sub - steps;
            int x = x1, y = y1;
            const int pitch = scr->pitch;
            SDL_LockSurface(scr);
            uint8_t *px = (uint8_t *)scr->pixels;
            for (int i = 0; i <= steps; i++)
            {
                for (int dy = 0; dy < n; dy++)
                {
                    uint32_t *row = (uint32_t *)(px + (size_t)(y + dy) * pitch) + x;
                    for (int dx = 0; dx < n; dx++)
                        row[dx] = color;
                }
                if ( t > 0 )
                {
                    t += incr2;
                    if ( yMajor ) x += sx; else y += sy;
                }
                else
                    t += incr1;
                if ( yMajor ) y += sy; else x += sx;
            }
            SDL_UnlockSurface(scr);
            return;
        }
    }

    MarkScreen(std::min(line.x1, line.x2) * n, std::min(line.y1, line.y2) * n,
               (std::abs(line.x2 - line.x1) + 1) * n, (std::abs(line.y2 - line.y1) + 1) * n);
    for (int dy = 0; dy < n; dy++)
        for (int dx = 0; dx < n; dx++)
            DrawLine(Screen(), Common::Line(line.x1 * n + dx, line.y1 * n + dy,
                                            line.x2 * n + dx, line.y2 * n + dy), r, g, b);
}

// Background art (the full-screen shell paintings, briefing maps) is the one 2D
// source that WANTS smoothing: it is 640x480 palette-dithered art that used to
// be scaled to the logical surface and then smoothed by the GL_LINEAR screen
// quad. At _uiScale > 1 the GL step no longer magnifies, so a plain
// SDL_BlitScaled - which is nearest - would hand back a crunchy, speckled
// version of a picture that used to look smooth. Do the magnification with a
// linear stretch instead, and fall back to the classic call whenever the
// source needs blit semantics SoftStretch does not implement (colour key,
// per-surface alpha, format mismatch).
// True when every pixel of the rect is fully opaque, i.e. an alpha blend of it
// is indistinguishable from a copy. Shell background art is opaque in practice
// but is blitted with SDL_BLENDMODE_BLEND, and SDL_SoftStretchLinear ignores
// blending - so prove it rather than assume it. ~300k masked loads on a 640x480
// source, well under 0.1 ms, and only on the magnifying path.
static bool uiRectOpaque(SDL_Surface *s, const SDL_Rect *r)
{
    const uint32_t am = s->format->Amask;
    if ( am == 0 )
        return true;
    if ( s->format->BytesPerPixel != 4 )
        return false;

    if ( SDL_LockSurface(s) != 0 )
        return false;

    bool opaque = true;
    for (int y = r->y; y < r->y + r->h && opaque; y++)
    {
        const uint32_t *p = (const uint32_t *)((const uint8_t *)s->pixels + (size_t)y * s->pitch) + r->x;
        for (int x = 0; x < r->w; x++)
        {
            if ( (p[x] & am) != am )
            {
                opaque = false;
                break;
            }
        }
    }

    SDL_UnlockSurface(s);
    return opaque;
}

#if SDL_VERSION_ATLEAST(2, 0, 16)
static bool uiStretchCached(SDL_Surface *src, SDL_Rect *srcR, SDL_Surface *dst, SDL_Rect *dstR)
{
    static int on = -1;
    if ( on < 0 )
    {
        const char *v = getenv("UA_VR_BKG_CACHE");
        on = (v && v[0] == '0') ? 0 : 1;
    }
    if ( !on || src->format->BytesPerPixel != 4 || dstR->w <= 0 || dstR->h <= 0 || dstR->w > 8192 || dstR->h > 8192 )
        return false;

    static SDL_Surface *cache = NULL;
    static const void *cSrc = NULL;
    static SDL_Rect cSrcR, cDstSz;
    static uint32_t cFmt = 0;
    static uint64_t cHash = 0;

    if ( SDL_LockSurface(src) != 0 )
        return false;
    uint64_t hash = 1469598103934665603ull;
    for (int y = srcR->y; y < srcR->y + srcR->h; y++)
    {
        const uint32_t *p = (const uint32_t *)((const uint8_t *)src->pixels + (size_t)y * src->pitch) + srcR->x;
        uint64_t hr = 0;
        for (int x = 0; x < srcR->w; x++)
            hr = hr * 31 + p[x];
        hash = (hash ^ hr) * 1099511628211ull;
    }
    SDL_UnlockSurface(src);

    const bool hit = cache && cSrc == (const void *)src && cFmt == dst->format->format && cHash == hash &&
                     cSrcR.x == srcR->x && cSrcR.y == srcR->y && cSrcR.w == srcR->w && cSrcR.h == srcR->h &&
                     cDstSz.w == dstR->w && cDstSz.h == dstR->h;
    if ( !hit )
    {
        if ( !cache || cache->w != dstR->w || cache->h != dstR->h || cache->format->format != dst->format->format )
        {
            if ( cache )
                SDL_FreeSurface(cache);
            cache = SDL_CreateRGBSurfaceWithFormat(0, dstR->w, dstR->h, 32, dst->format->format);
            if ( !cache )
                return false;
            SDL_SetSurfaceBlendMode(cache, SDL_BLENDMODE_NONE);
        }
        SDL_Rect full = {0, 0, dstR->w, dstR->h};
        SDL_Rect sr = *srcR;
        if ( SDL_SoftStretchLinear(src, &sr, cache, &full) != 0 )
        {
            cSrc = NULL;
            return false;
        }
        cSrc = src;
        cSrcR = *srcR;
        cDstSz = full;
        cFmt = dst->format->format;
        cHash = hash;
    }
    SDL_Rect d = *dstR;
    return SDL_BlitSurface(cache, NULL, dst, &d) == 0;
}
#endif

static void uiBlitScaled(SDL_Surface *src, SDL_Rect *srcR, SDL_Surface *dst, SDL_Rect *dstR, int uiN)
{
#if SDL_VERSION_ATLEAST(2, 0, 16)
    // At uiScale 1 nothing about this call may change: the classic path has to
    // stay byte-identical, and art that the shell already magnifies inside the
    // logical surface would otherwise start arriving smoothed.
    if ( uiN <= 1 )
    {
        SDL_BlitScaled(src, srcR, dst, dstR);
        return;
    }

    uint32_t ck;
    SDL_BlendMode bm = SDL_BLENDMODE_NONE;
    uint8_t amod = 255;

    const bool magnifying = ( dstR->w > srcR->w && dstR->h > srcR->h );

    const bool sameFmt = ( src->format->format == dst->format->format );
    const bool noKey   = ( SDL_GetColorKey(src, &ck) != 0 );
    const bool noMod   = ( SDL_GetSurfaceAlphaMod(src, &amod) == 0 && amod == 255 );
    const bool blendOk = ( SDL_GetSurfaceBlendMode(src, &bm) == 0 &&
                           ( bm == SDL_BLENDMODE_NONE || bm == SDL_BLENDMODE_BLEND ) );

    if ( magnifying && sameFmt && noKey && noMod && blendOk &&
         srcR->x >= 0 && srcR->y >= 0 &&
         srcR->x + srcR->w <= src->w && srcR->y + srcR->h <= src->h &&
         uiRectOpaque(src, srcR) )
    {
        // perf (VR only): the shell repaints its 640x480 background art with a
        // linear stretch to the 3x surface EVERY frame (~6.7 ms on the Quest). Keep
        // the last stretched result, keyed by source, rects and a content hash of the
        // source rect, and copy it. UA_VR_BKG_CACHE=0: off.
        if ( GFX::Engine.VRMode() && uiStretchCached(src, srcR, dst, dstR) )
            return;
        if ( SDL_SoftStretchLinear(src, srcR, dst, dstR) == 0 )
            return;
    }
#endif

    SDL_BlitScaled(src, srcR, dst, dstR);
}


// The title picture of the Reforged menu style (src/title_picture.h): composed once, when the modern twin of
// the 1998 title painting loads, from that twin and the classic twin at the same density. Returns the new
// surface (RGBA) or NULL (then the baked modern picture is used). Logs the time it took.
static SDL_Surface *uiTitleCompose(SDL_Surface *modern, const std::string &classicPath, bool continueRows)
{
    const uint64_t t0 = SDL_GetPerformanceCounter();
    SDL_Surface *craw = IMG_Load(classicPath.c_str());
    if ( !craw )
        return NULL;
    SDL_Surface *res = NULL;
    SDL_Surface *m = TitlePicture::kUsesPanel ? SDL_ConvertSurfaceFormat(modern, SDL_PIXELFORMAT_RGBA32, 0) : NULL;
    SDL_Surface *c = SDL_ConvertSurfaceFormat(craw, SDL_PIXELFORMAT_RGBA32, 0);
    SDL_FreeSurface(craw);
    if ( c && (!TitlePicture::kUsesPanel || m) && c->w == modern->w && c->h == modern->h && c->w * 3 == c->h * 4 )
    {
        res = SDL_CreateRGBSurfaceWithFormat(0, c->w, c->h, 32, SDL_PIXELFORMAT_RGBA32);
        if ( res )
            TitlePicture::Compose(m ? (const uint8_t *)m->pixels : nullptr, m ? m->pitch : 0,
                                  (const uint8_t *)c->pixels, c->pitch, c->w, c->h,
                                  (uint8_t *)res->pixels, res->pitch, continueRows);
    }
    else if ( c )
        fmt::printf("title picture: %s is %dx%d, the modern twin %dx%d - keeping the baked picture\n",
                    HDTex::LogName(classicPath), c->w, c->h, modern->w, modern->h);
    if ( m ) SDL_FreeSurface(m);
    if ( c ) SDL_FreeSurface(c);
    if ( res )
        fmt::printf("title picture: composed %dx%d in %.1f ms (%s)\n", res->w, res->h,
                    (SDL_GetPerformanceCounter() - t0) * 1000.0 / SDL_GetPerformanceFrequency(),
                    TitlePicture::kUsesPanel && continueRows ? "with the CONTINUE slots" : "once, at load");
    return res;
}

// where the composed title picture came from (to compose it again with the other slot layout)
static std::string s_titleModernPath, s_titleClassicPath;

// Desktop: a title painting (the base title, the two expansion titles: title_picture.h TitleKind) composed once per
// bitmap (title_picture.h Desktop; the base painting with its own lights), so the 1998 button faces and captions baked
// into it do not show between the live buttons. From the first pack painting that decodes at its folder's density, in
// the order of the UI surface's (PickSource: ui-art4/ at 4x and more, then ui-art/), else from the original enlarged
// to the surface's density (n = 1: the original itself). Returns the new surface (RGBA) or NULL (then drawn as before).
// The log names the file and the density, never the folder it came from.
static SDL_Surface *uiTitleDesktop(SDL_Surface *src, const std::string &name, bool baseLights, int n)
{
    const uint64_t t0 = SDL_GetPerformanceCounter();
    if ( src->w != 640 || src->h != 480 || n < 1 )
        return NULL;
    const std::string &r = HDTex::UiRoot();
    SDL_Surface *c = NULL;
    const int pick = TitlePicture::PickSource(n, [&](const TitlePicture::Source &s, int *w, int *h) {
        if ( c )
        {
            SDL_FreeSurface(c);
            c = NULL;
        }
        const std::string path = r + s.dir + name;
        if ( !HDTex::FileExists(path) )
            return false;
        SDL_Surface *raw = IMG_Load(path.c_str());
        c = raw ? SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_RGBA32, 0) : NULL;
        if ( raw )
            SDL_FreeSurface(raw);
        if ( !c )
        {
            fmt::printf("title picture: %s (%dx folder) does not load - the next one is tried\n", name, s.density);
            return false;
        }
        *w = c->w;
        *h = c->h;
        if ( !TitlePicture::SourceFits(s, c->w, c->h) )
            fmt::printf("title picture: %s (%dx folder) is %dx%d, not %dx%d - the next one is tried\n", name, s.density,
                        c->w, c->h, 640 * s.density, 480 * s.density);
        return true;
    });
    std::string from;
    if ( pick >= 0 )
        from = name;
    else
    {
        if ( c )
            SDL_FreeSurface(c);
        const int k = TitlePicture::OriginalDensity(n);
        from = fmt::sprintf("the original painting %s, enlarged %dx", name, k);
        SDL_Surface *o = SDL_ConvertSurfaceFormat(src, SDL_PIXELFORMAT_RGBA32, 0);
        c = o ? SDL_CreateRGBSurfaceWithFormat(0, src->w * k, src->h * k, 32, SDL_PIXELFORMAT_RGBA32) : NULL;
        int rc = -1;
        if ( c && k == 1 )
            rc = SDL_BlitSurface(o, NULL, c, NULL);
        else if ( c )
#if SDL_VERSION_ATLEAST(2, 0, 16)
            rc = SDL_SoftStretchLinear(o, NULL, c, NULL);
#else
            rc = SDL_BlitScaled(o, NULL, c, NULL);
#endif
        if ( o )
            SDL_FreeSurface(o);
        if ( c && rc != 0 )
        {
            SDL_FreeSurface(c);
            c = NULL;
        }
    }
    if ( !c )
        return NULL;
    SDL_Surface *res = SDL_CreateRGBSurfaceWithFormat(0, c->w, c->h, 32, SDL_PIXELFORMAT_RGBA32);
    if ( res )
    {
        TitlePicture::Desktop((const uint8_t *)c->pixels, c->pitch, c->w, c->h, (uint8_t *)res->pixels, res->pitch, baseLights);
        fmt::printf("title picture: %s composed %dx%d in %.1f ms (once, at load)\n", baseLights ? "title" : "expansion title",
                    res->w, res->h, (SDL_GetPerformanceCounter() - t0) * 1000.0 / SDL_GetPerformanceFrequency());
        fmt::printf("ui-art: title composed from %s (%dx%d -> %dx)\n", from, src->w, src->h, res->w / src->w);
    }
    SDL_FreeSurface(c);
    return res;
}

// UI graphics, UI level >= 2: a background picture's hi-density twin. The 2D
// pictures (shell menus, campaign map, briefing/debrief backgrounds, loading
// art) are 640x480-class palette paintings that uiBlitScaled() resamples
// linearly to the hi-density surface; a twin in hd-textures/ui-art/ (same
// content-addressed name as the UI sheet pack: art_<w>x<h>_<fnv1a>.png, an
// exact integer k = 2..6 times the original) is drawn instead, from k-scaled
// source coordinates. Looked up once per bitmap on first draw, so level < 2
// never opens a file. UA_UI_DUMP=1 also dumps the originals to hd-dump/ui-art/.
// n: the UI surface's scale now (the title picture's density follows it).
static SDL_Surface *uiArtFor(ResBitmap *bm, SDL_Surface *like, int *k, int n)
{
    *k = 0;
    if ( !bm || !bm->swTex || HDTex::UiLevel() < 2 )
        return NULL;

    // a 1x UI surface (the interface scale or the backing lowered to 1x): no twins, but the desktop title paintings are
    // still composed (at 1x), as the title's live buttons take their Reforged places (HDTex::TitlePictureOn)
    if ( n < 2 )
    {
        if ( !bm->uiTitle1xTried && !TitlePicture::kUsesPanel && HDTex::TitlePictureOn() )
        {
            bm->uiTitle1xTried = true;
            std::string name;
            const int kind = TitlePicture::TitleKind(HDTex::UiFileName("art", bm->swTex), &name);
            SDL_Surface *tl = kind != TitlePicture::TITLE_NONE && !bm->uiArt
                            ? uiTitleDesktop(bm->swTex, name, kind == TitlePicture::TITLE_BASE, 1) : NULL;
            SDL_Surface *cv = tl ? SDL_ConvertSurfaceFormat(tl, like->format->format, 0) : NULL;
            if ( tl )
                SDL_FreeSurface(tl);
            if ( cv )
            {
                uint8_t am = 255;
                SDL_BlendMode bmode = SDL_BLENDMODE_NONE;
                SDL_GetSurfaceAlphaMod(bm->swTex, &am);
                SDL_GetSurfaceBlendMode(bm->swTex, &bmode);
                SDL_SetSurfaceAlphaMod(cv, am);
                SDL_SetSurfaceBlendMode(cv, bmode);
                bm->uiArt = cv;
                bm->uiArtScale = 1;
            }
        }
        if ( !bm->uiArt || bm->uiArtScale != 1 )
            return NULL;
    }
    else if ( !bm->uiArtTried )
    {
        bm->uiArtTried = true;
        if ( bm->uiArt && bm->uiArtScale == 1 )
        {
            SDL_FreeSurface(bm->uiArt);   // a 1x title from a smaller surface before: composed again at this density
            bm->uiArt = NULL;
            bm->uiArtScale = 0;
        }

        SDL_Surface *src = bm->swTex;
        const std::string base = HDTex::UiFileName("art", src);

        if ( HDTex::UiDumpEnabled() )
        {
            HDTex::MakeDir("hd-dump");
            HDTex::MakeDir("hd-dump/ui-art");
            const std::string dp = "hd-dump/ui-art/" + base;
            if ( !HDTex::FileExists(dp) )
                IMG_SavePNG(src, dp.c_str());
        }

        // the title paintings on the desktop: composed (from a pack painting or the original); the baked modern picture
        // (base) or the original (expansions) when that fails
        std::string name;
        const int kind = TitlePicture::TitleKind(base, &name);
        if ( !TitlePicture::kUsesPanel && kind != TitlePicture::TITLE_NONE && HDTex::TitlePictureOn() )
        {
            SDL_Surface *tl = uiTitleDesktop(src, name, kind == TitlePicture::TITLE_BASE, n);
            SDL_Surface *cv = tl ? SDL_ConvertSurfaceFormat(tl, like->format->format, 0) : NULL;
            if ( tl )
                SDL_FreeSurface(tl);
            if ( cv )
            {
                uint8_t am = 255;
                SDL_BlendMode bmode = SDL_BLENDMODE_NONE;
                SDL_GetSurfaceAlphaMod(src, &am);
                SDL_GetSurfaceBlendMode(src, &bmode);
                SDL_SetSurfaceAlphaMod(cv, am);
                SDL_SetSurfaceBlendMode(cv, bmode);
                bm->uiArt = cv;
                bm->uiArtScale = cv->w / src->w;
            }
        }

        std::string path;
        if ( !bm->uiArt )
            for ( const std::string &dir : HDTex::UiArtDirs() )
                if ( HDTex::FileExists(dir + base) ) { path = dir + base; break; }
        if ( !path.empty() )
        {
            SDL_Surface *raw = IMG_Load(path.c_str());
            if ( raw )
            {
                const int kx = raw->w / src->w;
                if ( kx >= 2 && kx <= 6 && raw->w == src->w * kx && raw->h == src->h * kx )
                {
                    SDL_Surface *cv = NULL;
                    int artK = kx;
                    const size_t mpos = path.find("ui-modern/");
                    if ( TitlePicture::kUsesPanel && HDTex::TitlePictureOn() && base == "art_640x480_9782a39a.png" &&
                         mpos != std::string::npos )
                    {
                        // the headset's panel: the classic twin at the modern twin's density
                        // (ui-modern/art4/ -> ui-art4/, ui-modern/art/ -> ui-art/); the desktop composed it above
                        const std::string cpath = path.substr(0, mpos) + "ui-" + path.substr(mpos + 10);
                        const bool rows = HDTex::TitleContinueRows();
                        SDL_Surface *tl = HDTex::FileExists(cpath) ? uiTitleCompose(raw, cpath, rows) : NULL;
                        if ( tl )
                        {
                            cv = SDL_ConvertSurfaceFormat(tl, like->format->format, 0);
                            SDL_FreeSurface(tl);
                            if ( cv )
                            {
                                bm->uiTitle = true;
                                bm->uiTitleRows = rows;
                                s_titleModernPath = path;
                                s_titleClassicPath = cpath;
                                artK = cv->w / src->w;   // the classic painting's density (uiTitleCompose checked it)
                                // which painting the title was made from, so a player's log shows it
                                fmt::printf("ui-art: title composed from %s (%dx%d -> %dx)\n", HDTex::LogName(cpath),
                                            src->w, src->h, artK);
                            }
                        }
                        else
                            fmt::printf("title picture: no classic twin %s - keeping the baked picture\n", HDTex::LogName(cpath));
                    }
                    if ( !cv )
                        cv = SDL_ConvertSurfaceFormat(raw, like->format->format, 0);
                    if ( cv )
                    {
                        uint8_t am = 255;
                        SDL_BlendMode bmode = SDL_BLENDMODE_NONE;
                        SDL_GetSurfaceAlphaMod(src, &am);
                        SDL_GetSurfaceBlendMode(src, &bmode);
                        SDL_SetSurfaceAlphaMod(cv, am);
                        SDL_SetSurfaceBlendMode(cv, bmode);
                        bm->uiArt = cv;
                        bm->uiArtScale = artK;
                        fmt::printf("ui-art: %s (%dx%d -> %dx)\n", HDTex::LogName(path), src->w, src->h, kx);
                    }
                }
                else
                    fmt::printf("ui-art: %s IGNORED - %dx%d is not an integer multiple of %dx%d\n",
                                HDTex::LogName(path), raw->w, raw->h, src->w, src->h);
                SDL_FreeSurface(raw);
            }
        }
    }

    // The title picture with the other slot layout (CONTINUE shown or gone): composed again, once per change.
    if ( TitlePicture::kUsesPanel && bm->uiArt && bm->uiTitle && bm->uiTitleRows != HDTex::TitleContinueRows() )
    {
        const bool rows = HDTex::TitleContinueRows();
        bm->uiTitleRows = rows;   // also when it fails: never tried again every frame
        SDL_Surface *raw = IMG_Load(s_titleModernPath.c_str());
        SDL_Surface *tl = (raw && raw->w == bm->uiArt->w && raw->h == bm->uiArt->h) ? uiTitleCompose(raw, s_titleClassicPath, rows) : NULL;
        SDL_Surface *cv = tl ? SDL_ConvertSurfaceFormat(tl, like->format->format, 0) : NULL;
        if ( tl ) SDL_FreeSurface(tl);
        if ( raw ) SDL_FreeSurface(raw);
        if ( cv )
        {
            uint8_t am = 255;
            SDL_BlendMode bmode = SDL_BLENDMODE_NONE;
            SDL_GetSurfaceAlphaMod(bm->uiArt, &am);
            SDL_GetSurfaceBlendMode(bm->uiArt, &bmode);
            SDL_SetSurfaceAlphaMod(cv, am);
            SDL_SetSurfaceBlendMode(cv, bmode);
            SDL_FreeSurface(bm->uiArt);
            bm->uiArt = cv;
        }
        else
            fmt::printf("title picture: could not compose it again (%s slots); keeping the one there\n", rows ? "CONTINUE" : "eight");
    }

    // The game may change the alpha mod of a picture between draws (fades).
    if ( bm->uiArt )
    {
        uint8_t am = 255;
        if ( SDL_GetSurfaceAlphaMod(bm->swTex, &am) == 0 )
            SDL_SetSurfaceAlphaMod(bm->uiArt, am);
        *k = bm->uiArtScale;
    }
    return bm->uiArt;
}

// Draw one background picture rect at uiScale n: from its hi-density twin when
// there is one (UI >= 2), else the classic resample.
static void uiBlitArt(ResBitmap *bm, SDL_Rect *srcR, SDL_Surface *dst, SDL_Rect *dstR, int n)
{
    int k = 0;
    SDL_Surface *hi = uiArtFor(bm, dst, &k, n);   // (n = 1: only a composed title, k = 1)
    if ( hi && k >= 1 )
    {
        SDL_Rect s2 = { srcR->x * k, srcR->y * k, srcR->w * k, srcR->h * k };
        if ( s2.w == dstR->w && s2.h == dstR->h )
            SDL_BlitSurface(hi, &s2, dst, dstR);
        else
            uiBlitScaled(hi, &s2, dst, dstR, n);
        return;
    }
    uiBlitScaled(bm->swTex, srcR, dst, dstR, n);
}

size_t GFXEngine::raster_func198(const Common::FLine &arg)
{
    float tX = _field_554 - 1.0;
    float tY = _field_558 - 1.0;

    int y1 = (arg.y1 + 1.0) * tY;
    int y2 = (arg.y2 + 1.0) * tY;
    int x1 = (arg.x1 + 1.0) * tX;
    int x2 = (arg.x2 + 1.0) * tX;

    DrawLineUI(Common::Line(x1, y1, x2, y2),
                      _field_4.r,
                      _field_4.g,
                      _field_4.b);
    return 1;
}


size_t GFXEngine::raster_func199(const Common::Line &arg)
{
    DrawLineUI(Common::Line(_field_54c + arg.x1, _field_550 + arg.y1,
                                   _field_54c + arg.x2, _field_550 + arg.y2),
                      _field_4.r,
                      _field_4.g,
                      _field_4.b );

    return 1;
}

void GFXEngine::sub_420EDC(Common::Line line, uint8_t r, uint8_t g, uint8_t b)
{
    if ( line.ClipBy(_clip) )
    {
        Common::Line tmp2 = line;

        // Clipping is done above, in logical coordinates; DrawLineUI only maps
        // the survivors onto the hi-density surface.
        if ( _inverseClip.IsEmpty() || !tmp2.ClipBy(_inverseClip) )
        {
            DrawLineUI(line, r, g, b);
        }
        else
        {
            if ( tmp2.P2() != line.P2() )
            {
                if ( tmp2.P1() != line.P1() )
                {
                    DrawLineUI(Common::Line(line.P1(), tmp2.P1()), r, g, b);
                    DrawLineUI(Common::Line(tmp2.P2(), line.P2()), r, g, b);
                }
                else
                {
                    DrawLineUI(Common::Line(tmp2.P2(), line.P2()), r, g, b);
                }
            }
            else
            {
                DrawLineUI(Common::Line(line.P1(), tmp2.P1()), r, g, b);
            }
        }
    }
}

size_t GFXEngine::raster_func200(const Common::FLine &arg)
{
    float tX = _field_554 - 1.0;
    float tY = _field_558 - 1.0;

    sub_420EDC (Common::Line( (arg.x1 + 1.0) * tX
                            , (arg.y1 + 1.0) * tY
                            , (arg.x2 + 1.0) * tX
                            , (arg.y2 + 1.0) * tY),
                        _field_4.r,
                        _field_4.g,
                        _field_4.b);

    return 1;
}

size_t GFXEngine::raster_func201(const Common::Line &l)
{
    VHash(&l, sizeof(l));   // (UA_WIN_VERIFY: the map's drawing)
    sub_420EDC( Common::Line( _field_54c + l.x1
                            , _field_550 + l.y1
                            , _field_54c + l.x2
                            , _field_550 + l.y2),
                        _field_4.r,
                        _field_4.g,
                        _field_4.b );

    return 1;
}

size_t GFXEngine::raster_func202(rstr_arg204 *arg)
{
    Common::Rect r1;
    r1.left   = (arg->float4.left   + 1.0) * (arg->pbitm->width / 2);
    r1.top    = (arg->float4.top    + 1.0) * (arg->pbitm->height / 2);
    r1.right  = (arg->float4.right  + 1.0) * (arg->pbitm->width / 2);
    r1.bottom = (arg->float4.bottom + 1.0) * (arg->pbitm->height / 2);

    Common::Rect r2;
    r2.left   = _field_554 * (arg->float14.left   + 1.0);
    r2.top    = _field_558 * (arg->float14.top    + 1.0);
    r2.right  = _field_554 * (arg->float14.right  + 1.0);
    r2.bottom = _field_558 * (arg->float14.bottom + 1.0);
    
    const int n = UiScale();

    SDL_Rect src = r1;
    SDL_Rect dst = Common::Rect(r2.left * n, r2.top * n, r2.right * n, r2.bottom * n);

    // Resampled once, straight to its final density, instead of twice (to
    // 640x480 and then by the GL_LINEAR screen quad).
    MarkScreen(dst);
    uiBlitArt(arg->pbitm, &src, Screen(), &dst, n);
    if ( r2.left <= 0 && r2.top <= 0 && r2.right >= _resolution.x && r2.bottom >= _resolution.y )
        NoteBackdrop(arg->pbitm);   // a full-screen picture: the menus' side fill uses it

    return 1;
}

size_t GFXEngine::raster_func204(rstr_arg204 *arg)
{   
    Common::Rect r1;
    r1.left   = (arg->float4.left   + 1.0) * (arg->pbitm->width / 2);
    r1.top    = (arg->float4.top    + 1.0) * (arg->pbitm->height / 2);
    r1.right  = (arg->float4.right  + 1.0) * (arg->pbitm->width / 2);
    r1.bottom = (arg->float4.bottom + 1.0) * (arg->pbitm->height / 2);

    Common::Rect r2;
    r2.left   = _field_554 * (arg->float14.left   + 1.0);
    r2.top    = _field_558 * (arg->float14.top    + 1.0);
    r2.right  = _field_554 * (arg->float14.right  + 1.0);
    r2.bottom = _field_558 * (arg->float14.bottom + 1.0);
    const bool fullScreen = r2.left <= 0 && r2.top <= 0 && r2.right >= _resolution.x && r2.bottom >= _resolution.y;
    
    if ( _clip.IsIntersects(r2) )
    {
        if ( r2.left < _clip.left )
        {
            r1.left += (_clip.left - r2.left) * r1.Width() / r2.Width();
            r2.left = _clip.left;
        }

        if ( r2.right > _clip.right )
        {
            r1.right += (_clip.right - r2.right) * r1.Width() / r2.Width();
            r2.right = _clip.right;
        }

        if ( r2.top < _clip.top )
        {
            r1.top += (_clip.top - r2.top) * r1.Height() / r2.Height();
            r2.top = _clip.top;
        }

        if ( r2.bottom > _clip.bottom )
        {
            r1.bottom += (_clip.bottom - r2.bottom) * r1.Height() / r2.Height();
            r2.bottom = _clip.bottom;
        }
    
        const int n = UiScale();

        SDL_Rect src = r1;
        SDL_Rect dst = Common::Rect(r2.left * n, r2.top * n, r2.right * n, r2.bottom * n);
        MarkScreen(dst);
        uiBlitArt(arg->pbitm, &src, Screen(), &dst, n);
        if ( fullScreen )
            NoteBackdrop(arg->pbitm);   // a full-screen picture (campaign map, briefing): the menus' side fill
    }

    return 1;
}

void GFXEngine::SetRenderStates(int setAll)
{
//    static const std::array<int, 4> blends = {GL_ZERO, GL_ONE, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA};
    GfxStates *newStates;
    
    if (setAll < 2)
        newStates = &_states;
    else
        newStates = &_lastStates;
    
    bool forceSetShader = false;
    if (setAll)
        forceSetShader = true;
    
    if (_glext)
    {
        if (setAll || (newStates->Prog.ID != _lastStates.Prog.ID))
        {
            if (_vbo && _lastStates.Prog.ID)
            {
                if (_lastStates.Prog.PosLoc != -1)
                    Glext::GLDisableVertexAttribArray(_lastStates.Prog.PosLoc);
                
                if (_lastStates.Prog.ColorLoc != -1)
                    Glext::GLDisableVertexAttribArray(_lastStates.Prog.ColorLoc);
                
                if (_lastStates.Prog.UVLoc != -1)
                    Glext::GLDisableVertexAttribArray(_lastStates.Prog.UVLoc);

                if (_lastStates.Prog.NormalLoc != -1)
                    Glext::GLDisableVertexAttribArray(_lastStates.Prog.NormalLoc);

                if (_lastStates.Prog.TangentLoc != -1)
                    Glext::GLDisableVertexAttribArray(_lastStates.Prog.TangentLoc);
            }
            
            Glext::GLUseProgram(newStates->Prog.ID);
            _statProg++;
            
            forceSetShader = true;
            
            if (_vbo && newStates->Prog.ID)
            {
                if (newStates->Prog.PosLoc != -1)
                    Glext::GLEnableVertexAttribArray(newStates->Prog.PosLoc);
                
                if (newStates->Prog.ColorLoc != -1)
                    Glext::GLEnableVertexAttribArray(newStates->Prog.ColorLoc);

                if (newStates->Prog.NormalLoc != -1)
                    Glext::GLEnableVertexAttribArray(newStates->Prog.NormalLoc);

                if (newStates->Prog.TangentLoc != -1)
                    Glext::GLEnableVertexAttribArray(newStates->Prog.TangentLoc);
            }
        }
    }
    
    if (_vbo)
    {        
        if (setAll || (newStates->DataBuf != _lastStates.DataBuf))
        {
            Glext::GLBindBuffer(GL_ARRAY_BUFFER, newStates->DataBuf);
        }
        
        if (setAll || (newStates->IndexBuf != _lastStates.IndexBuf))
        {
            Glext::GLBindBuffer(GL_ELEMENT_ARRAY_BUFFER, newStates->IndexBuf);
        }
        
        if (forceSetShader || (newStates->Tex != _lastStates.Tex))
        {
            if (newStates->Tex)
            {
                if (newStates->Prog.UVLoc != -1)
                    Glext::GLEnableVertexAttribArray(newStates->Prog.UVLoc);
                
                glBindTexture(GL_TEXTURE_2D, newStates->Tex);
                _statTex++;

                _vboStatesBlock.Textured = 1;
            }
            else
            {
                if (newStates->Prog.UVLoc != -1)
                    Glext::GLDisableVertexAttribArray(newStates->Prog.UVLoc);
                
                glBindTexture(GL_TEXTURE_2D, 0);

                _vboStatesBlock.Textured = 0;
            }
            _vboStatesChanged = true;
        }
        
        // Fog.x / AlphaFog.x: 0 off, 1 fade by view depth, 2 by true distance (View shape, gfx.h _fogFlag)
        if ((forceSetShader || (newStates->Fog != _lastStates.Fog) ||
            (newStates->FogLength != _lastStates.FogLength) ||
            (newStates->FogStart != _lastStates.FogStart) ||
            (newStates->Fog && _vboStatesBlock.Fog != _fogFlag)) )
        {
            if (newStates->Fog)
            {
                _vboStatesBlock.Fog = _fogFlag;
                _vboStatesBlock.FogStart = newStates->FogStart;
                _vboStatesBlock.FogLength = newStates->FogLength;
            }
            else
            {
                _vboStatesBlock.Fog = 0.0;
            }
            _vboStatesChanged = true;
        }
        
        if ((forceSetShader || (newStates->AFog != _lastStates.AFog) ||
            (newStates->AFogLength != _lastStates.AFogLength) ||
            (newStates->AFogStart != _lastStates.AFogStart) ||
            (newStates->AFog && _vboStatesBlock.AFog != _fogFlag)) )
        {
            if (newStates->AFog)
            {
                _vboStatesBlock.AFog = _fogFlag;
                _vboStatesBlock.AFogStart = newStates->AFogStart;
                _vboStatesBlock.AFogLength = newStates->AFogLength;
            }
            else
            {
                _vboStatesBlock.AFog = 0.0;
            }
            _vboStatesChanged = true;
        }
        
        if (forceSetShader || (newStates->Shaded != _lastStates.Shaded))
        {
            if (newStates->Shaded)
            {
                _vboStatesBlock.Flat = 0;
            }
            else
            {
                _vboStatesBlock.Flat = 1;
            }
            _vboStatesChanged = true;
        }
        
        if (setAll || (newStates->AlphaTest != _lastStates.AlphaTest))
        {
            if (newStates->AlphaTest == false)
            {
                _vboStatesBlock.ATest = 0;
            }
            else
            {
                _vboStatesBlock.ATest = 1;
            }
            _vboStatesChanged = true;
        }
    }
#ifndef UA_GLES // fixed-function state: does not exist in GLES (the VBO path is forced there)
    else
    {
        if (setAll || (newStates->Stipple != _lastStates.Stipple))
        {
        }

        if (setAll || (newStates->Fog != _lastStates.Fog) ||
            (newStates->FogLength != _lastStates.FogLength) ||
            (newStates->FogStart != _lastStates.FogStart) )
        {
            if (newStates->Fog)
            {
                glEnable(GL_FOG);
                glFogf(GL_FOG_DENSITY, 1.0);
                glFogi(GL_FOG_MODE, GL_LINEAR);
                glHint(GL_FOG_HINT, GL_DONT_CARE);

                float fcolors[4] = {0.0, 0.0, 0.0, 1.0};

                glFogfv(GL_FOG_COLOR, fcolors);
                
                glFogf(GL_FOG_START, newStates->FogStart);
                glFogf(GL_FOG_END, newStates->FogStart + newStates->FogLength);
            }
            else
            {
                glDisable(GL_FOG);
            }
        }
        
        if (setAll || (newStates->Shaded != _lastStates.Shaded))
        {
            if (newStates->Shaded)
                glShadeModel(GL_SMOOTH);
            else
                glShadeModel(GL_FLAT);
        }
        
        if (setAll || (newStates->Tex != _lastStates.Tex))
        {
            if (newStates->Tex)
            {
                glEnable(GL_TEXTURE_2D);
                glBindTexture(GL_TEXTURE_2D, newStates->Tex);
                glEnableClientState(GL_TEXTURE_COORD_ARRAY);
            }
            else
            {
                glDisable(GL_TEXTURE_2D);
                glBindTexture(GL_TEXTURE_2D, 0);
                glDisableClientState(GL_TEXTURE_COORD_ARRAY);
            }
        }
        
        if (setAll || (newStates->AlphaTest != _lastStates.AlphaTest))
        {
            if (newStates->AlphaTest == false)
            {
                glDisable(GL_ALPHA_TEST);
            }
            else
            {
                glEnable(GL_ALPHA_TEST);
                glAlphaFunc(GL_GREATER, 0.0);
            }
        }
    }
#endif
    
    if (setAll || (newStates->DepthTest != _lastStates.DepthTest))
    {
        if (newStates->DepthTest)
        {
            glEnable(GL_DEPTH_TEST);
            glDepthFunc(GL_LEQUAL);
        }
        else
        {
            glDisable(GL_DEPTH_TEST);
        }
    }

    if (setAll || (newStates->Tex != _lastStates.Tex)
               || (newStates->LinearFilter != _lastStates.LinearFilter)
               || (newStates->TexMip != _lastStates.TexMip) )
    {
        if (newStates->Tex)
        {
            if (newStates->LinearFilter)
            {
                // This per-bind stamp used to force plain GL_LINEAR, silently
                // discarding the mipmap MIN filter AllocTexture set at upload
                // time — mipmaps/anisotropy were dead in the live 3D path
                // (distant terrain shimmered). Textures with a chain now keep
                // trilinear sampling; chainless ones stay on GL_LINEAR.
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                                newStates->TexMip ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
            }
            else
            {
                // Authentic unfiltered look (gfx.filter=off / ZEROTRACY
                // colorkey sprites) — deliberately no mip sampling here.
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            }
        }
    }
    
    if (setAll || (newStates->SrcBlend != _lastStates.SrcBlend)
                   || (newStates->DstBlend != _lastStates.DstBlend))
    {
        if (_vrBlendSep)
            _vrBlendSep(newStates->SrcBlend, newStates->DstBlend, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        else
            glBlendFunc(newStates->SrcBlend, newStates->DstBlend);
    }

#ifndef UA_GLES
    // Texture environment: only for the engine's legacy draw branch (gfx.vbo = false) and only where the context
    // has one (_texEnv, asked in Init). The shader renderer combines texture and colour in its shaders; its 4.1
    // core context refused every call with GL_INVALID_OPERATION, several times a frame. The legacy branch on a
    // core context (entry points missing) has no texture environment either: the calls would only fail there.
    if (!_vbo && _texEnv && (setAll || (newStates->TexBlend != _lastStates.TexBlend)))
    {
        if (newStates->TexBlend == 0)
            glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
        else if (newStates->TexBlend == 1)
        {
            glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
            glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
            glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
        }
        else if (newStates->TexBlend == 2)
            glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    }
#endif

    if (setAll || (newStates->AlphaBlend != _lastStates.AlphaBlend))
    {
        if (newStates->AlphaBlend)
            glEnable(GL_BLEND);
        else
            glDisable(GL_BLEND);
    }

    if (setAll || (newStates->Zwrite != _lastStates.Zwrite))
    {
        if (newStates->Zwrite)
            glDepthMask(GL_TRUE);
        else
            glDepthMask(GL_FALSE);
    }

    if (setAll < 2)
        _lastStates = _states;
}

void GFXEngine::RenderingMeshOld(TRenderNode *nod)
{
#ifndef UA_GLES // legacy client-array path; GLES always takes the VBO path
    if ( !_sceneBeginned )
        return;
    
    if (!nod)
        return;
    
    TMesh *mesh = nod->Mesh;
    
    if (!mesh)
        return;
    
    uint32_t flags = nod->Flags;

    _states.Shaded = false;
    _states.Stipple = false;
    _states.SrcBlend = GL_ONE;
    _states.DstBlend = GL_ZERO;
    _states.TexBlend = 0; //REPLACE
    _states.AlphaBlend = false;
    _states.Zwrite = true;
    _states.Tex = 0;
    _states.TexMip = false;
    _states.LinearFilter = (_filter != 0);
    _states.Fog = false;
    _states.AlphaTest = false;
    _states.AFog = false;
    _states.Prog = TShaderProg();
    
    bool useComputedColor = false;

    if ( flags & RFLAGS_TEXTURED )
    {
        if (nod->Tex)
        {
            _states.Tex = nod->Tex->hwTex;
            _states.TexMip = nod->Tex->hwTexMips;
        }
    }

    if ( flags & RFLAGS_SHADED )
    {
        _states.TexBlend = 2; //MODULATE
        _states.Shaded = true;
    }
    
    if ( flags & RFLAGS_FOG )
    {
        _states.Fog = true;
        _states.FogStart = nod->FogStart;
        _states.FogLength = nod->FogLength;
    }
    
    if ( flags & RFLAGS_LUMTRACY )
    {
        if ( !_zbuf_when_tracy )
            _states.Zwrite = false;

        if ( can_destblend )
        {
            _states.AlphaBlend = true;
            _states.TexBlend = 1; //MODULATEALPHA;
            _states.SrcBlend = GL_ONE;
            _states.DstBlend = GL_ONE;
            _states.Shaded = false;
        }
        else if ( can_srcblend )
        {
            _states.AlphaBlend = true;
            _states.TexBlend = 1; //MODULATEALPHA;
            _states.SrcBlend = GL_SRC_ALPHA;
            _states.DstBlend = GL_ONE_MINUS_SRC_ALPHA;
            _states.Shaded = false;
        }
        else if ( can_stippling )
        {
            _states.AlphaBlend = true;
            _states.TexBlend = 1; //MODULATEALPHA;
            _states.SrcBlend = GL_SRC_ALPHA;//D3DBLEND_SRCALPHA;, 
            _states.DstBlend = GL_ONE_MINUS_SRC_ALPHA;//D3DBLEND_INVSRCALPHA;
            _states.Stipple = true;
            _states.Shaded = false;
        }
    }
    else if ( flags & RFLAGS_ZEROTRACY )
    {
        _states.AlphaTest = true;        

        if ( _pixfmt->BytesPerPixel != 1 )
        {
            _states.SrcBlend = GL_SRC_ALPHA;//D3DBLEND_SRCALPHA;, 
            _states.DstBlend = GL_ONE_MINUS_SRC_ALPHA;//D3DBLEND_INVSRCALPHA;
        }

        _states.AlphaBlend = true;
        _states.LinearFilter = false;
        _states.TexBlend = 2; //MODULATE
    }

    if (flags & RFLAGS_SKY)
    {
        _states.Fog = false;
        _states.Shaded = true;
    }
    else if (flags & RFLAGS_FALLOFF)
    {
        float transDist = System::IniConf::GfxSkyDistance.Get<int>();
        float transLen = System::IniConf::GfxSkyLength.Get<int>();

        for(TVertex &v : mesh->Vertexes)
        {
            v.ComputedColor = v.Color;

            float distance = nod->TForm.Transform( v.Pos ).XZ().length();

            if (distance > transDist)
            {
                float prc = (distance - transDist) / transLen;
                if (prc > 1.0)
                    prc = 1.0;
                if (prc < 0.0)
                    prc = 0.0;

                prc = (1.0 - prc);

                v.ComputedColor.a *= prc;

                useComputedColor = true;
            }
        }

        if (useComputedColor)
        {
            _states.Zwrite = true;
            _states.AlphaBlend = true;
            _states.TexBlend = 2; // MODULATE
            _states.SrcBlend = GL_SRC_ALPHA;

            if (flags & RFLAGS_LUMTRACY)
                _states.DstBlend = GL_ONE;
            else
                _states.DstBlend = GL_ONE_MINUS_SRC_ALPHA;

            _states.Shaded = true;
            _states.Stipple = false;
        }
    }
    
    if (flags & RFLAGS_COMPUTED_COLOR)
        useComputedColor = true;
    
    if (flags & RFLAGS_DISABLE_ZWRITE)
        _states.Zwrite = false;

    if (flags & RFLAGS_FX_ALPHA) // reforge fx only; never set on original meshes
    {
        _states.AlphaBlend = true;
        _states.AlphaTest = false;
        _states.Stipple = false;
        _states.Shaded = false;
        _states.TexBlend = 1;
        _states.SrcBlend = GL_SRC_ALPHA;
        _states.DstBlend = GL_ONE_MINUS_SRC_ALPHA;
        _states.Zwrite = false;
    }

    SetRenderStates(0);

    SetModelViewMatrix( nod->TForm );
  
    glVertexPointer(3, GL_FLOAT, sizeof(TVertex), &mesh->Vertexes[0].Pos);
    
    if (useComputedColor)
        glColorPointer(4, GL_FLOAT, sizeof(TVertex), &mesh->Vertexes[0].ComputedColor);
    else
        glColorPointer(4, GL_FLOAT, sizeof(TVertex), &mesh->Vertexes[0].Color);
    
    if (flags & RFLAGS_TEXTURED)
    {
        if ( (flags & RFLAGS_DYNAMIC_TEXTURE) && nod->coordsID >= 0 )
            glTexCoordPointer(2, GL_FLOAT, sizeof(tUtV), nod->Mesh->CoordsCache.at( nod->coordsID ).Coords.data());
        else
            glTexCoordPointer(2, GL_FLOAT, sizeof(TVertex), &mesh->Vertexes[0].TexCoord);
    }
    
    glDrawElements(GL_TRIANGLES, mesh->Indixes.size(), GLINDEXTYPE, mesh->Indixes.data());
#endif
}

void GFXEngine::RenderingMesh(TRenderNode *nod)
{
    if ( !_sceneBeginned )
        return;
    
    if (!nod)
        return;
    
    TMesh *mesh = nod->Mesh;
    
    if (!mesh)
        return;
    
    uint32_t flags = nod->Flags;

    _states.Shaded = false;
    _states.Stipple = false;
    _states.SrcBlend = GL_ONE;
    _states.DstBlend = GL_ZERO;
    _states.TexBlend = 0; //REPLACE
    _states.AlphaBlend = false;
    _states.Zwrite = true;
    _states.Tex = 0;
    _states.TexMip = false;
    _states.LinearFilter = (_filter != 0);
    _states.Fog = false;
    _states.AlphaTest = false;
    _states.AFog = false;
    _states.Prog = _stdShaderProg;
    
    if ( flags & RFLAGS_TEXTURED )
    {
        if (nod->Tex)
        {
            _states.Tex = nod->Tex->hwTex;
            _states.TexMip = nod->Tex->hwTexMips;
        }
    }

    if ( flags & RFLAGS_SHADED )
    {
        _states.TexBlend = 2; //MODULATE
        _states.Shaded = true;
    }
    
    if ( flags & RFLAGS_FOG )
    {
        _states.Fog = true;
        _states.FogStart = nod->FogStart;
        _states.FogLength = nod->FogLength;
    }
    
    if ( flags & RFLAGS_LUMTRACY )
    {
        if ( !_zbuf_when_tracy )
            _states.Zwrite = false;

        if ( can_destblend )
        {
            _states.AlphaBlend = true;
            _states.TexBlend = 1; //MODULATEALPHA;
            _states.SrcBlend = GL_ONE;
            _states.DstBlend = GL_ONE;
            _states.Shaded = false;
        }
        else if ( can_srcblend )
        {
            _states.AlphaBlend = true;
            _states.TexBlend = 1; //MODULATEALPHA;
            _states.SrcBlend = GL_SRC_ALPHA;
            _states.DstBlend = GL_ONE_MINUS_SRC_ALPHA;
            _states.Shaded = false;
        }
        else if ( can_stippling )
        {
            _states.AlphaBlend = true;
            _states.TexBlend = 1; //MODULATEALPHA;
            _states.SrcBlend = GL_SRC_ALPHA;//D3DBLEND_SRCALPHA;, 
            _states.DstBlend = GL_ONE_MINUS_SRC_ALPHA;//D3DBLEND_INVSRCALPHA;
            _states.Stipple = true;
            _states.Shaded = false;
        }
    }
    else if ( flags & RFLAGS_ZEROTRACY )
    {
        _states.AlphaTest = true;        

        if ( _pixfmt->BytesPerPixel != 1 )
        {
            _states.SrcBlend = GL_SRC_ALPHA;//D3DBLEND_SRCALPHA;, 
            _states.DstBlend = GL_ONE_MINUS_SRC_ALPHA;//D3DBLEND_INVSRCALPHA;
        }

        _states.AlphaBlend = true;
        _states.LinearFilter = false;
        _states.TexBlend = 2; //MODULATE
    }

    if (flags & RFLAGS_SKY)
    {
        _states.Fog = false;
        _states.Shaded = true;
    }
    else if (flags & RFLAGS_FALLOFF)
    {
        _states.Zwrite = true;
        _states.AlphaBlend = true;
        _states.TexBlend = 2; // MODULATE
        _states.SrcBlend = GL_SRC_ALPHA;

        if (flags & RFLAGS_LUMTRACY)
            _states.DstBlend = GL_ONE;
        else
            _states.DstBlend = GL_ONE_MINUS_SRC_ALPHA;

        _states.Shaded = true;
        _states.Stipple = false;
        
        _states.AFog = true; 
        _states.AFogStart = System::IniConf::GfxSkyDistance.Get<int>();
        _states.AFogLength = System::IniConf::GfxSkyLength.Get<int>();
    }
    
    if (flags & RFLAGS_DISABLE_ZWRITE)
        _states.Zwrite = false;

    if (flags & RFLAGS_FX_ALPHA) // reforge fx only; never set on original meshes
    {
        _states.AlphaBlend = true;
        _states.AlphaTest = false;
        _states.Stipple = false;
        _states.Shaded = false;
        _states.TexBlend = 1;
        _states.SrcBlend = GL_SRC_ALPHA;
        _states.DstBlend = GL_ONE_MINUS_SRC_ALPHA;
        _states.Zwrite = false;
    }

    // Reforge: only meshes with modern material maps switch program. Sky and
    // additive (lumtracy) passes stay legacy - they are emitters, not lit.
    const bool v2 = _renderV2 && nod->Pbr && _v2ShaderProg.ID &&
                    !(flags & (RFLAGS_SKY | RFLAGS_LUMTRACY));
    if (v2)
        _states.Prog = _v2ShaderProg;
    // Reforge shadows: legacy receivers of the world frame (never at level 0).
    else if (_shadowFrame && ShadowLegacyReceiver(nod))
        _states.Prog = _shdStdProg;
    // Reforge ground: only tagged ground-atlas draws, only with UA_R2_GROUND.
    const bool gnd = !v2 && _groundOn && GroundUse(nod);
    if (gnd)
        _states.Prog = _gndShaderProg;
    // Reforge ATMOSPHERE: legacy mesh draws take the haze/grade program (never at ATMOS 0: no program exists).
    const bool atm = !v2 && !gnd && _atmStdProg.ID && AtmosLegacyUse(nod, flags);
    if (atm)
        _states.Prog = _atmStdProg;

    _states.DataBuf = nod->Mesh->glDataBuf;
    _states.IndexBuf = nod->Mesh->glIndexBuf;

    if (GlowPass::Replaying())
        GlowPass::ReplayStates(_states, nod);
    
    SetRenderStates(0);
    
    SetModelViewMatrix(nod->TForm);

    if (v2)
        RenderingMeshV2Setup(nod);
    else if (gnd)
        RenderingMeshGroundSetup(nod);
    else if (atm)
    {
        AtmosStdSetup(nod);
        ShadowAtmDraw(); // shadows on atmos legacy draws (no GL call at SHADOWS 0)
    }

    Glext::GLVertexAttribPointer(_lastStates.Prog.PosLoc, 3, GL_FLOAT, GL_FALSE,  sizeof(TVertex), (void *)offsetof(TVertex, Pos));
    
    if (flags & RFLAGS_COMPUTED_COLOR)
        Glext::GLVertexAttribPointer(_lastStates.Prog.ColorLoc, 4, GL_FLOAT, GL_FALSE,  sizeof(TVertex), (void *)offsetof(TVertex, ComputedColor));
    else
        Glext::GLVertexAttribPointer(_lastStates.Prog.ColorLoc, 4, GL_FLOAT, GL_FALSE,  sizeof(TVertex), (void *)offsetof(TVertex, Color));
    
    if (flags & RFLAGS_TEXTURED)
    {
        if ( (flags & RFLAGS_DYNAMIC_TEXTURE) && nod->coordsID >= 0 )
            Glext::GLVertexAttribPointer(_lastStates.Prog.UVLoc, 2, GL_FLOAT, GL_FALSE,  sizeof(tUtV), (void *)(size_t)nod->Mesh->CoordsCache.at( nod->coordsID ).BufferPos);
        else
            Glext::GLVertexAttribPointer(_lastStates.Prog.UVLoc, 2, GL_FLOAT, GL_FALSE,  sizeof(TVertex), (void *)offsetof(TVertex, TexCoord));
    }
    
    CommitUBOParameters();    
#ifdef UA_VR_ENABLED
    if ( (flags & RFLAGS_VR_NOCLIP) && _vrClipOn ) // VR: a unit in the hand, outside the slab
    {
        static const float zero[16] = {0};
        VRClipUniforms(_lastStates.Prog.ID, zero);
        glDrawElements(GL_TRIANGLES, mesh->Indixes.size(), GLINDEXTYPE, NULL);
        VRClipUniforms(_lastStates.Prog.ID, _vrClip);
    }
    else
#endif
    glDrawElements(GL_TRIANGLES, mesh->Indixes.size(), GLINDEXTYPE, NULL);
    _statDraws++;
}

void GFXEngine::RenderNode(TRenderNode *node)
{
    if (!node)
        return;
    
    switch(node->Type)
    {
        case TRenderNode::TYPE_MESH:
            if (_vbo)
                RenderingMesh(node);
            else
                RenderingMeshOld(node);
            break;
            
        case TRenderNode::TYPE_PARTICLE:
        {
            if (_vbo)
                RenderingMesh(node);
            else
                RenderingMeshOld(node);
        }
            break;
            
        default:
            break;
    }
}

void GFXEngine::QueueRenderMesh(TRenderNode *nod)
{
    if (!nod)
        return;
    
    TMesh *mesh = nod->Mesh;    
    if (!mesh)
        return;
#ifdef UA_VR_ENABLED
    if (_vrCapture) // VR: diorama batch build (the node's mesh is copied by the caller)
    {
        _vrCapture->emplace_back(TRenderNode::TYPE_MESH);
        TRenderNode &c = _vrCapture->back();
        c.Mesh = nod->Mesh == &nod->LocalMesh ? NULL : nod->Mesh; // local copies are not batched
        c.coordsID = nod->coordsID;
        c.Tex = nod->Tex;
        c.Pbr = nod->Pbr;
        c.Flags = nod->Flags;
        c.Color = nod->Color;
        c.TForm = nod->TForm;
        c.FogStart = nod->FogStart;
        c.FogLength = nod->FogLength;
        return;
    }
    if (_vrDropQueue)
        return;
    _vrQueued++;
#endif
    
    uint32_t flags = nod->Flags;
    
    if (flags & RFLAGS_SKY)
        _renderSkyBoxList.push_back(nod);
    else if (flags & RFLAGS_ZEROTRACY)
        _renderZeroTracyList.push_back(nod);
    else if (flags & RFLAGS_LUMTRACY)
        _renderLumaTracyList.push_back(nod);
    else
        _renderSolidList.push_back(nod);
}

// Render queues are vectors sorted with std::stable_sort (the old std::list sort
// was stable too, so the draw order is unchanged); they keep their capacity
// between frames instead of allocating one list node per queued mesh.
// Vector queues + stable sort as in DroidUA (eightiesjapan), GPL-2.
void GFXEngine::DrainQueue(std::vector<TRenderNode *> &queue, bool glow)
{
    // Indexed with a live size: a node queued while drawing is still drawn,
    // as with the old front()/pop_front() loop.
    for (size_t i = 0; i < queue.size(); i++)
    {
        TRenderNode *node = queue[i];
        if (glow)
            GlowPass::Collect( node );
        RenderNode( node );
    }
    queue.clear();
}

void GFXEngine::Rasterize(uint32_t RasterEtapes)
{
    if (RasterEtapes & RASTER_SKY)
    {
        std::stable_sort(_renderSkyBoxList.begin(), _renderSkyBoxList.end(), TRenderNode::CompareSolid);
        DrainQueue(_renderSkyBoxList, false);
    }
    
    if (RasterEtapes & RASTER_SOLID)
    {
        if (_shadowWorld) // reforge shadows: world frame, level > 0 only
            ShadowPass();

        std::stable_sort(_renderSolidList.begin(), _renderSolidList.end(), TRenderNode::CompareSolid);
        DrainQueue(_renderSolidList, false);
    }
    
    if (RasterEtapes & RASTER_ZEROTR)
    {
        std::stable_sort(_renderZeroTracyList.begin(), _renderZeroTracyList.end(), TRenderNode::CompareSolid);
        DrainQueue(_renderZeroTracyList, false);
    }
    
    if (RasterEtapes & RASTER_LUMATR)
    {
        std::stable_sort(_renderLumaTracyList.begin(), _renderLumaTracyList.end(), TRenderNode::CompareTransparent);
        DrainQueue(_renderLumaTracyList, true);
    }
}


void GFXEngine::RasterizePasses(int passes, const std::function<void(int)> &before, const std::function<void(int)> &after)
{
    std::stable_sort(_renderSkyBoxList.begin(), _renderSkyBoxList.end(), TRenderNode::CompareSolid);
    std::stable_sort(_renderSolidList.begin(), _renderSolidList.end(), TRenderNode::CompareSolid);
    std::stable_sort(_renderZeroTracyList.begin(), _renderZeroTracyList.end(), TRenderNode::CompareSolid);
    std::stable_sort(_renderLumaTracyList.begin(), _renderLumaTracyList.end(), TRenderNode::CompareTransparent);

    // reforge shadows - one shadow map per frame for both eyes. Rasterize() runs this before its solid
    // list; the map is view-independent (camera-relative world, the centre eye's pose: the eye offset only
    // lives in the per-eye projection), so both eyes sample the same cascades. Off unless SHADOWS > 0.
    if (_shadowWorld)
        ShadowPass();

    for (int pass = 0; pass < passes; pass++)
    {
        if (before)
            before(pass);

        for (TRenderNode *n : _renderSkyBoxList)
            RenderNode(n);
        for (TRenderNode *n : _renderSolidList)
            RenderNode(n);
        for (TRenderNode *n : _renderZeroTracyList)
            RenderNode(n);
        for (TRenderNode *n : _renderLumaTracyList)
            RenderNode(n);

        if (after)
            after(pass);
    }

    _renderSkyBoxList.clear();
    _renderSolidList.clear();
    _renderZeroTracyList.clear();
    _renderLumaTracyList.clear();
}

void GFXEngine::SetVRMode(bool on, uint32_t (*defaultFbo)(), void (*blendSep)(GLenum, GLenum, GLenum, GLenum))
{
    _vrMode = on;
    _vrDefaultFbo = on ? defaultFbo : NULL;
    _vrBlendSep = on ? blendSep : NULL;
    if (on && _uboRingMode == 0 && !_uboRing)
        _uboRingMode = -1; // (re)try the UBO ring now that VR is on
    if (on)
        _colorEffects = 0; // the eyes are the post-process targets in VR
    if (on)
        _scrTiled = false; // the UI tiled 2D surface is a flat-only path (VR has its own)
    SetRenderStates(2); // re-apply the cached state through the new blend path
}

#ifdef UA_VR_ENABLED
// the program must be bound
void GFXEngine::VRClipUniforms(uint32_t prog, const float *p)
{
    static const char *names[4] = {"DioClip[0]", "DioClip[1]", "DioClip[2]", "DioClip[3]"};
    for (int i = 0; i < 4; i++)
    {
        const GLint loc = Glext::GLGetUniformLocation(prog, names[i]);
        if (loc >= 0)
            Glext::GLUniform4f(loc, p[i * 4], p[i * 4 + 1], p[i * 4 + 2], p[i * 4 + 3]);
    }
}

void GFXEngine::SetVRClipPlanes(const float *planes16)
{
    static const float zero[16] = {0};
    const float *p = planes16 ? planes16 : zero;
    for (int i = 0; i < 16; i++)
        _vrClip[i] = p[i];
    _vrClipOn = planes16 != NULL;
    const uint32_t progs[2] = {_stdShaderProg.ID, _v2ShaderProg.ID};
    bool any = false;
    for (uint32_t id : progs)
    {
        if (!id || Glext::GLGetUniformLocation(id, "DioClip[0]") < 0)
            continue;
        Glext::GLUseProgram(id);
        VRClipUniforms(id, p);
        any = true;
    }
    if (any)
        Glext::GLUseProgram(_lastStates.Prog.ID);
}
#endif

void GFXEngine::raster_func207(int id, TileMap *t)
{
    if ( _tiles[id] != t )
        _uiArtGen++;   // window keys (WinSlot) never reuse a drawing made with another sheet
    _tiles[id] = t;
}

TileMap *GFXEngine::raster_func208(int id)
{
    return _tiles[id];
}

int GFXEngine::raster_func208(TileMap *t)
{
    if ( t )
    {
        for (int i = 0; i < 256; i++)
        {
            if (_tiles[i] == t)
                return i;
        }
    }
    return -1;
}

void GFXEngine::ProcessDrawSeq(const CmdStream &drawSeq, const CmdIncludes *includes)
{
#ifdef UA_TEST_HOOKS
    if ( _vHashOn )
    {
        VHash(drawSeq.data(), drawSeq.size());
        if ( includes )
            for (const CmdStream *inc : *includes)
                inc ? VHash(inc->data(), inc->size()) : VHash("", 1);
    }
#endif
    struct CmdStkEntr
    {
        const CmdStream &seq;
        const int32_t pos;
    };
    
    int v11;

    int bytesPerColor = ScreenSurface->format->BytesPerPixel; // metadata only: no FlushFills()

    int32_t curPos = 0;
    const CmdStream *curStream = &drawSeq;

    // Everything in this interpreter stays in LOGICAL pixels - including the
    // negative-x wrap below, hence the divide.
    const int uiN = UiScale();
    int w_pixels = ScreenSurface->pitch / bytesPerColor / uiN;
    TileMap *tile = NULL;

    int x_out = 0;
    int y_out = 0;

    int x_out_txt = 0;
    int y_out_txt = 0;
    int txt_flag = 0;

    int y_pos_line = 0;
    int x_pos_line = 0;

    int halfWidth = _resolution.x / 2;
    int halfHeight = _resolution.y / 2;

    int line_width = 0;
    int line_height = 0;

    //if v11 = 0 - clone first column of tile  (count = line_width)
    //if v11 = 1 - normal copy of tile
    v11 = 1;


    int x_off = 0;
    int y_off = 0;

    std::stack<CmdStkEntr> Stack;

    while ( 1 )
    {
        int v13 = FontUA::get_u8(*curStream, &curPos);

        if ( v13 )
        {
            Common::PointRect &chrr = tile->map[v13];

            int cpy_width;

            if ( line_width )
                cpy_width = line_width - x_off;
            else
                cpy_width = chrr.w - x_off;

            int cpy_height = line_height - y_off;

            //SDL_Rect srcR, dstR;
            Common::Rect dstR(x_out, y_out, x_out + cpy_width, y_out + cpy_height);            
            /*dstR.x = x_out;
            dstR.y = y_out;
            dstR.w = cpy_width;
            dstR.h = cpy_height;*/
            
            Common::Rect srcR;
            srcR.left = chrr.x + x_off;
            srcR.top = chrr.y + y_off;
            srcR.bottom = chrr.y + y_off + cpy_height;
            
            if (v11)
                srcR.right = chrr.x + x_off + cpy_width;
            else
                srcR.right = chrr.x + x_off + 1;

            // The one final SDL call of the tile interpreter. Source and
            // destination are multiplied by the SAME factor, edge to edge, so
            // DrawFill's repeat maths (dw/sw, dw%sw, the sh row wrap) comes out
            // identical - the pattern is the classic one at uiN x the density.
            SDL_Surface *sheet = DrawFailAid(DRAWFAIL_SHEET) ? NULL : UiSheetFor(tile);
            if ( !sheet && uiN > 1 )
                _drawFail = true;   // the hi-density sheet could not be made: a 1x fallback is drawn

            if ( sheet )
            {
                MarkScreen(dstR.left * uiN, dstR.top * uiN, (dstR.right - dstR.left) * uiN, (dstR.bottom - dstR.top) * uiN);
                QueueFill(sheet,
                          Common::Rect(srcR.left * uiN, srcR.top * uiN, srcR.right * uiN, srcR.bottom * uiN),
                          Common::Rect(dstR.left * uiN, dstR.top * uiN, dstR.right * uiN, dstR.bottom * uiN));
            }
            else
            {
                MarkScreen(dstR.left, dstR.top, dstR.right - dstR.left, dstR.bottom - dstR.top);
                QueueFill(tile->img->GetSwTex(), srcR, dstR);
            }


            /*srcR.h = cpy_height;
            
            if (v11)
                srcR.w = cpy_width;
            else
                srcR.w = 1;
            
            for(int i = 0; i < cpy_width; i += srcR.w)
            {
                SDL_BlitSurface(tile->img->GetSwTex(), &srcR, Screen(), &dstR);
                dstR.x += srcR.w;
            }*/     

            line_width = 0;
            x_off = 0;
            x_out += cpy_width;
            v11 = 1;
        }
        else // 0
        {
            int opcode = FontUA::get_u8(*curStream, &curPos);

            switch ( opcode )
            {
            case 0: // End
                
                if (Stack.empty())
                {
                    DrawScreenText();
                    return;
                }
                
                curPos = Stack.top().pos;
                curStream = &Stack.top().seq;
                
                Stack.pop();
                break;

            case 1: // x pos from center
                x_out = halfWidth + FontUA::get_s16(*curStream, &curPos);
                x_pos_line = x_out;

                y_pos_line = y_out;
                y_off = 0;

                line_height = tile->h;
                break;

            case 2: // y pos from center
                y_out = halfHeight + FontUA::get_s16(*curStream, &curPos);
                x_pos_line = x_out;

                y_pos_line = y_out;
                y_off = 0;

                line_height = tile->h;
                break;

            case 3: //xpos
                x_out = FontUA::get_s16(*curStream, &curPos);
                if ( x_out < 0 )
                    x_out += w_pixels;

                x_pos_line = x_out;
                y_pos_line = y_out;

                line_height = tile->h;
                y_off = 0;
                break;

            case 4: //ypos
                y_out = FontUA::get_s16(*curStream, &curPos);
                if ( y_out < 0 )
                    y_out += _resolution.y;

                x_pos_line = x_out;
                y_pos_line = y_out;

                line_height = tile->h;
                y_off = 0;
                break;

            case 5: //add to x pos
                x_out += FontUA::get_s16(*curStream, &curPos);
                break;

            case 6: //add to y pos
                y_out += FontUA::get_s16(*curStream, &curPos);
                break;

            case 7: //next line
                y_out = (line_height - y_off) + y_pos_line;
                y_pos_line = y_out;
                x_out = x_pos_line;

                y_off = 0;
                line_height = tile->h;
                break;

            case 8: // Select tileset
                tile = _tiles[FontUA::get_u8(*curStream, &curPos)];
                break;

            case 9: // Include another cmdlist source
            {
                int azaza = FontUA::get_u8(*curStream, &curPos);
                Stack.push( {*curStream, curPos} );
                curPos = 0;
                curStream = includes->at(azaza);
            }
            break;

            case 10:
                line_width = FontUA::get_u8(*curStream, &curPos);

                v11 = 0;
                x_off = 0;

                break;

            case 11:

                line_width = FontUA::get_u8(*curStream, &curPos);

                v11 = 0;
                x_off = 0;

                line_width -= (x_out - x_pos_line);
                break;

            case 12: // Set x offset
                x_off = FontUA::get_u8(*curStream, &curPos);
                break;

            case 13: // Set x width
                line_width = FontUA::get_u8(*curStream, &curPos);
                break;

            case 14: // Set y offset
                y_off = FontUA::get_u8(*curStream, &curPos);
                break;

            case 15: // Set y height
                line_height = FontUA::get_u8(*curStream, &curPos);
                break;

            case 16: // Full reset tileset
                tile = _tiles[FontUA::get_u8(*curStream, &curPos)];
                line_height = tile->h;
                y_off = 0;
                break;

            case 17:
                line_width = FontUA::get_s16(*curStream, &curPos);
                v11 = 0;
                x_off = 0;
                line_width -= (x_out - x_pos_line);
                break;

            case 18: // Add text
            {
                int block_width = FontUA::get_s16(*curStream, &curPos);
                int flag = txt_flag | FontUA::get_u16(*curStream, &curPos);
                
                int32_t sz = FontUA::get_u16(*curStream, &curPos);

                _textRecord.assign((const char *)(curStream->data()) + curPos, sz);   // (kept: no allocation per text)

                curPos += sz + 1;
                AddScreenText(_textRecord, x_out_txt, y_out_txt, block_width, tile->h, flag);
            }
            break;

            case 19: // Copy current x/y pos for text output
                x_out_txt = x_out;
                y_out_txt = y_out;
                break;

            case 20: // Add txtout flag
                txt_flag |= FontUA::get_u16(*curStream, &curPos);
                break;

            case 21: // Delete txtout flag
                txt_flag &= ~(FontUA::get_u16(*curStream, &curPos));
                break;

            case 22: // set color for font
            {
                int r = FontUA::get_u16(*curStream, &curPos);

                int g = FontUA::get_u16(*curStream, &curPos);

                int b = FontUA::get_u16(*curStream, &curPos);

                AddScreenText("", r, g, b, 0, 0x20);
            }
            break;
            }
        }
    }
}


void GFXEngine::raster_func210(const Common::FRect &arg)
{
    _clip = Common::Rect(   (arg.left + 1.0) * (_field_554 + -1.0),
                            (arg.top + 1.0) * (_field_558 + -1.0),
                            (arg.right + 1.0) * (_field_554 + -1.0),
                            (arg.bottom + 1.0) * (_field_558 + -1.0) );
    }

void GFXEngine::raster_func211(const Common::Rect &arg)
{
    VHash(&arg, sizeof(arg));
    _clip = Common::Rect(   _field_54c + arg.left,
                            _field_550 + arg.top,
                            _field_54c + arg.right,
                            _field_550 + arg.bottom );
}


void GFXEngine::BeginScene()
{
    SetRenderStates(2);
    
    SetProjectionMatrix( _frustum );
    SetModelViewMatrix( mat4x4f() );
    
    _sceneBeginned = 1;
}

// Draw transparent
void GFXEngine::EndScene()
{
    GlowPass::Apply(); // UA_GFX_GLOW: no-op at level 0
    _sceneBeginned = 0;
    _shadowWorld = false;
    _shadowFrame = false;
    
    _renderSkyBoxList.clear();
    _renderSolidList.clear();
    _renderZeroTracyList.clear();
    _renderLumaTracyList.clear();
    
    _renderNodesCache.Rewind();
}

size_t GFXEngine::raster_func217(SDL_Color color)
{
    VHash(&color, sizeof(color));
    //if ( !ColorCmp(color, Color(255, 255, 255, 255) ) )
    _field_4 = color;

    return 0;
}

// UI graphics: k x copy of an 8-bit region mask (index compare only, no palette needed).
// Classical EPX scalers (Scale2x, Scale3x; 4 = Scale2x twice) instead of nearest, so the
// region cut follows diagonals instead of 1998-pixel stairs. Exact: every output index is
// one of its source neighbours, so no region id is ever invented.
static std::vector<uint8_t> uiEpx2(const std::vector<uint8_t> &s, int w, int h)
{
    std::vector<uint8_t> d((size_t)w * h * 4);
    auto at = [&](int x, int y) { x = std::max(0, std::min(w - 1, x)); y = std::max(0, std::min(h - 1, y)); return s[(size_t)y * w + x]; };
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
        {
            uint8_t E = at(x, y), B = at(x, y - 1), D = at(x - 1, y), F = at(x + 1, y), H = at(x, y + 1);
            uint8_t *o0 = &d[(size_t)(y * 2) * w * 2 + x * 2], *o1 = o0 + (size_t)w * 2;
            if ( B != H && D != F )
            {
                o0[0] = D == B ? D : E; o0[1] = B == F ? F : E;
                o1[0] = D == H ? D : E; o1[1] = H == F ? F : E;
            }
            else
                o0[0] = o0[1] = o1[0] = o1[1] = E;
        }
    return d;
}

static std::vector<uint8_t> uiEpx3(const std::vector<uint8_t> &s, int w, int h)
{
    std::vector<uint8_t> d((size_t)w * h * 9);
    auto at = [&](int x, int y) { x = std::max(0, std::min(w - 1, x)); y = std::max(0, std::min(h - 1, y)); return s[(size_t)y * w + x]; };
    const size_t W3 = (size_t)w * 3;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
        {
            uint8_t A = at(x - 1, y - 1), B = at(x, y - 1), C = at(x + 1, y - 1);
            uint8_t D = at(x - 1, y),     E = at(x, y),     F = at(x + 1, y);
            uint8_t G = at(x - 1, y + 1), H = at(x, y + 1), I = at(x + 1, y + 1);
            uint8_t o[9];
            std::fill(o, o + 9, E);
            if ( B != H && D != F )
            {
                o[0] = D == B ? D : E;
                o[1] = (D == B && E != C) || (B == F && E != A) ? B : E;
                o[2] = B == F ? F : E;
                o[3] = (D == B && E != G) || (D == H && E != A) ? D : E;
                o[5] = (B == F && E != I) || (H == F && E != C) ? F : E;
                o[6] = D == H ? D : E;
                o[7] = (D == H && E != I) || (H == F && E != G) ? H : E;
                o[8] = H == F ? F : E;
            }
            for (int j = 0; j < 3; j++)
                for (int i = 0; i < 3; i++)
                    d[(size_t)(y * 3 + j) * W3 + x * 3 + i] = o[j * 3 + i];
        }
    return d;
}

static SDL_Surface *uiMaskFor(ResBitmap *bm, int k)
{
    if ( !bm || !bm->swTex || bm->swTex->format->BitsPerPixel != 8 )
        return NULL;
    if ( bm->uiMaskK && bm->uiMaskScale == k )
        return bm->uiMaskK;
    SDL_Surface *m = bm->swTex;
    SDL_Surface *o = SDL_CreateRGBSurfaceWithFormat(0, m->w * k, m->h * k, 8, SDL_PIXELFORMAT_INDEX8);
    if ( !o )
        return NULL;
    SDL_LockSurface(m); SDL_LockSurface(o);
    std::vector<uint8_t> src((size_t)m->w * m->h);
    for (int y = 0; y < m->h; y++)
        memcpy(&src[(size_t)y * m->w], (const uint8_t *)m->pixels + y * m->pitch, m->w);
    std::vector<uint8_t> up;
    if ( k == 2 )
        up = uiEpx2(src, m->w, m->h);
    else if ( k == 3 )
        up = uiEpx3(src, m->w, m->h);
    else if ( k == 4 )
        up = uiEpx2(uiEpx2(src, m->w, m->h), m->w * 2, m->h * 2);
    for (int y = 0; y < o->h; y++)
    {
        uint8_t *d = (uint8_t *)o->pixels + y * o->pitch;
        if ( !up.empty() )
            memcpy(d, &up[(size_t)y * o->w], o->w);
        else
        {
            const uint8_t *s = (const uint8_t *)m->pixels + (y / k) * m->pitch;
            for (int x = 0; x < o->w; x++)
                d[x] = s[x / k];
        }
    }
    SDL_UnlockSurface(o); SDL_UnlockSurface(m);
    if ( bm->uiMaskK )
        SDL_FreeSurface(bm->uiMaskK);
    bm->uiMaskK = o;
    bm->uiMaskScale = k;
    return o;
}

void GFXEngine::raster_func218(rstr_218_arg *arg)
{
    Common::Rect sRect( (arg->rect1.left + 1.0) * (arg->bitm_intern->width / 2),
                        (arg->rect1.top + 1.0) * (arg->bitm_intern->height / 2),
                        (arg->rect1.right + 1.0) * (arg->bitm_intern->width / 2),
                        (arg->rect1.bottom + 1.0) * (arg->bitm_intern->height / 2) );

    Common::Rect dRect( (arg->rect2.left + 1.0) * _field_554,
                        (arg->rect2.top + 1.0) * _field_558,
                        (arg->rect2.right + 1.0) * _field_554,
                        (arg->rect2.bottom + 1.0) * _field_558 );

    const int n = UiScale();

    // BlitScaleMasked is a 16.16 nearest scaler, so the destination may grow on
    // its own; the mask is indexed from the source, which stays 1x.
    {
        Common::Rect m(dRect.left * n, dRect.top * n, dRect.right * n, dRect.bottom * n);
        if ( m.IsEmpty() || !m.IsValid() )
            MarkScreen(0, 0, ScreenSurface->w, ScreenSurface->h);   // BlitScaleMasked then fills the whole dst
        else
            MarkScreen(m.left, m.top, m.Width(), m.Height());
    }
    // UI >= 2: the region picture's twin (campaign map rollover/finished/enabled), cut by a k x mask.
    if ( n > 1 )
    {
        int k = 0;
        SDL_Surface *hi = uiArtFor(arg->bitm_intern, Screen(), &k, n);
        SDL_Surface *mk = ( hi && k > 1 ) ? uiMaskFor(arg->bitm_intern2, k) : NULL;
        if ( mk )
        {
            BlitScaleMasked(hi, Common::Rect(sRect.left * k, sRect.top * k, sRect.right * k, sRect.bottom * k),
                            mk, arg->flg, Screen(),
                            Common::Rect(dRect.left * n, dRect.top * n, dRect.right * n, dRect.bottom * n));
            return;
        }
    }
    BlitScaleMasked(arg->bitm_intern->swTex, sRect, arg->bitm_intern2->swTex, arg->flg, Screen(),
                    Common::Rect(dRect.left * n, dRect.top * n, dRect.right * n, dRect.bottom * n));
}

void GFXEngine::raster_func221(const Common::Rect &arg)
{
    _inverseClip.left = _field_54c + arg.left;
    _inverseClip.top = _field_550 + arg.top;
    _inverseClip.right = _field_54c + arg.right;
    _inverseClip.bottom = _field_550 + arg.bottom;
}

void GFXEngine::BeginFrame()
{
    // perf (VR only): the last scan (UploadScreenSurfaceDirty) recorded which
    // 64-byte blocks of each row held non-zero pixels; everything else is already
    // 0, so only those blocks are cleared, split across the 2D worker threads.
    // UA_VR_2D_FULLCLEAR=1 restores the full clear for A/B.
    static int fullClear = -1;
    if (fullClear < 0)
    {
        const char *v = getenv("UA_VR_2D_FULLCLEAR");
        fullClear = (v && v[0] && v[0] != '0') ? 1 : 0;
    }
    ScreenAsyncWait();
    if (_vrMode)
        _hiTextFrame++; // perf text strip cache age
    const uint64_t tClear0 = _vrMode ? SDL_GetPerformanceCounter() : 0;
    if (_vrMode && _screenNzValid && !fullClear && Screen() &&
        _screenRowMask.size() == (size_t)Screen()->h * kScreenMaskWords)
    {
        ScreenClearMasked(0, Screen()->h);
    }
    else
        ClearScreenSurface(); // = the full clear unless the UI tiled surface is on (never in VR)
    _screenNzValid = false;
    if (_vrMode)
        _statClearMs += (SDL_GetPerformanceCounter() - tClear0) * 1000.0 / SDL_GetPerformanceFrequency();

    ClearTextLayer();
    _bdSrc.BeginFrame();   // the menus' side fill: this frame's picture is noted as it is drawn
    _bdDrawn = false;      // ... and drawn once, at the frame's first 2D composition
    
    Common::Point scrSz = System::GetResolution();
    glViewport(0, 0, scrSz.x, scrSz.y);
    // Aspect Keep 4:3 / Fill: the 3D view in the same box as the 2D layer (the
    // clear below still covers the whole drawable, so the bars are black).
    bool boxed3D = false;
    int fbX = 0, fbY = 0, fbW = scrSz.x, fbH = scrSz.y;
    if ( FrameBoxed() )
    {
        FrameBox(&fbX, &fbY, &fbW, &fbH);
        boxed3D = (fbW != scrSz.x || fbH != scrSz.y);
    }
    
    bool saved = _states.Zwrite;
    
    _states.Zwrite = true;
    SetRenderStates(0);
    
    if (_colorEffects)
    {
        Glext::GLBindFramebuffer(GL_FRAMEBUFFER, DefaultFBO());
    
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    
        Glext::GLBindFramebuffer(GL_FRAMEBUFFER, _fbo);
    }

    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    
    _states.Zwrite = saved;
    SetRenderStates(0);

    if ( boxed3D ) // GL counts y from the bottom: the bottom bar's height
        glViewport(fbX, scrSz.y - fbY - fbH, fbW, fbH);
    
#ifndef UA_GLES
    if (!_vbo)
    {
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_COLOR_ARRAY);
    }
#endif
    
    _states.Prog = _stdShaderProg;
}

// ---------------------------------------------------------------------------
// The menus' side fill (src/backdrop.h). With the menu frame boxed (Aspect AUTO on a screen wider than 1.8:1,
// KEEP 4:3, FILL) the bars beside it show the screen's own background picture instead of black: the first
// full-screen picture the shell drew this frame (title, Options and its pages, Input, Save/Load, Cinema,
// Language, campaign map, briefing / debriefing). BLUR (default): the picture covers the screen, centre-
// cropped, blurred and shaded (src/backdrop.h SideFill: brightness matched to the picture's own edge columns,
// a gentle vignette towards the screen's outer edges; UA_SIDEFILL / UA_SIDEFILL_BLUR tune it); MIRROR (UA_BACKDROP=mirror): each bar shows the picture's edge
// mirrored outward, softened and darkened. Built once per picture (one small texture), then one quad (two for
// MIRROR) a frame. The bars stay inert to the mouse (winp.cpp). Never in a mission, never in VR; a screen
// with no picture keeps black; movies have their own player. UA_BACKDROP=off = black bars.
// ---------------------------------------------------------------------------
int GFXEngine::BackdropMode()
{
    static int mode = -1;
    if ( mode < 0 )
    {
        const char *v = getenv("UA_BACKDROP");
        mode = (v && !strcmp(v, "off")) ? Backdrop::MODE_OFF : ((v && !strcmp(v, "mirror")) ? Backdrop::MODE_MIRROR : Backdrop::MODE_BLUR);
    }
    return mode;
}

void GFXEngine::NoteBackdrop(ResBitmap *bm)
{
    if ( _layoutMission || _vrMode )
        return;
    _bdSrc.Note(bm, SDL_GetTicks());
}

// A picture is being freed (a briefing or debriefing ends in the middle of a frame): never read it again. The
// fill already built from it stays on screen until the hold ends, as when the picture was still loaded.
void GFXEngine::ForgetBackdrop(ResBitmap *bm)
{
    const bool built = bm && _bdKeyBm == bm;
    if ( _bdSrc.Forget(bm) )
        _bdTexOfGone = built;
    if ( built )
        _bdKeyBm = NULL;   // a new picture at the same address builds its own fill
}

void GFXEngine::DrawBackdrop()
{
#ifdef __ANDROID__
    return;   // the Quest / phone: STRETCH, no bars
#else
    if ( _layoutMission || _vrMode || AspectMode() == DisplayLayout::ASPECT_STRETCH )
        return;
    // once a frame: a frame composed twice (the briefing flushes its 2D layer before drawing its vehicle in 3D and
    // its overlay) would otherwise get the full-screen fill a second time, over the map and the vehicle
    if ( _bdDrawn )
        return;
    const int mode = BackdropMode();
    if ( mode == Backdrop::MODE_OFF )
        return;
    // a frame that kept the picture's tiles from the last one did not redraw it: the same picture for a second
    if ( !_bdSrc.Active(SDL_GetTicks()) )
        return;
    int bx, by, bw, bh;
    FrameBox(&bx, &by, &bw, &bh);
    const Common::Point scrSz = System::GetResolution();
    if ( bw <= 0 || bh <= 0 || (bx <= 0 && by <= 0 && bw >= scrSz.x && bh >= scrSz.y) )
        return;   // the box covers the screen: no bars

    ResBitmap *bm = _bdSrc.Picture();
    SDL_Surface *pic = bm ? (bm->uiArt ? bm->uiArt : bm->swTex) : NULL;
    if ( bm && !pic )
        return;
    // the picture was freed during its hold: only the fill already built from it, never the picture itself
    if ( !bm && (!_bdTex || !_bdTexOfGone || _bdKeyMode != mode || _bdKeyW != scrSz.x || _bdKeyH != scrSz.y ||
                 _bdKeyBox != bx * 65536 + bw) )
        return;
    // the look (src/backdrop.h SideFill): kSideFillVariant, or UA_SIDEFILL_VARIANT=a..d (comparison runs);
    // UA_SIDEFILL=0..100 = a fixed brightness in %, UA_SIDEFILL_BLUR=8..512 = the blur size. Read once, logged once.
    static Backdrop::SideFill look;
    static char lookName = 0;
    if ( !lookName )
    {
        const char *v = getenv("UA_SIDEFILL_VARIANT");
        lookName = (v && v[0] >= 'a' && v[0] <= 'd') ? v[0] : Backdrop::kSideFillVariant;
        look = Backdrop::Variant(lookName);
        if ( const char *b = getenv("UA_SIDEFILL") )
            look.bright = std::max(0, std::min(100, atoi(b)));
        if ( const char *b = getenv("UA_SIDEFILL_BLUR") )
            look.blurW = std::max(8, std::min(512, atoi(b)));
        printf("sidefill: variant %c, brightness %s%d %%, blur %d, gradient %d %%, vignette %d %%\n", lookName,
               look.bright > 0 ? "" : "matched to the picture's edge, ", look.bright, look.blurW, look.shadePct, look.vignette);
    }
    if ( bm && (!_bdTex || _bdKeyBm != bm || _bdKeyArt != bm->uiArt || _bdKeyMode != mode ||
                _bdKeyW != scrSz.x || _bdKeyH != scrSz.y || _bdKeyBox != bx * 65536 + bw) )
    {
        // built once per picture (and screen size): RGBA copy, box-average down, smooth, shade, one texture
        const uint64_t t0 = SDL_GetPerformanceCounter();
        SDL_Surface *rgba = SDL_ConvertSurfaceFormat(pic, SDL_PIXELFORMAT_ABGR8888, 0);
        if ( !rgba )
            return;
        int tw = 0, th = 0, bright = 0;
        std::vector<uint8_t> px;
        if ( SDL_MUSTLOCK(rgba) )
            SDL_LockSurface(rgba);
        if ( mode == Backdrop::MODE_MIRROR )
            px = Backdrop::MakeMirror((const uint8_t *)rgba->pixels, rgba->w, rgba->h, rgba->pitch, &tw, &th);
        else
            px = Backdrop::MakeSideFill((const uint8_t *)rgba->pixels, rgba->w, rgba->h, rgba->pitch, scrSz.x, scrSz.y,
                                        bx, bw, look, &tw, &th, &bright);
        if ( SDL_MUSTLOCK(rgba) )
            SDL_UnlockSurface(rgba);
        SDL_FreeSurface(rgba);
        if ( !_bdTex )
            glGenTextures(1, &_bdTex);
        glBindTexture(GL_TEXTURE_2D, _bdTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, tw, th, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        _states.Tex = 0;   // the state cache must bind again
        SetRenderStates(0);
        _bdKeyBm = bm;
        _bdKeyArt = bm->uiArt;
        _bdKeyMode = mode;
        _bdKeyW = scrSz.x;
        _bdKeyH = scrSz.y;
        _bdKeyBox = bx * 65536 + bw;
        _bdTexW = tw;
        _bdTexH = th;
        _bdPicW = pic->w;
        _bdPicH = pic->h;
        _bdTexOfGone = false;
        printf("backdrop: %s fill built from a %dx%d picture (%dx%d texture, brightness %d %%, %.1f ms)\n",
               mode == Backdrop::MODE_MIRROR ? "mirror" : "blur", pic->w, pic->h, tw, th, bright,
               (SDL_GetPerformanceCounter() - t0) * 1000.0 / SDL_GetPerformanceFrequency());
    }

    GfxStates save = _states;
    glViewport(0, 0, scrSz.x, scrSz.y);
    SetProjectionMatrix( mat4x4f() );
    SetModelViewMatrix( mat4x4f() );
    _states.DepthTest = false;
    _states.Zwrite = false;
    _states.AlphaBlend = false;
    _states.Tex = _bdTex;
    _states.TexMip = false;
    _states.TexBlend = 2;
    _states.Prog = _stdShaderProg;
    _states.AlphaTest = false;
    _states.Shaded = true;
    _states.LinearFilter = true;
    SetRenderStates(0);
    // pixel x / y -> NDC (GL y up)
    auto nx = [&](int x) { return -1.0f + 2.0f * x / scrSz.x; };
    auto ny = [&](int y) { return 1.0f - 2.0f * y / scrSz.y; };
    auto quad = [&](int x0, int y0, int x1, int y1, const Backdrop::UV &uv) {
        std::array<TVertex, 4> vtx = {
            GFX::TVertex( vec3f(nx(x0), ny(y0), 0.0), tUtV(uv.u0, uv.v0) ),
            GFX::TVertex( vec3f(nx(x0), ny(y1), 0.0), tUtV(uv.u0, uv.v1) ),
            GFX::TVertex( vec3f(nx(x1), ny(y1), 0.0), tUtV(uv.u1, uv.v1) ),
            GFX::TVertex( vec3f(nx(x1), ny(y0), 0.0), tUtV(uv.u1, uv.v0) )
        };
        DrawVtxQuad(vtx);
    };
    if ( mode == Backdrop::MODE_MIRROR )
    {
        if ( bx > 0 )
            quad(0, by, bx, by + bh, Backdrop::MirrorLeft(bx, bw));
        if ( bx + bw < scrSz.x )
            quad(bx + bw, by, scrSz.x, by + bh, Backdrop::MirrorRight(scrSz.x - bx - bw, bw));
    }
    else
        quad(0, 0, scrSz.x, scrSz.y, Backdrop::Cover(pic ? pic->w : _bdPicW, pic ? pic->h : _bdPicH, scrSz.x, scrSz.y));
    _bdDrawn = true;
    _states = save;
    SetRenderStates(0);
    if ( !_bdLogged )
    {
        _bdLogged = true;
        printf("backdrop: side fill on (box %d,%d %dx%d of %dx%d)\n", bx, by, bw, bh, scrSz.x, scrSz.y);
    }
#endif
}

// The 2D tail of EndFrame / draw2DandFlush. perf: sub-timed when VR is active
// (VR::HudT0 is 0 otherwise, so the flat build runs the same four calls untimed).
void GFXEngine::TimedEndFrame2D()
{
#ifdef UA_VR_ENABLED
    VR::TimingMark(VR::MARK_END_FRAME);
    double t = VR::HudT0();
    Gui::Root::Instance.Draw(Screen());
    VR::HudAdd(VR::HUD_GUIROOT, t);
    DrawBackdrop();   // the menus' side fill (desktop with VR off; returns at once in VR)
    t = VR::HudT0();
    DrawScreenSurface();
    VR::HudAdd(VR::HUD_SURFACE, t);
    t = VR::HudT0();
    DrawTextLayer();
    VR::HudAdd(VR::HUD_TEXT, t);
    DrawPanel();
    t = VR::HudT0();
    Gui::Root::Instance.HwCompose();
    VR::HudAdd(VR::HUD_COMPOSE, t);
#else
    // UA_2D_STATS=1 (measurements): the 2D tail's CPU time per frame, one line a second
    static int stats = -1;
    if ( stats < 0 ) { const char *v = getenv("UA_2D_STATS"); stats = (v && v[0] == '1') ? 1 : 0; }
    const bool ab = WinAbOn();
    const uint64_t t0 = stats ? SDL_GetPerformanceCounter() : 0;
    Gui::Root::Instance.Draw(Screen());
    DrawBackdrop();   // the menus' side fill behind a boxed frame (nothing in a mission or a full frame)
    const uint64_t t1 = (stats || ab) ? SDL_GetPerformanceCounter() : 0;
    DrawScreenSurface();
    const uint64_t t2 = stats ? SDL_GetPerformanceCounter() : 0;
    DrawTextLayer();
    const uint64_t t3 = (stats || ab) ? SDL_GetPerformanceCounter() : 0;
    if ( ab )
        WinAbAdd2D(t3 - t1, 1);
    DrawPanel();
    const uint64_t t4 = stats ? SDL_GetPerformanceCounter() : 0;
    Gui::Root::Instance.HwCompose();
    if ( stats )
    {
        static double sum = 0, sScr = 0, sTxt = 0, sPan = 0, last = 0;
        static int n = 0;
        const uint64_t t5 = SDL_GetPerformanceCounter();
        const double f = 1000.0 / SDL_GetPerformanceFrequency();
        sum += (t5 - t0) * f;
        sScr += (t2 - t1) * f;
        sTxt += (t3 - t2) * f;
        sPan += (t4 - t3) * f;
        n++;
        const double now = t5 * f;
        if ( now - last >= 1000.0 )
        {
            printf("2d-stats: t=%.0f tail %.3f ms/frame over %d frames (screen layer %.3f, text layer %.3f, panel %.3f)\n",
                   now, sum / n, n, sScr / n, sTxt / n, sPan / n);
            sum = sScr = sTxt = sPan = 0;
            n = 0;
            last = now;
        }
    }
#endif
}

void GFXEngine::EndFrame()
{       
#ifdef UA_TEST_HOOKS
    // test aid: UA_CLREFF_PROBE=<from>,<every> reads the colour effects' target as floats before its transform every
    // <every> frames from frame <from>: pixels with a channel above 1.0 and the largest value (render scale range
    // checks; the same frame numbers at 100 % and below). Inert unless set.
    if (_colorEffects && _fbo)
    {
        static int from = -2, every = 0, n = 0;
        if ( from == -2 )
        {
            from = -1;
            if ( const char *e = getenv("UA_CLREFF_PROBE") )
                if ( sscanf(e, "%d,%d", &from, &every) != 2 || every <= 0 )
                    from = -1;
        }
        ++n;
        if ( from >= 0 && n >= from && (n - from) % every == 0 )
        {
            const Common::Point r = System::GetResolution();
            std::vector<float> px((size_t)r.x * r.y * 4);
            Glext::GLBindFramebuffer(GL_READ_FRAMEBUFFER, _fbo);
            glReadPixels(0, 0, r.x, r.y, GL_RGBA, GL_FLOAT, px.data());
            Glext::GLBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
            Glext::GLBindFramebuffer(GL_FRAMEBUFFER, _fbo);
            size_t over = 0, overA = 0;
            float mx = 0.0f, mxA = 0.0f;
            for (size_t i = 0; i < (size_t)r.x * r.y; i++)
            {
                const float m = std::max(px[i * 4], std::max(px[i * 4 + 1], px[i * 4 + 2]));
                if ( m > 1.0f ) over++;
                if ( px[i * 4 + 3] > 1.0f ) overA++;
                mx = std::max(mx, m);
                mxA = std::max(mxA, px[i * 4 + 3]);
            }
            printf("clreff probe: frame %d %dx%d rgb>1.0 %zu px (max %.3f), alpha>1.0 %zu px (max %.3f)\n", n, r.x, r.y,
                   over, mx, overA, mxA);
        }
    }
#endif
    if (_colorEffects > 1)
    {
        Glext::GLBindFramebuffer(GL_FRAMEBUFFER, DefaultFBO());   
        DrawFBO();
    }    

    if ( _scrTiled && Gui::Root::Instance.SoftDrawsAnything() )
        MarkScreen(0, 0, ScreenSurface->w, ScreenSurface->h);   // software widgets: whole surface
    TimedEndFrame2D();
    RegionFrameEnd();     // retained region: choose the tiles BeginFrame's clear keeps
    
    if (_colorEffects == 1)
    {
        Glext::GLBindFramebuffer(GL_FRAMEBUFFER, DefaultFBO());
        DrawFBO();
    }

    MaybeSaveShot();

    {
        Perf::Scope perfSwap(Perf::SWAP);
        System::Flip();
    }
    // Desktop: fence + rotate the UBO ring once per presented frame (VR does it in VR::Present).
    // The first draw of the next frame must write its constants into the NEW segment: if the
    // states did not change, the binding would still point into the segment just fenced, and the
    // GPU could still be reading it when the CPU rewrites that segment kUboRingSegs frames later.
    if (!_vrMode)
    {
        VRFrameBoundary();
        if (_uboRingMode > 0)
            _vboStatesChanged = true;
    }

    LogFrameTime();
}

// Dev aid: UA_SHOT_EVERY=<n> dumps every n-th finished frame to
// <cwd>/shot_XXXXX.ppm. Reads back our own framebuffer only - safe on a shared
// desktop, needs no permissions, works regardless of window focus.
//
// Called from BOTH frame-completion paths. EndFrame() alone is not enough: the
// SHELL (title screen, menus, briefing - i.e. every screen made of the tile
// art) finishes its frames through draw2DandFlush() and reaches EndFrame()
// about once per session, so a shell run used to capture exactly one frame,
// taken during startup before the window had even been sized. Measured: 20 s on
// the title screen produced 1 shot at UA_SHOT_EVERY=10.
void GFXEngine::MaybeSaveShot()
{
    {   // effects stage UA_FX_STAGE_SHOT: shots named by stage time (empty unless the stage runs)
        std::string fxShot = ReforgeFx::PendingShot();
        if (!fxShot.empty())
            SaveScreenshot(fxShot);
        std::string skyShot = ReforgeSky::PendingShot(); // SKY UA_SKY_CYCLE (empty unless set)
        if (!skyShot.empty())
            SaveScreenshot(skyShot);
        std::string trShot = ReforgeTrails::PendingShot(); // gfx TRAILS UA_TRAILS_STAGE_SHOT
        if (!trShot.empty())
            SaveScreenshot(trShot);
        std::string tipShot = Newcomer::PendingShot(); // beginner tips UA_TIPS_SHOT (empty unless set)
        if (!tipShot.empty())
            SaveScreenshot(tipShot);
        std::string inShot = DevInput::PendingShot(); // UA_GAME_INPUT "shot" (empty unless set)
        if (!inShot.empty())
            SaveScreenshot(inShot);
    }

    static int shotEvery = -1;
    static uint32_t shotStart = 0; // UA_SHOT_START=<frame>: no shots before it (clip captures)
    if ( shotEvery < 0 )
    {
        const char *v = getenv("UA_SHOT_EVERY");
        shotEvery = v ? atoi(v) : 0;
        const char *s0 = getenv("UA_SHOT_START");
        shotStart = s0 ? (uint32_t)std::max(0, atoi(s0)) : 0;
    }

    if ( shotEvery <= 0 )
        return;

    static uint32_t shotFrame = 0;
    if ( shotFrame >= shotStart && (shotFrame % shotEvery) == 0 )
        SaveScreenshot( fmt::sprintf("shot_%05u", shotFrame) );
    shotFrame++;
}

void GFXEngine::SetColorEffectsPowers(const std::vector<ColorFx> &arg)
{    
    if (arg.empty())
    {
        _normClr = vec3d(1.0, 1.0, 1.0);
        _invClr = vec3d(0.0, 0.0, 0.0);
    }
    else
    {
        _normClr = vec3d(0.0, 0.0, 0.0);
        _invClr = vec3d(0.0, 0.0, 0.0);

        for (ColorFx fx : arg)
        {
            switch(fx.Id)
            {
                case 4:
                case 5:
                case 7:
                    _invClr += _clrEff.at( fx.Id ) * fx.Pwr;
                    break;
                default:
                    _normClr += _clrEff.at( fx.Id ) * fx.Pwr;
                    break;
            }
        }
    }
}

bool GFXEngine::AllocTexture(ResBitmap *bitm)
{
    if (bitm->swTex && !bitm->hwTex)
    {
        glGenTextures(1, &bitm->hwTex);

        if (!bitm->hwTex)
        {
            return false;
        }

        _states.Tex = bitm->hwTex;
        _states.TexMip = false; // params are set explicitly right below
        SetRenderStates(0);

        bool mips = _mipMaps && Glext::GLGenerateMipmap;
        bitm->hwTexMips = mips;

        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mips ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

        if (mips && _maxAniso > 1.0f)
            glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, _maxAniso);

        // hd-textures/ override replaces only the GL upload; the game keeps
        // working in original width/height (UVs are normalized).
        SDL_Surface *src = bitm->hdTex ? bitm->hdTex : bitm->swTex;
        Perf::Scope perfTex(Perf::TEX);
        bitm->hwBytes = (uint32_t)Perf::RgbaBytes(src->w, src->h, mips);
        bitm->hwHd = false;
        Perf::TexAlloc(false, bitm->hwBytes);

        if (src->format->format == _pixfmt->format)
        {
            SDL_LockSurface(src);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, src->w, src->h, 0, _glPixfmt, _glPixtype, src->pixels);
            SDL_UnlockSurface(src);
        }
        else
        {
            SDL_Surface *conv = ConvertSDLSurface(src, _pixfmt);

            SDL_LockSurface(conv);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, conv->w, conv->h, 0, _glPixfmt, _glPixtype, conv->pixels);
            SDL_UnlockSurface(conv);

            SDL_FreeSurface(conv);
        }

        if (mips)
            Glext::GLGenerateMipmap(GL_TEXTURE_2D);
    }

    return true;
}

void GFXEngine::ForgetTexture(uint32_t tex)
{
    if ( !tex )
        return;

    if ( _lastStates.Tex == tex )
    {
        glBindTexture(GL_TEXTURE_2D, 0);
        _lastStates.Tex = 0;
        _lastStates.TexMip = false;
    }

    if ( _states.Tex == tex )
    {
        _states.Tex = 0;
        _states.TexMip = false;
    }
}

void GFXEngine::ForgetBuffer(uint32_t buf)
{
    if ( !buf || !_vbo )
        return;

    if ( _lastStates.DataBuf == buf )
    {
        Glext::GLBindBuffer(GL_ARRAY_BUFFER, 0);
        _lastStates.DataBuf = 0;
    }

    if ( _lastStates.IndexBuf == buf )
    {
        Glext::GLBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        _lastStates.IndexBuf = 0;
    }

    if ( _states.DataBuf == buf )
        _states.DataBuf = 0;

    if ( _states.IndexBuf == buf )
        _states.IndexBuf = 0;
}

void GFXEngine::FreeTexture(ResBitmap *bitm)
{
    FlushFills(); // a queued fill may read this bitmap's surface
    _fillRowClass.clear(); // perf: its row classes may name this surface
    if ( bitm->hwTex )
    {
        // Level teardown frees every bitmap of the level that just ended; this
        // is the site that used to leave the cache naming a dead texture.
        ForgetTexture(bitm->hwTex);
        glDeleteTextures(1, &bitm->hwTex);
        Perf::TexAlloc(bitm->hwHd, -(int64_t)bitm->hwBytes);
    }

    bitm->hwTex = 0;
    bitm->hwTexMips = false;
    bitm->hwBytes = 0;
}

void GFXEngine::display_func271(IDVPair *stak)
{

}

void GFXEngine::win3d_func274__sub0(FSMgr::FileHandle *fil)
{
    int bf_w = 0, bf_h = 0;

    uint8_t *buf = MakeScreenCopy(&bf_w, &bf_h);

    if (buf && bf_w && bf_h)
    {
        fil->printf("P6\n#YPA screenshot\n%d %d\n255\n", bf_w, bf_h);

        int lwidth = 3 * bf_w;

        for (int j = 0; j < bf_h; j++)
        {
            uint8_t *ln = buf + lwidth * (bf_h - 1 - j);

            for (int i = 0; i < bf_w; i++)
            {
                uint8_t *px = ln + i * 3;

                uint8_t r = px[0];
                uint8_t g = px[1];
                uint8_t b = px[2];

                fil->writeU8(r);
                fil->writeU8(g);
                fil->writeU8(b);
            }
        }

        free(buf);
    }
}

void GFXEngine::SaveScreenshot(const std::string & screenName)
{
    // UA_SHOT_DIR=<disk dir>: write there instead of the (shared) game CWD.
    FSMgr::FileHandle *fil = NULL;
    const char *shotDir = getenv("UA_SHOT_DIR");
    if ( shotDir && shotDir[0] )
    {
        fil = new FSMgr::FileHandle(fmt::sprintf("%s/%s.ppm", shotDir, screenName), "wb");
        if ( !fil->OK() )
        {
            delete fil;
            fil = NULL;
        }
    }
    else
        fil = uaOpenFileAlloc(fmt::sprintf("%s.ppm", screenName), "wb");
    if ( fil )
    {
        win3d_func274__sub0(fil);
        delete fil;
    }
}


void GFXEngine::windd_func320(IDVPair *)
{
}

void GFXEngine::windd_func321(IDVPair *)
{
}





char * GFXEngine::windd_func322__sub0(const char *box_title, const char *box_ok, const char *box_cancel, const char *box_startText, uint32_t timer_time, void (*timer_func)(int, int, int), void *timer_context, int replace, int maxLen)
{
    dprintf("MAKE ME %s\n","windd_func322__sub0");
    return NULL;
}

//Show DLGBox with edit field and get entered value
void GFXEngine::windd_func322(windd_dlgBox *dlgBox)
{
    windd_func320(NULL);

    dlgBox->result = windd_func322__sub0(
                         dlgBox->title,
                         dlgBox->ok,
                         dlgBox->cancel,
                         dlgBox->startText,
                         dlgBox->time,
                         dlgBox->timer_func,
                         dlgBox->timer_context,
                         dlgBox->replace,
                         dlgBox->maxLen);

    windd_func321(NULL);
}



const std::vector<TGFXDeviceInfo>& GFXEngine::GetDevices()
{
    return _devices;
}

void GFXEngine::SetDeviceByGUID(const std::string &guid, bool writefile)
{
    std::string guidWrite = guid;
    
    bool found = false;
    for( TGFXDeviceInfo &dev: _devices )
    {
        if (dev.guid == guid)
        {
            dev.isCurrent = true;
            found = true;
        }
        else
            dev.isCurrent = false;
    }
    
    if ( !found )
    {
        for( TGFXDeviceInfo &dev: _devices )
        {
            if (dev.guid == "<primary>")
            {
                dev.isCurrent = true;
                found = true;
                guidWrite = "<primary>";
            }
        }
        
        for( TGFXDeviceInfo &dev: _devices )
        {
            if (dev.guid == "<software>")
            {
                dev.isCurrent = true;
                found = true;
                guidWrite = "<software>";
            }
        }
        
        if (!_devices.empty())
        {
            TGFXDeviceInfo &dev = _devices[0];
            found = true;
            dev.isCurrent = true;
            guidWrite = dev.guid;
        }
    }
    
    if (writefile)
    {
        if (guidWrite == "<primary>" || guidWrite == "<software>")
            out_guid_to_file("env/guid3d.def", guidWrite);
        else
            out_guid_to_file("env/guid3d.def", "<error>");
    }
}



void GFXEngine::setWDD_cursor(int mode)
{
}

void GFXEngine::setWDD_disLowRes(int arg)
{
}

void GFXEngine::setWDD_16bitTex(int arg)
{
    out_yes_no_status("env/txt16bit.def", arg);
}

void GFXEngine::setWDD_drawPrim(int arg)
{
    out_yes_no_status("env/drawprim.def", arg);
}



int GFXEngine::getWDD_16bitTex()
{
    return _txt16bit;
}

int GFXEngine::getWDD_drawPrim()
{
    return _use_simple_d3d;
}

void GFXEngine::setW3D_texFilt(int arg)
{
    _filter = arg;
}

void GFXEngine::SetPalette(UA_PALETTE &newPal)
{
    _palette = newPal;
    _uiArtGen++;   // window keys (WinSlot): nothing drawn with another palette is reused
    
    _normClr = vec3d(1.0, 1.0, 1.0);
    _invClr = vec3d(0.0, 0.0, 0.0);
}

void GFXEngine::SetPen(SDL_Color pen)
{
    _field_4 = pen;
}

UA_PALETTE *GFXEngine::GetPalette()
{
    return &_palette;
}




void GFXEngine::draw2DandFlush()
{
    if (_colorEffects)
        Glext::GLBindFramebuffer(GL_FRAMEBUFFER, DefaultFBO());
    
    if ( _scrTiled && Gui::Root::Instance.SoftDrawsAnything() )
        MarkScreen(0, 0, ScreenSurface->w, ScreenSurface->h);   // software widgets: whole surface
    TimedEndFrame2D();

    // UA_SHOT_PRESENTED=1 (test runs): shots only from the frame as presented (EndFrame), never from this intermediate
    // flush (the briefing flushes once before its 3D vehicle and its overlay are drawn)
    static const bool presentedOnly = [] { const char *v = getenv("UA_SHOT_PRESENTED"); return v && v[0] == '1'; }();
    if ( !presentedOnly )
        MaybeSaveShot();

    RegionFrameEnd();     // retained region: keep its tiles for the next frame when nothing else touched them
    {
        const uint64_t c0 = WinAbOn() ? SDL_GetPerformanceCounter() : 0;
        ClearScreenSurface();
        ClearTextLayer();
        if ( c0 )
            WinAbAdd2D(SDL_GetPerformanceCounter() - c0, 2);   // (counted with the next frame)
    }

    if (_colorEffects)
        Glext::GLBindFramebuffer(GL_FRAMEBUFFER, _fbo);

    // what is drawn after this flush (the briefing's 3D vehicle) goes into the frame's box as at BeginFrame: the 2D
    // tail (the side fill, the 2D layer) left the whole drawable as the viewport. Desktop only (VR sets its own per eye)
#ifndef __ANDROID__
    if ( !_vrMode )
    {
        int vp[4];
        FrameViewport(vp);
        glViewport(vp[0], vp[1], vp[2], vp[3]);
    }
#endif
}

void GFXEngine::matrixAspectCorrection(mat3x3 &inout, bool invert)
{
    if (invert)
    {
        inout.m00 *= _corrIW;
        inout.m01 *= _corrIW;
        inout.m02 *= _corrIW;
        inout.m10 *= _corrIH;
        inout.m11 *= _corrIH;
        inout.m12 *= _corrIH;
    }
    else
    {
        inout.m00 *= _corrW;
        inout.m01 *= _corrW;
        inout.m02 *= _corrW;
        inout.m10 *= _corrH;
        inout.m11 *= _corrH;
        inout.m12 *= _corrH;
    }
}

void GFXEngine::getAspectCorrection(float &cW, float &cH, bool invert)
{
    if (invert)
    {
        cW = _corrIW;
        cH = _corrIH;
    }
    else
    {
        cW = _corrW;
        cH = _corrH;
    }
}

void GFXEngine::setFrustumClip(float _near, float _far)
{
    if (_near != _frustumNear || _far != _frustumFar)
        _setFrustumClip(_near, _far);
}

void GFXEngine::_setFrustumClip(float _near, float _far)
{
    //-z * frustum
    _frustumNear = _near;
    _frustumFar = _far;
    
    _frustum = mat4x4f::UAFrustum(_near, _far);
}

void GFXEngine::ConvAlphaPalette(UA_PALETTE *dst, const UA_PALETTE &src, bool transp)
{
    for (uint16_t i = 0; i < dst->size(); i++)
    {
        SDL_Color &c = (*dst)[i];
        c = src[i];
        c.a = 255;

        if (c.r == 255 && c.g == 255 && c.b == 0)
        {
            c.a = 0;
            c.r = 0;
            c.g = 0;
            c.b = 0;
        }
        else
        {
            if (!can_destblend && can_srcblend && transp)
            {
                int mx = (c.r >= c.g) ? (c.r > c.b ? c.r: c.b) : (c.g > c.b ? c.g : c.b);

                if (mx <= 8)
                {
                    c.r = 0;
                    c.g = 0;
                    c.b = 0;
                    c.a = 0;
                }
                else
                {
                    float prm = mx;
                    c.r = 255.0 * (c.r / prm);
                    c.g = 255.0 * (c.g / prm);
                    c.b = 255.0 * (c.b / prm);
                    c.a = mx;
                }
            }
            else
            {
                c.a = 255;
            }
        }
    }
}

SDL_Surface *GFXEngine::CreateSurfaceScreenFormat(int width, int height)
{
#if SDL_VERSION_ATLEAST(2,0,5)
    return SDL_CreateRGBSurfaceWithFormat(0, width, height, _pixfmt->BitsPerPixel, _pixfmt->format);
#else
    return SDL_CreateRGBSurface(0, width, height, _pixfmt->BitsPerPixel, _pixfmt->Rmask, _pixfmt->Gmask, _pixfmt->Bmask, _pixfmt->Amask );
#endif
}

SDL_Surface *GFXEngine::ConvertToScreenFormat(SDL_Surface *src)
{
    return ConvertSDLSurface(src, _pixfmt);
}

SDL_Surface * GFXEngine::ConvertSDLSurface(SDL_Surface *src, const SDL_PixelFormat * fmt)
{
#if (SDL_COMPILEDVERSION == SDL_VERSIONNUM(2, 0, 12))
    /***
     * Workaround for bug with convertation of surface with palette introduced
     * in SDL2 2.0.12 and fixed soon but after release.
     ***/
    if (src->format->BytesPerPixel == 1)
    {
#if SDL_VERSION_ATLEAST(2,0,5)
        SDL_Surface *tmp = SDL_CreateRGBSurfaceWithFormat(0, src->w, src->h, fmt->BitsPerPixel, fmt->format);
#else
        SDL_Surface *tmp = SDL_CreateRGBSurface(0, src->w, src->h, fmt->BitsPerPixel, fmt->Rmask, fmt->Gmask, fmt->Bmask, fmt->Amask );
#endif
        SDL_BlendMode blend = SDL_BLENDMODE_NONE;
        SDL_GetSurfaceBlendMode(src, &blend);
        SDL_SetSurfaceBlendMode(src, SDL_BLENDMODE_NONE);
        SDL_BlitSurface(src, NULL, tmp, NULL);
        SDL_SetSurfaceBlendMode(src, blend);
        return tmp;
    }
    else
        return SDL_ConvertSurface(src, fmt, 0);
#else
    return SDL_ConvertSurface(src, fmt, 0);
#endif
}

// Graphics benchmark: run uncapped (no vsync, no fps limiter) to measure the real frame cost; off
// restores the player's pacing (ApplyFramePacing). Where the driver keeps sync on, the log says the
// measured frames are paced by the screen.
void GFXEngine::BenchUncap(bool on)
{
    if (on)
    {
        if ( SetScreenSync(ScreenSync::OFF) != ScreenSync::OFF )
            printf("gfx: benchmark: screen sync stays on (the driver refused interval 0): its frame times include the screen's pacing\n");
        fpsLimitter(0);
        return;
    }
    ApplyFramePacing();
}

// Asks for a screen-sync value (src/screen_sync.h: 0 off, 1 on, 2 adaptive with plain sync where the
// driver has none), checks every SDL result and reads back the interval really in effect. Returns the
// value in effect (ScreenSync::Resolve). An off-screen window is never composited, so a vsynced
// SDL_GL_SwapWindow waits for a vblank that never arrives and the frame loop crawls (measured: <300
// frames in 30s): hidden mode is always unsynced, and there the value asked for counts as in effect.
int GFXEngine::SetScreenSync(int value)
{
    const bool hidden = System::WindowHidden();
    const int want = hidden ? 0 : ScreenSync::Request(value);
    const int rc = SDL_GL_SetSwapInterval(want);
    if ( rc != 0 )
        printf("gfx: swap interval %d refused: %s\n", want, SDL_GetError());
    int rcFallback = 0;
    if ( !hidden && ScreenSync::NeedsFallback(value, rc) )
    {
        rcFallback = SDL_GL_SetSwapInterval(1);
        if ( rcFallback != 0 )
            printf("gfx: swap interval 1 refused: %s\n", SDL_GetError());
    }
    const int readback = SDL_GL_GetSwapInterval();
    const ScreenSync::Applied a = ScreenSync::Resolve(hidden, value, rc, rcFallback, readback);
    _syncInEffect = a.inEffect;
    printf("gfx: screen sync %s asked, %s in effect, swap interval %d%s\n", ScreenSync::Key(value), ScreenSync::Key(a.inEffect),
           readback, hidden ? " (hidden window: always unsynced)" : (a.refused ? " (refused by the driver)" : ""));
    return a.inEffect;
}

// The frame cap for the interval in effect (fpsLimitter reads it back: one above the refresh rate with
// sync, the refresh rate without), the FRAME RATE LIMIT setting (System::FrameLimitSetting: gfx.maxfps or
// the Options row's choice, src/frame_limit.h) and UA_MAXFPS.
void GFXEngine::ApplyFrameCap()
{
#if UA_FPSLIMIT_ROW
    const int limit = System::FrameLimitSetting();
    fpsLimitter(FrameLimit::Cap(limit), true);
    if ( limit != FrameLimit::SCREEN )
    {
        // the screen's own rate is logged by fpsLimitter; with sync on the screen still paces (never above it)
        const bool sync = !System::WindowHidden() && _syncInEffect != ScreenSync::OFF;
        if ( FpsMaxHz )
            printf("gfx: frame cap %u fps (frame rate limit %s%s)\n", FpsMaxHz, FrameLimit::Key(limit).c_str(),
                   sync ? "; screen sync on: never above the screen's rate" : "");
        else
            printf("gfx: frame cap off (frame rate limit unlimited%s)\n",
                   sync ? "; screen sync on: the screen's rate" : "; at most 1000 fps");
    }
#else
    fpsLimitter(System::IniConf::GfxMaxFps.Get<int>());   // VR builds: gfx.maxfps as it always was
#endif

    // Dev/perf aid: UA_MAXFPS=<n> overrides gfx.maxfps for this run only
    // (0 = uncapped), without touching the shared config file.
    if ( const char *mf = getenv("UA_MAXFPS") )
    {
        fpsLimitter(atoi(mf));
        printf("gfx: frame cap %u fps (UA_MAXFPS = %s, over the setting)\n", FpsMaxHz, mf);
    }
}

// The screen-sync setting in force (System::VsyncSetting: gfx.vsync or the Options SCREEN SYNC row's
// choice, checked against gfx.vsync each time), then the frame cap. Run when the window is set up and
// when the benchmark ends; Options OK uses the two steps itself.
void GFXEngine::ApplyFramePacing()
{
    SetScreenSync(System::VsyncSetting());
    ApplyFrameCap();
}

void GFXEngine::fpsLimitter(int value, bool exact)
{
#ifndef __ANDROID__
    // Desktop: the game speed no longer depends on the frame rate (game_clock.h), so the
    // frame cap follows the screen. gfx.maxfps = 60 (the old default, in the game package's
    // NUCLEUS.INI) or -1 = the display's refresh rate (vsync paces it); other values are kept;
    // never above GameClock::kMaxFps. UA_MAXFPS (tests) is taken as given, within that limit, and so is
    // an exact value (the FRAME RATE LIMIT row's 60 is a real 60, src/frame_limit.h).
    if ( value == 60 && !exact && !getenv("UA_MAXFPS") )
        value = -1;
    FpsCapFollowsDisplay = value < 0;
    {
        SDL_DisplayMode dm;
        int disp = 0;
        if ( SDL_Window *w = SDL_GL_GetCurrentWindow() )
            disp = std::max(0, SDL_GetWindowDisplayIndex(w));
        FpsScreenHz = (SDL_GetCurrentDisplayMode(disp, &dm) == 0 && dm.refresh_rate > 0) ? dm.refresh_rate : 0;
    }
    if ( value < 0 )
    {
        const int refresh = FpsScreenHz ? (int)FpsScreenHz : 60;
        // With vsync the swap paces the frames; the cap sits one above the refresh rate as a
        // backstop. Displays report whole Hz (Windows says 59 for 59.94 Hz, 143 for 143.98):
        // a cap exactly at that number would fall just below the real refresh and drop a
        // frame about once a second.
        const bool vsync = SDL_GL_GetSwapInterval() != 0;
        value = vsync ? refresh + 1 : refresh;
        fmt::printf("gfx: frame cap %d fps (display refresh %d Hz%s)\n", value, refresh, vsync ? ", vsync paces" : "");
    }
    if ( value > (int)GameClock::kMaxFps )
        value = GameClock::kMaxFps;
#endif
    if (value > 1000)
        FpsMaxTicks = 0;
    else if (value <= 0)
        FpsMaxTicks = 0;
    else
        FpsMaxTicks = 1000/value;
    // The desktop main loop paces frames on the performance counter at exactly this rate
    // (FpsMaxTicks, whole ms, made 144 Hz 166 fps and 120 Hz 125 fps).
    FpsMaxHz = FpsMaxTicks ? (uint32_t)value : 0;
}

// The resolution list for the display the window is on, at its current pixel scale. Built
// at start-up and again whenever Options or its dropdown opens (UserData::SyncModeList);
// a display or scale change only marks it stale (ModeListStale), so it is never replaced
// under an open dropdown.
void GFXEngine::RebuildModeList()
{
    System::RefreshWindowSize();
    const int disp = System::WindowDisplay();
    graphicsModes.clear();
    _modeListDisplay = disp;
    _modeListRatio = System::PixelRatio();
    _modeListStale = false;
    // The mode list defines the LOGICAL 2D/game resolutions. Rendering uses
    // borderless fullscreen (SDL_WINDOW_FULLSCREEN_DESKTOP) or a window, and
    // the 2D surface is scaled to the drawable, so a mode does not need a
    // matching physical display mode. Snapping requests through
    // SDL_GetClosestDisplayMode() collapsed the whole list into one or two
    // huge modes on macOS (640x480 -> 3456x2234), which left the shell UI
    // microscopic and made the resolution setting appear to do nothing.
    // Keep the REQUESTED size as the mode identity; store the closest real
    // display mode only as metadata for exclusive-fullscreen platforms.
    // Which sizes, and which one is native: display_modes.h.
    SDL_DisplayMode desktop;
    bool hasDesktop = (SDL_GetDesktopDisplayMode(disp, &desktop) == 0);
    {
        // the same size the start-up resolution choice uses (UA_DESKTOP_SIZE in tests)
        Common::Point d;
        if ( System::DesktopSize(&d) )
        {
            if ( !hasDesktop )
            {
                SDL_zero(desktop);
                desktop.format = _pixfmt->format;
            }
            desktop.w = d.x;
            desktop.h = d.y;
            hasDesktop = true;
        }
    }

    DisplayModes::Input in;
    in.hasDesktop = hasDesktop;
    if ( hasDesktop )
        in.desktop = DisplayModes::Size(desktop.w, desktop.h);
    // The desktop mode is in window units; on a high-DPI drawable (Retina, a 4K panel at
    // 200 %) the real pixel size is larger, and so are the sizes worth offering.
    in.pixelRatio = System::PixelRatio();
    {
        Common::Point n;
        if ( System::NativeSize(disp, &n) )
            in.native = DisplayModes::Size(n.x, n.y);
    }
    // The display's own modes (ultrawide and 4K panels report theirs here).
    std::vector<SDL_DisplayMode> displayModes;
    {
        const int n = SDL_GetNumDisplayModes(disp);
        for (int i = 0; i < n; i++)
        {
            SDL_DisplayMode dm;
            if ( SDL_GetDisplayMode(disp, i, &dm) != 0 )
                continue;
            displayModes.push_back(dm);
            in.displayModes.push_back(DisplayModes::Size(dm.w, dm.h));
        }
    }
    // Additional sizes from the settings (gfx.additional_modes), never limited
    for (const std::string &mod : Stok::Split(System::IniConf::GfxAdditionalModes.Get<std::string>(), ","))
    {
        std::vector<std::string> vals = Stok::Split(mod, ":-x \t");
        if (vals.size() >= 2)
            in.extra.push_back(DisplayModes::Size(std::stoi(vals[0]), std::stoi(vals[1])));
    }

    for (const Common::Point &k : _keptModes)
        in.extra.push_back(DisplayModes::Size(k.x, k.y));
    _modeListNativeNeedsPixels = DisplayModes::NativeNeedsPixels(in);
    for (const DisplayModes::Entry &e : DisplayModes::Build(in))
    {
        GfxMode mode;
        mode.w = e.size.w;
        mode.h = e.size.h;
        mode.bpp = _pixfmt->BytesPerPixel;
        mode.native = e.native;
        mode.name = GfxMode::GenName(mode.w, mode.h);
        mode.mode.w = mode.w;
        mode.mode.h = mode.h;
        mode.mode.format = _pixfmt->format;
        if ( e.source == DisplayModes::SRC_DESKTOP || e.source == DisplayModes::SRC_DESKTOP_PX ||
             e.source == DisplayModes::SRC_NATIVE )
            mode.mode = desktop;
        else if ( e.source == DisplayModes::SRC_DISPLAY )
        {
            for (const SDL_DisplayMode &dm : displayModes)
                if ( dm.w == mode.w && dm.h == mode.h )
                {
                    mode.mode = dm;
                    break;
                }
        }
        else
        {
            SDL_DisplayMode target, closest;
            target.w = mode.w;
            target.h = mode.h;
            target.format = _pixfmt->format;
            target.refresh_rate = 0;
            target.driverdata   = 0;
            if ( SDL_GetClosestDisplayMode(disp, &target, &closest) )
            {
                mode.mode = closest;
                if ( e.source == DisplayModes::SRC_EXTRA )
                    mode.bpp = SDL_BYTESPERPIXEL(closest.format) * 8;
            }
        }
        AddGfxMode(mode);
        if ( e.native )
            fmt::printf("gfx: native resolution %dx%d (%s; desktop %dx%d, pixel ratio %.2f)\n", mode.w, mode.h,
                        in.native.Valid() ? "the screen's own size" : "the desktop's pixel size",
                        in.desktop.w, in.desktop.h, in.pixelRatio);
    }

    std::sort(graphicsModes.begin(), graphicsModes.end(), GfxMode::SortCompare);
    _modeListGen++;
    printf("gfx: %d resolutions for display %d\n", (int)graphicsModes.size(), disp);
    {
        // the rows as the list shows them (bug reports, tests)
        std::string rows;
        for (const GfxMode &m : graphicsModes)
            rows += (rows.empty() ? "" : ", ") + fmt::sprintf("%dx%d%s", m.w, m.h, m.native ? " native" : "");
        printf("gfx: resolution list: %s\n", rows.c_str());
    }
}

// Shell or mission: set on every transition, whether or not the resolution changes (a
// mission can start at the shell's own logical size). Fill is the whole drawable in a
// mission and a centred 4:3 box in the menus, so the box, the 3D aspect correction and
// the text layer follow the phase; a window resize recomputes the box live (FrameBox
// reads the drawable each frame, the resize event refreshes the aspect correction).
void GFXEngine::SetLayoutPhase(bool mission)
{
    if ( _layoutMission == mission )
        return;
    _layoutMission = mission;
    UpdateAspectCorrection();
    _textForDrawable = Common::Point(0, 0);   // the text layer re-fits to the new box
}

bool GFXEngine::ModeListStale()
{
    if ( !_modeListStale && !_vrMode )
    {
        const float r = System::PixelRatio();
        if ( System::WindowDisplay() != _modeListDisplay || std::fabs(r - _modeListRatio) > 0.01f )
            _modeListStale = true;
    }
    return _modeListStale;
}

void GFXEngine::DisplayChanged()
{
#ifndef __ANDROID__
    // The window moved to another display: its resolution list is rebuilt when Options or
    // its dropdown next opens (an open dropdown is closed, see UserData).
    if ( !_vrMode && System::WindowDisplay() != _modeListDisplay )
        _modeListStale = true;
    // The window moved to another display: a cap that follows the refresh rate follows it there.
    if ( FpsCapFollowsDisplay && !_vrMode && !GfxSettings::BenchRunning() )
        fpsLimitter(-1);
    else
    {
        SDL_DisplayMode dm;
        FpsScreenHz = (SDL_GetCurrentDisplayMode(std::max(0, System::WindowDisplay()), &dm) == 0 && dm.refresh_rate > 0) ? dm.refresh_rate : 0;
    }
#endif
}

// The rate the frames are held to: the frame cap, or with screen sync in effect (a visible window) the screen's
// refresh rate (+1, as the cap that follows it), whichever is lower; 0 = nothing holds them (frame_rate.h RateMode).
uint32_t GFXEngine::PacedHz() const
{
    uint32_t hz = FpsMaxHz;
#ifndef __ANDROID__
    if ( _syncInEffect != ScreenSync::OFF && !System::WindowHidden() && FpsScreenHz && (!hz || FpsScreenHz + 1 < hz) )
        hz = FpsScreenHz + 1;
#endif
    return hz;
}


}


TileMap::TileMap()
{
    img = NULL;
    h = 0;
}
    
TileMap::~TileMap()
{
    if (img)
        img->Delete();

    if (hiTex)
        SDL_FreeSurface(hiTex);
}

void TileMap::Draw(SDL_Surface *surface, const Common::Point &pos, uint8_t c)
{
    SDL_Rect src = map[c];
    SDL_Rect dst = pos;
    SDL_BlitSurface(img->GetSwTex(), &src, surface, &dst);
}

void TileMap::Draw(SDL_Surface *surface, const Common::PointRect &pos, uint8_t c)
{
    SDL_Rect src = map[c];
    if (src.w > pos.w)
        src.w = pos.w;
    if (src.h > pos.h)
        src.h = pos.h;    
    SDL_Rect dst = pos;
    SDL_BlitSurface(img->GetSwTex(), &src, surface, &dst);
}

void TileMap::Draw(SDL_Surface *surface, const Common::Rect &pos, uint8_t c)
{
    SDL_Rect src = map[c];
    if (src.w > pos.Width())
        src.w = pos.Width();
    if (src.h > pos.Height())
        src.h = pos.Height();    
    SDL_Rect dst = pos;
    SDL_BlitSurface(img->GetSwTex(), &src, surface, &dst);
}

void TileMap::Fill(SDL_Surface *surface, const Common::Rect &rect, uint8_t c)
{
    GFX::Engine.DrawFill(img->GetSwTex(), map[c], surface, rect);
}

void TileMap::Fill(SDL_Surface *surface, const Common::PointRect &rect, uint8_t c)
{
    GFX::Engine.DrawFill(img->GetSwTex(), map[c], surface, rect);
}

void TileMap::FillColumn(SDL_Surface *surface, const Common::Rect &rect, uint8_t c)
{
    Common::PointRect sPRect = map[c];
    sPRect.w = 1;
    GFX::Engine.DrawFill(img->GetSwTex(), sPRect, surface, rect);
}

void TileMap::FillColumn(SDL_Surface *surface, const Common::PointRect &rect, uint8_t c)
{
    Common::PointRect sPRect = map[c];
    sPRect.w = 1;
    GFX::Engine.DrawFill(img->GetSwTex(), sPRect, surface, rect);
}

int TileMap::GetWidth(uint8_t c) const
{
    return map[c].w;
}

int TileMap::GetWidth(const std::string &str) const
{
    int wdth = 0;
    for (uint8_t c : str)
        wdth += map[c].w;
    return wdth;
}

Common::Point TileMap::GetSize(uint8_t c) const
{
    return Common::Point(map[c].w, h);
}












namespace GFX
{

GfxMode::GfxMode(GfxMode &&g)
{
    w = std::move(g.w);
    h = std::move(g.h);
    bpp = std::move(g.bpp);
    mode = std::move(g.mode);
    name = std::move(g.name);
    windowed = std::move(g.windowed);
    native = g.native;
}

GfxMode::GfxMode(const GfxMode &g)
{
    w = g.w;
    h = g.h;
    bpp = g.bpp;
    mode = g.mode;
    name = g.name;
    windowed = g.windowed;
    native = g.native;
}

GfxMode::GfxMode(const Common::Point &sz)
: w(sz.x), h(sz.y)
{
    name = GenName(w, h);
}

GfxMode& GfxMode::operator=(const GfxMode &g)
{
    w = g.w;
    h = g.h;
    bpp = g.bpp;
    mode = g.mode;
    name = g.name;
    windowed = g.windowed;
    native = g.native;
    return *this;
}

GfxMode::operator bool() const
{
    if (w == 0 || h == 0)
        return false;
    return true;
}

bool GfxMode::operator==(const GfxMode &g) const
{
    return (w == g.w && h == g.h);
}

bool GfxMode::operator==(const Common::Point &g) const
{
    return (w == g.x && h == g.y);
}

bool GfxMode::operator!=(const GfxMode &g) const
{
    return w != g.w || h != g.h;
}

bool GfxMode::operator!=(const Common::Point &g) const
{
    return w != g.x || h != g.y;
}

bool GfxMode::SortCompare(const GfxMode &a, const GfxMode &b)
{
    if (a.w > b.w)
        return true;
    else if (a.w == b.w && a.h > b.h)
        return true;
    return false;
}

std::string GfxMode::GenName(int w, int h)
{
    return fmt::sprintf("%d x %d", w, h);
}




void GFXEngine::KeepMode(int w, int h)
{
    if ( w < 320 || h < 200 || w > 16384 || h > 16384 )
        return;
    bool known = false;
    for (const Common::Point &k : _keptModes)
        known = known || k == Common::Point(w, h);
    if ( !known )
        _keptModes.push_back(Common::Point(w, h));
    if ( GetGfxModeIndex(Common::Point(w, h)) >= 0 )
        return;   // listed here: remembered for the next rebuild only
    GfxMode mode;
    mode.w = w;
    mode.h = h;
    mode.bpp = _pixfmt ? _pixfmt->BytesPerPixel : 4;
    mode.name = GfxMode::GenName(w, h);
    mode.mode.w = w;
    mode.mode.h = h;
    AddGfxMode(mode);
    std::sort(graphicsModes.begin(), graphicsModes.end(), GfxMode::SortCompare);
    _modeListGen++;
    printf("display: the profile's %dx%d is not listed for this display: kept in the list as saved\n", w, h);
}

void GFXEngine::AddGfxMode(const GfxMode &md)
{
    for (const GfxMode &m : graphicsModes)
    {
        if ( m.w == md.w && m.h == md.h )
            return;
    }

    graphicsModes.push_back(md);
}


uint32_t GFXEngine::CursPix(uint8_t *data, int ofs, int bpp)
{
    switch (bpp)
    {
    case 1:
        return (data[ofs / 8] >> (7 - ofs % 8)) & 1;
    case 2:
        return (data[ofs / 4] >> ((3 - ofs % 4) << 1)) & 3;
    case 4:
        return (data[ofs / 2] >> ((1 - ofs % 2) << 2)) & 15;
    case 8:
        return data[ofs];
    case 16:
        return data[2 * ofs] | data[2 * ofs + 1] << 8;
    case 24:
        return data[3 * ofs] | data[3 * ofs + 1] << 8 | data[ 3 * ofs + 2] << 16;
    case 32:
        return data[4 * ofs] | data[4 * ofs + 1] << 8 | data[4 * ofs + 2] << 16 | data[4 * ofs + 3] << 24;
    }

    return 0;
}

SDL_Cursor *GFXEngine::LoadCursor(const std::string &name)
{
    FSMgr::FileHandle *fil = uaOpenFileAlloc( fmt::sprintf("res/%s.cur", name) , "rb");

    UA_PALETTE pal;

    if (!fil)
        return NULL;

    fil->readU16L();
    if (fil->readU16L() != 2)
    {
        delete fil;
        return NULL;
    }

    fil->readU16L(); //count

    //Only first entry
    fil->readU8(); //w
    fil->readU8(); //h
    fil->readU8(); //color count
    fil->readU8(); //reserved
    int hotX = fil->readU16L();
    int hotY = fil->readU16L();
    fil->readU32L(); //size
    int off = fil->readU32L();

    //seek to cursor
    fil->seek(off, SEEK_SET);

    //read InfoHeader
    fil->readU32L(); //header size
    int bmpw = fil->readS32L();
    int bmph = fil->readS32L();
    fil->readU16L(); //planes
    int bitcount = fil->readU16L();
    fil->readU32L(); //compression
    fil->readU32L(); //imagesize
    fil->readU32L(); //XpixelsPerM
    fil->readU32L(); //YpixelsPerM
    int clrused = fil->readU32L(); //ColorsUsed
    fil->readU32L(); //ColorsImportant

    // read pallete
    int palcnt = 0;
    if (clrused == 0 || bitcount < 16)
    {
        palcnt = clrused != 0 ? clrused : 1 << bitcount;

        for (int i = 0; i < palcnt; i++)
        {
            pal[i].r = fil->readU8();
            pal[i].g = fil->readU8();
            pal[i].b = fil->readU8();
            fil->readU8(); //reserved
        }
    }

    int width = bmpw;
    int height = abs(bmph)/2;

    int imgsz = height * width * bitcount / 8;
    int mask_size = height * width / 8;

    uint8_t *data = (uint8_t *)malloc(imgsz);
    uint8_t *mask = (uint8_t *)malloc(mask_size);

    fil->read(data, imgsz);
    fil->read(mask, mask_size);

    delete fil;


    SDL_Surface *cursr = SDL_CreateRGBSurface(0, width, height, 32, 0xFF, 0xFF00, 0xFF0000, 0xFF000000);

    for (int y = 0; y < height; y++)
    {
        int invY = height - 1 - y;
        uint8_t *row = (uint8_t *)cursr->pixels + y * cursr->pitch;

        for (int x = 0; x < width; x++)
        {
            if (palcnt > 0)
            {
                int idx = CursPix(data, invY * width + x, bitcount);
                int alph = CursPix(mask, invY * width + x, 1);
                row[x * 4 + 0] = pal[ idx ].r;
                row[x * 4 + 1] = pal[ idx ].g;
                row[x * 4 + 2] = pal[ idx ].b;
                row[x * 4 + 3] = (1 - alph) * 255;
            }
            else
            {
                uint32_t clr = CursPix(data, invY * width + x, bitcount);
                int alph = CursPix(mask, invY * width + x, 1);
                row[x * 4 + 0] = clr & 0xFF;
                row[x * 4 + 1] = (clr >> 8) & 0xFF;
                row[x * 4 + 2] = (clr >> 16) & 0xFF;
                row[x * 4 + 3] = (1 - alph) * 255;
            }
        }
    }

    free(data);
    free(mask);

    SDL_Cursor* cursor = SDL_CreateColorCursor(cursr, hotX, hotY);

    // Keep the image for the VR pointer (CurrentCursorImage), by load order slot.
    static const char *kNames[11] = {"Pointer", "Cancel", "Select", "Attack", "Goto", "Disk", "New", "Add", "Control", "Beam", "Build"};
    bool kept = false;
    for (int i = 0; i < 11; i++)
        if (name == kNames[i])
        {
            if (cursorImages[i].surf)
                SDL_FreeSurface(cursorImages[i].surf);
            cursorImages[i].surf = cursr;
            cursorImages[i].hotX = hotX;
            cursorImages[i].hotY = hotY;
            kept = true;
        }
    if (!kept)
        SDL_FreeSurface(cursr);

    return cursor;
}

void GFXEngine::Init()
{
    StaticInit();
    
    _glext = Glext::init();
    
    SetDeviceByGUID( read_guid("env/guid3d.def") );
    
    System::EventsAddHandler(EventsWatcher);
    
    System::IniConf::ReadFromNucleusIni();
    
    _vbo = System::IniConf::GfxVBO.Get<bool>();
    _colorEffects = System::IniConf::GfxColorEffects.Get<int32_t>();

    if (!_glext)
    {
        _colorEffects = 0;
        _vbo = false;
    }

#ifdef UA_GLES
    // GLES has only the shader path. Colour effects need an RGBA32F FBO
    // (EXT_color_buffer_float) and are off in VR anyway.
    if (!_glext)
        printf("gfx: GLES entry points missing - nothing will render\n");
    _vbo = true;
    _colorEffects = 0;
#endif

    _mipMaps = System::IniConf::GfxMipmaps.Get<bool>();

    _maxAniso = 0.0f;
    int wantAniso = System::IniConf::GfxAnisotropy.Get<int32_t>();
    if (wantAniso > 1)
    {
        float hwMax = 0.0f;
        glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &hwMax);
        glGetError(); // extension may be absent; ignore

        _maxAniso = (hwMax > 0.0f) ? std::min<float>(wantAniso, hwMax) : 0.0f;
    }

#ifndef UA_GLES
    // The texture environment exists only on a compatibility or legacy context. A core profile (the shader
    // renderer's 4.1 request) or a forward-compatible one refuses it; the engine's legacy draw branch can still run
    // on such a context when the entry points could not be loaded, so the context itself is asked, once.
    {
#ifndef GL_CONTEXT_PROFILE_MASK
#define GL_CONTEXT_PROFILE_MASK 0x9126
#endif
#ifndef GL_CONTEXT_CORE_PROFILE_BIT
#define GL_CONTEXT_CORE_PROFILE_BIT 0x00000001
#endif
#ifndef GL_CONTEXT_FLAGS
#define GL_CONTEXT_FLAGS 0x821E
#endif
#ifndef GL_CONTEXT_FLAG_FORWARD_COMPATIBLE_BIT
#define GL_CONTEXT_FLAG_FORWARD_COMPATIBLE_BIT 0x00000001
#endif
        while ( glGetError() != GL_NO_ERROR ) {}
        const char *ver = (const char *)glGetString(GL_VERSION);
        int major = 0, minor = 0;
        if ( ver )
            sscanf(ver, "%d.%d", &major, &minor);
        GLint mask = 0, flags = 0;
        if ( major > 3 || (major == 3 && minor >= 2) )
            glGetIntegerv(GL_CONTEXT_PROFILE_MASK, &mask);
        if ( major >= 3 )
            glGetIntegerv(GL_CONTEXT_FLAGS, &flags);
        while ( glGetError() != GL_NO_ERROR ) {}
        _texEnv = !(mask & GL_CONTEXT_CORE_PROFILE_BIT) && !(flags & GL_CONTEXT_FLAG_FORWARD_COMPATIBLE_BIT);
        // OpenGL 3.1 removed the fixed-function state; only GL_ARB_compatibility brings it back
        if ( major == 3 && minor == 1 && !SDL_GL_ExtensionSupported("GL_ARB_compatibility") )
            _texEnv = false;
        printf("gfx: context %d.%d%s; texture environment %s\n", major, minor,
               (mask & GL_CONTEXT_CORE_PROFILE_BIT) ? " core" : "", _texEnv ? "available" : "not available");
    }
#endif

    printf("gfx: mipmaps=%d anisotropy=%.0f msaa=%d\n",
           (int)_mipMaps, _maxAniso, System::IniConf::GfxMSAA.Get<int32_t>());
#ifdef UA_TEST_HOOKS
    if ( getenv("UA_WIN_PROBE") )
        System::SetTestPresentProbe(&TestWindowProbeCb);
#endif
    
    if (_vbo)
    {
        Glext::GLGenVertexArrays(1, &_globalVao);
        Glext::GLBindVertexArray(_globalVao);
        
        Glext::GLGenBuffers(1, &_vboParams);
        Glext::GLBindBuffer(GL_UNIFORM_BUFFER, _vboParams);
        Glext::GLBufferData(GL_UNIFORM_BUFFER, _vboParamsSize, NULL, GL_STREAM_DRAW); 
        
        Glext::GLBindBufferBase(GL_UNIFORM_BUFFER, _vboParamsBlockBinding, _vboParams);
    }
    
    RebuildModeList();
    
    cursors[0] = LoadCursor("Pointer");
    cursors[1] = LoadCursor("Cancel");
    cursors[2] = LoadCursor("Select");
    cursors[3] = LoadCursor("Attack");
    cursors[4] = LoadCursor("Goto");
    cursors[5] = LoadCursor("Disk");
    cursors[6] = LoadCursor("New");
    cursors[7] = LoadCursor("Add");
    cursors[8] = LoadCursor("Control");
    cursors[9] = LoadCursor("Beam");
    cursors[10] = LoadCursor("Build");

    IDVList stak { {ATT_WIDTH,  (int32_t)640},
            {ATT_HEIGHT, (int32_t)480} };
    func0( stak );

    RecreateScreenSurface();
    Gui::Instance.SetScreenSize(GetScreenSize());
    
    LoadPalette(System::IniConf::GfxPalette.Get<std::string>());

    if (_vbo)
    {
        _stdPsShader = CompileShader(GL_FRAGMENT_SHADER, _stdPShaderText);
        _stdVsShader = CompileShader(GL_VERTEX_SHADER,   _stdVShaderText);
        uint32_t progID = Glext::GLCreateProgram();
        
        Glext::GLAttachShader(progID, _stdPsShader);
        Glext::GLAttachShader(progID, _stdVsShader);
        { Perf::Scope perfShd(Perf::SHD); Glext::GLLinkProgram(progID); }
        
        _stdShaderProg = TShaderProg( progID );
        
        BindVBOParameters(_stdShaderProg);

        // Reforge graphics settings: the V2 program is only compiled when the V2
        // level is on (gfxLevel("V2"); UA_RENDER_V2 maps onto it). Off = no
        // shader compile, the classic program only. SetRenderV2() compiles it
        // later if the player turns V2 on (applied at the next level load).
        _renderV2 = false;
        if (gfxLevel("V2", 0) > 0)
            SetRenderV2(true);

        // Reforge floor (gfxLevel("FLOOR"); UA_R2_GROUND maps onto it): needs V2.
        SetGround(gfxLevel("FLOOR", 0) > 0);

        ShadowsInit(); // reforge shadows: level 0 = returns at once
    }

    if (_colorEffects > 0)
    {
        Glext::GLGenFramebuffers(1, &_fbo);
        Glext::GLBindFramebuffer(GL_FRAMEBUFFER, _fbo);

        glGenTextures(1, &_fboTex);
        glBindTexture(GL_TEXTURE_2D, _fboTex);

        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

        TexImageNoData(FBOTEXTYPE, 640, 480, GL_RGBA, GL_UNSIGNED_BYTE);


        Glext::GLGenRenderbuffers(1, &_fbod);
        Glext::GLBindRenderbuffer(GL_RENDERBUFFER, _fbod);
        Glext::GLRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, 640, 480);

        
        Glext::GLFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, _fbod);

        Glext::GLFrameBufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, _fboTex, 0);

        Glext::GLBindRenderbuffer(GL_RENDERBUFFER, 0);
        glBindTexture(GL_TEXTURE_2D, 0);
        Glext::GLBindFramebuffer(GL_FRAMEBUFFER, DefaultFBO());

        if (_vbo)
        {
            _psShader = LoadShader(GL_FRAGMENT_SHADER, "res/clreff_vbo.ps");
            _vsShader = LoadShader(GL_VERTEX_SHADER, "res/clreff_vbo.vs");
        }
        else
        {
            _psShader = LoadShader(GL_FRAGMENT_SHADER, "res/clreff.ps");
            _vsShader = LoadShader(GL_VERTEX_SHADER, "res/clreff.vs");
        }

        uint32_t progID = Glext::GLCreateProgram();
        
        Glext::GLAttachShader(progID, _psShader);
        Glext::GLAttachShader(progID, _vsShader);
        { Perf::Scope perfShd(Perf::SHD); Glext::GLLinkProgram(progID); }
        
        _colorEffectsShaderProg = TColorEffectsProg(progID);
        
        if (_vbo)
            BindVBOParameters(_colorEffectsShaderProg);
    }

    GlowPass::Init(_glext && _vbo && _colorEffects == 0); // UA_GFX_GLOW: env read only
}

// Reforge graphics settings: V2 on/off at level load. Compiles the V2 program
// on first use; off just stops selecting it (the program stays for a later on).
void GFXEngine::SetRenderV2(bool on)
{
    if (on && !_v2ShaderProg.ID && _vbo)
        InitV2Program();
    _renderV2 = on && _v2ShaderProg.ID;
}

void GFXEngine::InitV2Program()
{
    _renderV2 = true;
    // ATMOSPHERE: the variant texts (+ the shadow lookup at SHADOWS > 0; ShadowV2PS returns level 0 text unchanged)
    // only when the atmosphere is on for this level (_v2Atmos, AtmosRefresh)
    _v2PsShader = CompileShader(GL_FRAGMENT_SHADER, ShadowV2PS(_v2Atmos ? AtmosVariant(_v2PShaderText, 2) : _v2PShaderText));
    _v2VsShader = CompileShader(GL_VERTEX_SHADER,   _v2Atmos ? AtmosVariant(_v2VShaderText, 1) : _v2VShaderText);
    uint32_t v2ID = Glext::GLCreateProgram();

    Glext::GLAttachShader(v2ID, _v2PsShader);
    Glext::GLAttachShader(v2ID, _v2VsShader);
    { Perf::Scope perfShd(Perf::SHD); Glext::GLLinkProgram(v2ID); }

    GLint linked = 0;
    Glext::GLGetProgramiv(v2ID, GL_LINK_STATUS, &linked);
    if (!linked)
    {
        char logbuf[2048] = {0};
        Glext::GLGetProgramInfoLog(v2ID, sizeof(logbuf) - 1, NULL, logbuf);
        printf("UA_RENDER_V2: program link failed, staying legacy:\n%s\n", logbuf);
        Glext::GLDeleteProgram(v2ID);
        _renderV2 = false;
    }
    else
    {
        _v2ShaderProg = TShaderProg( v2ID );
        BindVBOParameters(_v2ShaderProg);
        ShadowProgramLinked(v2ID); // shadow sampler unit (level 0: no call)

        _v2Loc.SunDir      = Glext::GLGetUniformLocation(v2ID, "SunDir");
        _v2Loc.SunColor    = Glext::GLGetUniformLocation(v2ID, "SunColor");
        _v2Loc.Ambient     = Glext::GLGetUniformLocation(v2ID, "Ambient");
        _v2Loc.HasNormal   = Glext::GLGetUniformLocation(v2ID, "HasNormal");
        _v2Loc.HasOrm      = Glext::GLGetUniformLocation(v2ID, "HasOrm");
        _v2Loc.HasEmissive = Glext::GLGetUniformLocation(v2ID, "HasEmissive");
        _v2Loc.RoughMetal  = Glext::GLGetUniformLocation(v2ID, "RoughMetal");
        _v2Loc.Emission    = Glext::GLGetUniformLocation(v2ID, "Emission");
        _v2Loc.AlbedoTex   = Glext::GLGetUniformLocation(v2ID, "texSample");
        _v2Loc.NormalTex   = Glext::GLGetUniformLocation(v2ID, "normSample");
        _v2Loc.OrmTex      = Glext::GLGetUniformLocation(v2ID, "ormSample");
        _v2Loc.EmissiveTex = Glext::GLGetUniformLocation(v2ID, "emiSample");
        _v2Loc.Exposure    = Glext::GLGetUniformLocation(v2ID, "Exposure");
        _v2Loc.HemiUp      = Glext::GLGetUniformLocation(v2ID, "HemiUp");
        _v2Loc.HemiDelta   = Glext::GLGetUniformLocation(v2ID, "HemiDelta");
        _v2Loc.ToneMap     = Glext::GLGetUniformLocation(v2ID, "ToneMap");
        _v2Loc.UseAo       = Glext::GLGetUniformLocation(v2ID, "UseAo");
        _v2Loc.AlbedoLinear= Glext::GLGetUniformLocation(v2ID, "AlbedoLinear");
        _v2Loc.NormalScale = Glext::GLGetUniformLocation(v2ID, "NormalScale");
        _v2Loc.NormalRG = Glext::GLGetUniformLocation(v2ID, "NormalRG");
        _v2Loc.Debug       = Glext::GLGetUniformLocation(v2ID, "Debug");
        _v2Loc.Terms       = Glext::GLGetUniformLocation(v2ID, "Terms");
        _v2Loc.FarLod      = Glext::GLGetUniformLocation(v2ID, "FarLod");
        _v2Loc.NormalMip   = Glext::GLGetUniformLocation(v2ID, "NormalMip");
        _v2Loc.FarNormLod  = Glext::GLGetUniformLocation(v2ID, "FarNormLod");
        _v2Loc.FarGain     = Glext::GLGetUniformLocation(v2ID, "FarGain");

        // Sampler units are program state: set once, then hand the
        // program binding back to whatever the state cache believes.
        Glext::GLUseProgram(v2ID);
        Glext::GLUniform1i(_v2Loc.AlbedoTex, 0);
        Glext::GLUniform1i(_v2Loc.NormalTex, 1);
        Glext::GLUniform1i(_v2Loc.OrmTex, 2);
        Glext::GLUniform1i(_v2Loc.EmissiveTex, 3);
        Glext::GLUseProgram(_lastStates.Prog.ID);

        printf("UA_RENDER_V2: reforge material shader active\n");
    }
}

void GFXEngine::Deinit()
{
#if !defined(__ANDROID__) && !defined(UA_GLES)
    if ( _rtFbo )
    {
        Glext::GLBindFramebuffer(GL_FRAMEBUFFER, 0);
        FreeRenderTarget();
    }
    System::SetRenderSize(Common::Point(), NULL);   // a new context starts without the old target or presenter
#endif
    DropWorldTarget();   // render scale: released while the context is live
    GlowPass::Free();

    if ( _font.ttfFont )
    {
        TTF_CloseFont(_font.ttfFont);
        _font.ttfFont = NULL;
    }
    
    if ( _font.ttfFontHi )
    {
        TTF_CloseFont(_font.ttfFontHi);
        _font.ttfFontHi = NULL;
        ClearHiTextCache();
    }
    _font.hiHeight = 0;
    ReleaseFallbackFont();

    if (ScreenSurface)
        SDL_FreeSurface(ScreenSurface);

    ScreenSurface = NULL;

    if (TextSurface)
        SDL_FreeSurface(TextSurface);

    TextSurface = NULL;

    // the retained panel: released by main before SDL goes (PanelRelease); here only if that never ran
    if ( _panelTex[0] || _panelTex[1] || _panelVbo )
        PanelRelease();

    if (_stdQuadDataBuf)
    {
        ForgetBuffer(_stdQuadDataBuf);
        Glext::GLDeleteBuffers(1, &_stdQuadDataBuf);
    }
    
    _stdQuadDataBuf = 0;
    
    if (_stdQuadIndexBuf)
    {
        ForgetBuffer(_stdQuadIndexBuf);
        Glext::GLDeleteBuffers(1, &_stdQuadIndexBuf);
    }
    
    _stdQuadIndexBuf = 0;
    
    if (_stdShaderProg.ID)
        Glext::GLDeleteProgram(_stdShaderProg.ID);

    if (_uiDownProg.ID)
        Glext::GLDeleteProgram(_uiDownProg.ID);
    _uiDownProg = TShaderProg();
    _uiDownState = 0;
    
    if (_stdVsShader)
        Glext::GLDeleteShader(_stdVsShader);
    
    if (_stdPsShader)
        Glext::GLDeleteShader(_stdPsShader);
    
    _stdShaderProg.ID = 0;
    _stdVsShader = 0;
    _stdPsShader = 0;   

    GroundDeinit();
    ShadowsDeinit(); // reforge shadows (nothing to free at level 0)
    if (_v2ShaderProg.ID)
        Glext::GLDeleteProgram(_v2ShaderProg.ID);
    if (_v2VsShader)
        Glext::GLDeleteShader(_v2VsShader);
    if (_v2PsShader)
        Glext::GLDeleteShader(_v2PsShader);
    _v2ShaderProg = TShaderProg();
    _v2VsShader = 0;
    _v2PsShader = 0;
    for (uint32_t &t : _v2DefaultTex)
    {
        if (t)
            glDeleteTextures(1, &t);
        t = 0;
    }
    
    if (_colorEffectsShaderProg.ID)
        Glext::GLDeleteProgram(_colorEffectsShaderProg.ID); 
    
    if (_psShader)
        Glext::GLDeleteShader(_psShader);
    
    if (_vsShader)
        Glext::GLDeleteShader(_vsShader);
    
    _colorEffectsShaderProg.ID = 0;
    _vsShader = 0;
    _psShader = 0;
}

GFXEngine::~GFXEngine()
{
    Deinit();
}

int GFXEngine::EventsWatcher(void *, SDL_Event *event)
{
    switch(event->type)
    {
    case SDL_WINDOWEVENT:
    {
        switch(event->window.event)
        {
        case SDL_WINDOWEVENT_RESIZED:
        case SDL_WINDOWEVENT_SIZE_CHANGED:
            System::RefreshWindowSize();
            if ( Instance.GfxSelectedMode )
                Instance.UpdateRenderTarget(Instance.GfxSelectedMode);
            Instance.UpdateFBOSizes();
            Instance.UpdateAspectCorrection();
            break;
        default:
            break;
        }

    }
    break;
    }
    
    return 1; // This event can be passed to another event watcher
}

void GFXEngine::SetCursor(int curID, int force)
{
    int sett = 0;

    if ( force )
        sett = 1;
    else if ( curID != CurrentCursorID )
        sett = 1;

    if ( sett )
    {
        if ( curID == 0 )
            SDL_ShowCursor(SDL_DISABLE);
        else if ( curID <= 11 )
        {
            if ( cursors[curID - 1] )
                SDL_SetCursor( cursors[curID - 1] );

            if (!CurrentCursorID)
                SDL_ShowCursor(SDL_ENABLE);
        }

    }

    CurrentCursorID = curID;
}

GfxMode GFXEngine::sub_41F68C()
{
    for (const GfxMode &m : graphicsModes)
    {
        if (m.w == 640 && m.h == 480)
            return m;
    }

    return graphicsModes.front();
}


GfxMode GFXEngine::windd_func0__sub0(const std::string &file)
{
    FSMgr::FileHandle *fil = uaOpenFileAlloc(file, "r");

    if ( fil )
    {
        std::string line;
        if ( fil->ReadLine(&line) )
        {
            size_t pos = line.find_first_of("\n\r");
            
            if (pos != std::string::npos)
                line.erase(pos);
            
            bool windowed = false;
            pos = line.find("Windowed");
            
            if (pos != std::string::npos && pos >= 1)
            {
                windowed = true;
                line.erase(pos - 1);
            }           

            for (const GfxMode &m : graphicsModes)
            {
                if ( StriCmp(m.name, line) == 0 )
                {
                    GfxMode tmp = m;
                    tmp.windowed = windowed;
                    return tmp;
                }
            }
        }
        delete fil;
    }

    return sub_41F68C();
}

int GFXEngine::GetGfxModeIndex(const Common::Point &res)
{
    int i = 0;
    for (const GfxMode &m : graphicsModes)
    {
        if (m == res)
            return i;
        ++i;
    }
    return -1;
}

bool GFXEngine::SetResolution(const Common::Point &res, bool windowed, bool mission)
{
    if (GfxSelectedMode == res && GfxSelectedMode.windowed == windowed && !LayoutStale(mission))
    {
        _layoutMission = mission;
        return true;
    }
    
    UA_PALETTE *screen_palette = GetPalette();

    UA_PALETTE palette_copy;

    if ( screen_palette )
        palette_copy = *screen_palette; // Copy palette
    else
    {
        for(auto &x : palette_copy)
        {
            x.r = 0;
            x.g = 0;
            x.b = 0;
            x.a = 0;
        }
    }

    EndFrame();

    //cls3D->Delete();
    
    GfxMode picked;
    if ( res )
    {
        for (const GfxMode &m : graphicsModes)
        {
            if ( m.w == res.x && m.h == res.y )
            {
                picked = m;
                picked.windowed = windowed;
                break;
            }
        }

        if ( !picked )
            picked = sub_41F68C();
    }
    else
    {
        picked = windd_func0__sub0("env/vid.def");
    }
    
    bool videoOk = !res || (picked.w == res.x && picked.h == res.y); // a size not offered here: a fallback was picked
    if ( !videoOk )
        fmt::printf("display: %dx%d is not offered on this display\n", res.x, res.y);
    if (!picked.windowed)
        videoOk = System::SetVideoMode(Common::Point(picked.w, picked.h), SDL_WINDOW_FULLSCREEN_DESKTOP, &picked.mode) && videoOk;
    else
    {
        // The logical resolution stays picked.w/h; the OS window may be an
        // integer multiple of it (the 2D surface scales to the drawable and
        // mouse input is mapped back). Without this, small classic modes make
        // for an unusably small window on high-res displays.
        int scale = System::IniConf::GfxWindowScale.Get<int32_t>();

        if (scale < 1) // auto
        {
            scale = 1;

            SDL_DisplayMode desktop;
            if (SDL_GetDesktopDisplayMode(System::WindowDisplay(), &desktop) == 0)
            {
                while ( scale < 4 &&
                        picked.w * (scale + 1) <= desktop.w &&
                        picked.h * (scale + 1) <= desktop.h - 64 )
                    scale++;
            }
        }

        if (scale > 8)
            scale = 8;

        // A mode larger than the desktop in window units only exists on a
        // high-DPI display (the list offers its real pixel modes): size the
        // window in window units so the drawable has the mode's pixels instead
        // of opening a window several times the size of the screen.
        Common::Point win(picked.w * scale, picked.h * scale);
        SDL_DisplayMode desk;
        const float dpi = System::PixelRatio();
        if ( scale == 1 && dpi > 1.0f && SDL_GetDesktopDisplayMode(System::WindowDisplay(), &desk) == 0 &&
             (picked.w > desk.w || picked.h > desk.h) )
            win = Common::Point((int)(picked.w / dpi + 0.5f), (int)(picked.h / dpi + 0.5f));
        // The native entry in a window: it fits the display's usable area with its frame (the
        // taskbar / menu bar and the title bar stay visible), same shape. Before the restart
        // that gives it its pixels the window would otherwise be larger than the screen; with
        // them (Windows DPI aware) its client area would equal the whole monitor. Other sizes
        // (gfx.custommodes too) keep the size they ask for, as before.
        if ( picked.native && scale == 1 )
        {
            SDL_Rect area;
            if ( SDL_GetDisplayUsableBounds(System::WindowDisplay(), &area) == 0 && area.w > 0 && area.h > 0 )
            {
                int top = 0, left = 0, bottom = 0, right = 0;
                if ( SDL_GetWindowBordersSize(SDL_GL_GetCurrentWindow(), &top, &left, &bottom, &right) != 0 )
                    top = 32;   // a title bar's worth when the platform does not say
                const int maxW = std::max(640, area.w - left - right), maxH = std::max(480, area.h - top - bottom);
                if ( win.x > maxW || win.y > maxH )
                {
                    const double f = std::min((double)maxW / win.x, (double)maxH / win.y);
                    win = Common::Point((int)(win.x * f), (int)(win.y * f));
                    fmt::printf("display: the native %dx%d window fitted to the usable area: %dx%d window units\n",
                                picked.w, picked.h, win.x, win.y);
                }
            }
        }

        videoOk = System::SetVideoMode(win, 0, NULL) && videoOk;
        if ( picked.native && scale == 1 )
            System::KeepWindowInUsableArea();   // a resize keeps the old corner: the grown window can leave the area
    }
    
    _layoutMission = mission;
    UpdateRenderTarget(picked);   // the native entry on a larger drawable: drawn at its own size
    {
        const Common::Point logical = LayoutLogical(picked, mission);
        SetResVariables(logical);
        // every mission start prints it (an interface change between missions shows in the log even when the
        // logical size equals the mode, 1x)
        if ( logical != Common::Point(picked.w, picked.h) || mission )
            fmt::printf("gfx: layout %dx%d -> logical %dx%d (aspect %s, interface %s, drawable %dx%d%s%s)\n",
                        picked.w, picked.h, logical.x, logical.y, DisplayLayout::AspectKey(_aspectMode),
                        DisplayLayout::UiSizeKey(_uiSizeSel), System::GetResolution().x, System::GetResolution().y,
                        _rtFbo ? fmt::sprintf(", offscreen, window drawable %dx%d", System::DrawableSize().x,
                                              System::DrawableSize().y).c_str() : "",
                        TvMode() ? ", tv mode" : "");
    }
    ApplyResolution();
    
    bool surfaceOk = RecreateScreenSurface();
    {
        // test aid: UA_MODE_FAIL=WxH makes that size's change fail as an allocation failure would
        static const char *mf = getenv("UA_MODE_FAIL");
        int fw = 0, fh = 0;
        if ( mf && sscanf(mf, "%dx%d", &fw, &fh) == 2 && fw == picked.w && fh == picked.h )
        {
            fmt::printf("display: test aid UA_MODE_FAIL: %dx%d fails\n", fw, fh);
            surfaceOk = false;
        }
    }
    
    BeginFrame();
    SetPalette(palette_copy);
    
    if ( !videoOk || !surfaceOk )
    {
        // not recorded: the caller goes back to a size that worked (SetResolution again re-applies it fully)
        fmt::printf("display: %dx%d could not be used (%s); not recorded\n", picked.w, picked.h,
                    !videoOk ? "the window change failed" : "the UI surface could not be allocated");
        GfxSelectedMode = GfxMode();
        Gui::Instance.SetScreenSize(GetScreenSize());
        UpdateFBOSizes();
        return false;
    }

    GfxSelectedMode = picked;
    
    FSMgr::FileHandle *fil = ModeFileKept() ? NULL : uaOpenFileAlloc("env/vid.def", "w");
    if ( fil )
    {
        if (picked.windowed)
            fil->printf("%s Windowed\n", picked.name.c_str());
        else
            fil->printf("%s\n", picked.name.c_str());
            
        delete fil;
    }
    
    Gui::Instance.SetScreenSize(GetScreenSize());
    
    UpdateFBOSizes();
    return true;
}

const std::vector<GfxMode> &GFXEngine::GetAvailableModes()
{
    return graphicsModes;
}




void GFXEngine::SetTracyRmp(ResBitmap *rmp)
{
    setRSTR_trcRmp(rmp);
}

void GFXEngine::SetShadeRmp(ResBitmap *rmp)
{
    setRSTR_shdRmp(rmp);
}

GfxMode GFXEngine::GetGfxMode()
{
    return GfxSelectedMode;
}

TileMap * GFXEngine::GetTileset(int id)
{
    return raster_func208(id);
}

void GFXEngine::SetTileset(TileMap *tileset, int id)
{
    raster_func207(id, tileset);
}


bool GFXEngine::LoadPalette(const std::string &palette_ilbm)
{
    NC_STACK_bitmap *ilbm = Nucleus::CInit<NC_STACK_ilbm>( {
        {NC_STACK_rsrc::RSRC_ATT_NAME, std::string(palette_ilbm)},
        {NC_STACK_bitmap::BMD_ATT_HAS_COLORMAP, (int32_t)1}} );

    if (!ilbm)
        return false;

    SetPalette( *ilbm->getBMD_palette() );

    ilbm->Delete();

    return true;
}
    
uint8_t *GFXEngine::MakeScreenCopy(int *ow, int *oh)
{
    Common::Point res = System::GetResolution();

    // power of 2
    res.x &= ~1;
    res.y &= ~1;

    uint8_t *buf = (uint8_t *)malloc(res.x * res.y * 3);

#ifdef UA_GLES
    // No front buffer and no GL_RGB read-back in GLES: read the bound
    // framebuffer (the VR panel / eye FBO) as RGBA and pack it to RGB.
    {
        uint8_t *rgba = (uint8_t *)malloc(res.x * res.y * 4);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glReadPixels(0, 0, res.x, res.y, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        for (int i = 0; i < res.x * res.y; i++)
        {
            buf[i * 3 + 0] = rgba[i * 4 + 0];
            buf[i * 3 + 1] = rgba[i * 4 + 1];
            buf[i * 3 + 2] = rgba[i * 4 + 2];
        }
        free(rgba);
    }
#else
    // Rows of w * 3 bytes, tightly packed: the read-back (PACK) alignment decides the row stride
    // (UNPACK only affects uploads). At the default 4 a width like 1002 (3006 bytes) would be
    // written with 3008-byte rows, past the end of buf.
    GLint packAlign = 4;
    glGetIntegerv(GL_PACK_ALIGNMENT, &packAlign);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    if ( _rtFbo )
        BindFrameForRead();   // the offscreen frame (no front buffer of its own)
    else
        glReadBuffer(GL_FRONT);
    glReadPixels(0, 0, res.x, res.y, GL_RGB, GL_UNSIGNED_BYTE, buf);
    UnbindFrameForRead();
    glPixelStorei(GL_PACK_ALIGNMENT, packAlign);
#endif

    *ow = res.x;
    *oh = res.y;
    return buf;
}

uint8_t *GFXEngine::MakeDepthScreenCopy(int *ow, int *oh)
{
    Common::Point res = System::GetResolution();

    // power of 2
    res.x &= ~1;
    res.y &= ~1;

    uint8_t *buf = (uint8_t *)malloc(res.x * res.y);

#ifdef UA_GLES
    memset(buf, 0, res.x * res.y); // depth read-back does not exist in GLES
#else
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if ( _rtFbo )
        memset(buf, 0, res.x * res.y);   // the offscreen target's depth is not kept readable
    else
    {
        glReadBuffer(GL_FRONT);
        glReadPixels(0, 0, res.x, res.y, GL_DEPTH_COMPONENT, GL_UNSIGNED_BYTE, buf);
    }
#endif

    *ow = res.x;
    *oh = res.y;
    return buf;
}



SDL_Surface *GFXEngine::Screen()
{
    if (!_fills.empty())
        FlushFills(); // anyone touching the surface sees all queued tile fills first
    return ScreenSurface;
}



// Draw line Bresenham's algorithm
// Every pixel is bounds-checked against the surface it is written to (the walk tracks x/y
// instead of only a pointer). Field crash F (0.8.3, Windows 7, after 101 min on level 33):
// an access violation inside this loop from the robo map's lines; with both end points
// checked the 1998 walk cannot leave the surface by itself, so the bad line came in through
// state the walk cannot see. A pixel outside the surface is now skipped instead of written.
void GFXEngine::DrawLine(SDL_Surface *surface, const Common::Line &line, uint8_t cr, uint8_t cg, uint8_t cb )
{
    if ( !surface || !surface->pixels || !surface->format )
        return;

    if ((line.Width() == 0 && line.Height() == 0) || 
         !Common::Rect(surface->w, surface->h).IsIn(line.P1()) ||
         !Common::Rect(surface->w, surface->h).IsIn(line.P2()) )
        return;

    const int bpp = surface->format->BytesPerPixel;
    if ( bpp != 1 && bpp != 2 && bpp != 4 )
        return;

    const int xCount = line.Width();
    const int yCount = line.Height();
    const uint32_t color = SDL_MapRGBA(surface->format, cr, cg, cb, 255);

    const int sx = (line.x2 <= line.x1) ? -1 : 1;
    const int sy = (line.y2 <= line.y1) ? -1 : 1;
    const bool yMajor = xCount <= yCount;
    // A line inside the surface has at most w + h steps; anything longer is garbage
    // coordinates (and could spin for 2^31 steps): skip it.
    const int steps = yMajor ? yCount : xCount;
    if ( steps < 0 || steps > surface->w + surface->h )
        return;
    const int subSteps = yMajor ? xCount : yCount;

    const int incr1 = 2 * subSteps;
    const int incr2 = 2 * (subSteps - steps);
    int t = 2 * subSteps - steps;

    SDL_LockSurface(surface);

    uint8_t *pixels = (uint8_t *)surface->pixels;
    const int pitch = surface->pitch;
    const int w = surface->w, h = surface->h;
    int x = line.x1, y = line.y1;

    for (int i = 0; i <= steps; i++)
    {
        if ( x >= 0 && y >= 0 && x < w && y < h )
        {
            uint8_t *p = pixels + (size_t)y * pitch + (size_t)x * bpp;
            switch ( bpp )
            {
                case 1: *p = (uint8_t)color; break;
                case 2: *(uint16_t *)p = (uint16_t)color; break;
                default: *(uint32_t *)p = color; break;
            }
        }

        if ( t > 0 )
        {
            t += incr2;
            if ( yMajor ) x += sx; else y += sy;
        }
        else
            t += incr1;

        if ( yMajor ) y += sy; else x += sx;
    }

    SDL_UnlockSurface(surface);
}

void GFXEngine::BlitScaleMasked(SDL_Surface *src, Common::Rect sRect, SDL_Surface *mask, uint8_t index, SDL_Surface *dst, Common::Rect dRect)
{
    if (mask->format->BitsPerPixel != 8)
        return;
        
    if (src->w != mask->w || src->h != mask->h)
        return;
    
    if (sRect.IsEmpty() || !sRect.IsValid())
        sRect = Common::Rect(src->w, src->h);
    else if (!Common::Rect(src->w, src->h).IsIn(sRect))
        return;
    
    if (dRect.IsEmpty() || !dRect.IsValid())
        dRect = Common::Rect(dst->w, dst->h);
    else if (!Common::Rect(dst->w, dst->h).IsIn(dRect))
        return;
    
    // Try fast
    if (src->format->format == dst->format->format)
    {
        switch(src->format->BytesPerPixel)
        {
            case 2:
            {
                SDL_LockSurface(src);
                SDL_LockSurface(mask);
                SDL_LockSurface(dst);
                
                int32_t dY = (sRect.Height() << 16) / dRect.Height();
                int32_t dX = (sRect.Width()  << 16) / dRect.Width();
                
                int32_t srcY  = sRect.top << 16;
                for (int y = dRect.top; y < dRect.bottom; y++)
                {
                    uint16_t *dBuf = (uint16_t *)((uint8_t *)dst->pixels + y * dst->pitch) + dRect.left;
                    uint16_t *sBuf = (uint16_t *)((uint8_t *)src->pixels + (srcY >> 16) * src->pitch) + sRect.left;
                    uint8_t  *mBuf = (uint8_t *)mask->pixels + (srcY >> 16) * mask->pitch + sRect.left;
                    
                    int32_t xx = 0;
                    for (int x = dRect.left; x < dRect.right; x++)
                    {
                        if (mBuf[xx >> 16] == index)
                            *dBuf = sBuf[xx >> 16];
                        dBuf++;
                        xx += dX;
                    }
                    srcY += dY;
                }
                
                SDL_UnlockSurface(dst);
                SDL_UnlockSurface(mask);
                SDL_UnlockSurface(src);
            }
            break;
            
            case 4:
            {
                SDL_LockSurface(src);
                SDL_LockSurface(mask);
                SDL_LockSurface(dst);
                
                int32_t dY = (sRect.Height() << 16) / dRect.Height();
                int32_t dX = (sRect.Width()  << 16) / dRect.Width();
                
                int32_t srcY  = sRect.top << 16;
                for (int y = dRect.top; y < dRect.bottom; y++)
                {
                    uint32_t *dBuf = (uint32_t *)((uint8_t *)dst->pixels + y * dst->pitch) + dRect.left;
                    uint32_t *sBuf = (uint32_t *)((uint8_t *)src->pixels + (srcY >> 16) * src->pitch) + sRect.left;
                    uint8_t  *mBuf = (uint8_t *)mask->pixels + (srcY >> 16) * mask->pitch + sRect.left;
                    
                    int32_t xx = 0;
                    for (int x = dRect.left; x < dRect.right; x++)
                    {
                        if (mBuf[xx >> 16] == index)
                            *dBuf = sBuf[xx >> 16];
                        dBuf++;
                        xx += dX;
                    }
                    srcY += dY;
                }
                
                SDL_UnlockSurface(dst);
                SDL_UnlockSurface(mask);
                SDL_UnlockSurface(src);
            }
            break;
            
            default:
            break;
        }
    }
    else // Slow
    {
        SDL_LockSurface(src);
        SDL_LockSurface(mask);
        SDL_LockSurface(dst);

        uint8_t sbpp = src->format->BytesPerPixel;
        uint8_t dbpp = dst->format->BytesPerPixel;
        
        int32_t dY = (sRect.Height() << 16) / dRect.Height();
        int32_t dX = (sRect.Width()  << 16) / dRect.Width();

        int32_t srcY  = sRect.top << 16;
        for (int y = dRect.top; y < dRect.bottom; y++)
        {
            uint8_t *dBuf = (uint8_t *)dst->pixels + y * dst->pitch + dRect.left * dbpp;
            uint8_t *sBuf = (uint8_t *)src->pixels + (srcY >> 16) * src->pitch + sRect.left * sbpp;
            uint8_t  *mBuf = (uint8_t *)mask->pixels + (srcY >> 16) * mask->pitch + sRect.left;

            int32_t xx = 0;
            for (int x = dRect.left; x < dRect.right; x++)
            {
                if (mBuf[xx >> 16] == index)
                {
                    uint8_t r,g,b;
                    uint32_t clr = 0;
                    
                    uint8_t *spix = sBuf + (xx >> 16) * sbpp;
                    for(int i = 0; i < sbpp; i++)
                        clr |= spix[i] << (i * 8);
                    
                    SDL_GetRGB(clr, src->format, &r, &g, &b);
                    clr = SDL_MapRGB(dst->format, r, g, b);
                    
                    for(int i = 0; i < dbpp; i++)
                        dBuf[i] = (clr >> (i * 8)) & 0xFF;
                }
                dBuf += dbpp;
                xx += dX;
            }
            srcY += dY;
        }

        SDL_UnlockSurface(dst);
        SDL_UnlockSurface(mask);
        SDL_UnlockSurface(src);
    }
}

void GFXEngine::DrawFillIntCpy(SDL_Surface *src, const Common::Rect &sRect, SDL_Surface *dst, const Common::Rect &dRect)
{
    const int32_t sh = sRect.Height();
    const int32_t sw = sRect.Width();
    const int32_t dh = dRect.Height();
    const int32_t dw = dRect.Width();
        
    SDL_LockSurface(src);
    SDL_LockSurface(dst);
                    
    if (dw > sw)
    {
        uint8_t *psrc = (uint8_t *)src->pixels + sRect.top * src->pitch + sRect.left * src->format->BytesPerPixel;
        uint8_t *pdst = (uint8_t *)dst->pixels + dRect.top * dst->pitch + dRect.left * dst->format->BytesPerPixel;
        
        const int32_t nit = dw / sw;
        const int32_t nit2 = (dw % sw) * dst->format->BytesPerPixel;
        const int32_t cpsz = sw * dst->format->BytesPerPixel;
        const int32_t skipdst = dst->pitch - dw * dst->format->BytesPerPixel + nit2;
                
        int sptch = src->pitch;
        
        int ln = 0;
        uint8_t *psrcl = psrc;
        for(int ih = dh; ih > 0; --ih)
        {
            for(int n = nit; n > 0; --n)
            {
                memcpy(pdst, psrcl, cpsz);
                pdst += cpsz;
            }
            
            memcpy(pdst, psrcl, nit2);
            pdst += skipdst;
            
            ++ln;
            if (ln >= sh)
            {
                ln = 0;
                psrcl = psrc;
            }
            else
                psrcl += sptch;
        }        
    }
    else
    {
        uint8_t *psrc = (uint8_t *)src->pixels + sRect.top * src->pitch + sRect.left * src->format->BytesPerPixel;
        uint8_t *pdst = (uint8_t *)dst->pixels + dRect.top * dst->pitch + dRect.left * dst->format->BytesPerPixel;
        
        const int32_t cpsz = dw * dst->format->BytesPerPixel;
        const int32_t skipdst = dst->pitch;
                
        int sptch = src->pitch;
        
        int ln = 0;
        uint8_t *psrcl = psrc;
        for(int ih = dh; ih > 0; --ih)
        {            
            memcpy(pdst, psrcl, cpsz);
            pdst += skipdst;
            
            ++ln;
            if (ln >= sh)
            {
                ln = 0;
                psrcl = psrc;
            }
            else
                psrcl += sptch;
        }        
    }
                
    SDL_UnlockSurface(dst);
    SDL_UnlockSurface(src);
}
    
// One colour-keyed row: d[i] = s[i] unless s[i] is the key. Written as a select over
// typed pointers so the compiler vectorises it (at UI 3x the HUD tile fills are 9x
// the pixels; the old byte-stepped loop was ~5 % of the frame). Same pixels as before:
// a keyed texel leaves the destination value unchanged.
template <typename T>
static inline void CKeyRow(const T *src, T *dst, int n, uint32_t key, bool keyFits)
{
    if ( !keyFits )                 // the key can never equal a T value: plain copy
    {
        for (int i = 0; i < n; i++)
            dst[i] = src[i];
        return;
    }
    const T k = (T)key;
    for (int i = 0; i < n; i++)
    {
        const T v = src[i];
        dst[i] = (v != k) ? v : dst[i];
    }
}

template <typename T>
void GFXEngine::DrawFillIntCKey(SDL_Surface *src, const Common::Rect &sRect, SDL_Surface *dst, const Common::Rect &dRect)
{
    const int32_t sh = sRect.Height();
    const int32_t sw = sRect.Width();
    const int32_t dh = dRect.Height();
    const int32_t dw = dRect.Width();
        
    SDL_LockSurface(src);
    SDL_LockSurface(dst);
    
    uint32_t clrKey = 0;
    SDL_GetColorKey(src, &clrKey);
    const bool keyFits = clrKey == (uint32_t)(T)clrKey;

    // Pixel stepping is in T units (the old loop stepped dst BytesPerPixel for both
    // surfaces; the dispatcher only calls this with sizeof(T) == BytesPerPixel).
    const int sz = dst->format->BytesPerPixel;
    uint8_t *psrc = (uint8_t *)src->pixels + sRect.top * src->pitch + sRect.left * sz;
    uint8_t *pdst = (uint8_t *)dst->pixels + dRect.top * dst->pitch + dRect.left * sz;
    const int sptch = src->pitch;

    // dw > sw: the source row repeats nit times, then a partial nit2 run (DrawFill
    // REPEATS, never scales). dw <= sw: one dw-wide run. Rows wrap after sh lines.
    const int32_t nit = (dw > sw) ? dw / sw : 0;
    const int32_t nit2 = (dw > sw) ? dw % sw : dw;

    int ln = 0;
    uint8_t *psrcl = psrc;
    for(int ih = dh; ih > 0; --ih)
    {
        T *d = (T *)pdst;
        const T *ls = (const T *)psrcl;
        for(int n = nit; n > 0; --n)
        {
            CKeyRow<T>(ls, d, sw, clrKey, keyFits);
            d += sw;
        }
        CKeyRow<T>(ls, d, nit2, clrKey, keyFits);

        ++ln;
        if (ln >= sh)
        {
            ln = 0;
            psrcl = psrc;
        }
        else
            psrcl += sptch;

        pdst += dst->pitch;
    }
                
    SDL_UnlockSurface(dst);
    SDL_UnlockSurface(src);
}

template <typename T>
void GFXEngine::DrawFillIntACpy(SDL_Surface* src, const Common::Rect& sRect, SDL_Surface* dst, const Common::Rect& dRect)
{
    const int32_t sh = sRect.Height();
    const int32_t sw = sRect.Width();
    const int32_t dh = dRect.Height();
    const int32_t dw = dRect.Width();
        
    SDL_LockSurface(src);
    SDL_LockSurface(dst);
    
    if (dw > sw)
    {
        const int32_t skipdst = dst->pitch - dw * dst->format->BytesPerPixel;
        uint8_t *psrc = (uint8_t *)src->pixels + sRect.top * src->pitch + sRect.left * src->format->BytesPerPixel;
        uint8_t *pdst = (uint8_t *)dst->pixels + dRect.top * dst->pitch + dRect.left * dst->format->BytesPerPixel;
        
        const int32_t nit = dw / sw;
        const int32_t nit2 = dw % sw;
        uint32_t amask = src->format->Amask;
        
        const int sz = dst->format->BytesPerPixel;
        
        int sptch = src->pitch;
        
        int ln = 0;
        uint8_t *psrcl = psrc;
        for(int ih = dh; ih > 0; --ih)
        {
            
            for(int n = nit; n > 0; --n)
            {
                const uint8_t *lsrc = psrcl;
                for (int iw = sw; iw > 0; --iw)
                {
                    if (*(T *)lsrc & amask)
                        *(T *)pdst = *(T *)lsrc;
                    
                    lsrc += sz;
                    pdst += sz;
                }
            }
            
            uint8_t *rsrc = psrcl;            
            for(int iw = nit2; iw > 0; --iw)
            {
                if (*(T *)rsrc & amask)
                    *(T *)pdst = *(T *)rsrc;

                rsrc += sz;
                pdst += sz;
            }
            
            ++ln;
            if (ln >= sh)
            {
                ln = 0;
                psrcl = psrc;
            }
            else
                psrcl += sptch;
            
            pdst += skipdst;
        }        
    }
    else
    {
        const int32_t skipdst = dst->pitch - dw * dst->format->BytesPerPixel;
        uint8_t *psrc = (uint8_t *)src->pixels + sRect.top * src->pitch + sRect.left * src->format->BytesPerPixel;
        uint8_t *pdst = (uint8_t *)dst->pixels + dRect.top * dst->pitch + dRect.left * dst->format->BytesPerPixel;
        
        const int sz = dst->format->BytesPerPixel;
        
        int sptch = src->pitch;
        uint32_t amask = src->format->Amask;
        
        int ln = 0;
        uint8_t *psrcl = psrc;
        for(int ih = dh; ih > 0; --ih)
        {            
            uint8_t *rsrc = psrcl;            
            for(int iw = dw; iw > 0; --iw)
            {
                if (*(T *)rsrc & amask)
                    *(T *)pdst = *(T *)rsrc;

                rsrc += sz;
                pdst += sz;
            }
            
            ++ln;
            if (ln >= sh)
            {
                ln = 0;
                psrcl = psrc;
            }
            else
                psrcl += sptch;
            
            pdst += skipdst;
        }        
    }
                
    SDL_UnlockSurface(dst);
    SDL_UnlockSurface(src);
}

// DrawFill of a rect that crosses its surface's edge (FillClip::CLIPPED): only the pixels on the
// surface, each from the source pixel the whole fill would have used there, by the same rule the fast
// worker of that surface pair uses (colour key, alpha test, plain copy; the same pixel sizes).
struct Pix24 { uint8_t v[3]; };

static void DrawFillClipped(SDL_Surface *src, const FillClip::Rect &s, SDL_Surface *dst, const FillClip::Rect &d,
                            const FillClip::Rect &vis)
{
    const int bpp = src->format->BytesPerPixel;
#if SDL_VERSION_ATLEAST(2, 0, 9)
    const bool keyed = SDL_HasColorKey(src);
#else
    uint32_t tmp;
    const bool keyed = SDL_GetColorKey(src, &tmp) == 0;
#endif
    const uint32_t amask = src->format->Amask;
    if ( (keyed || amask) && bpp != 2 && bpp != 4 )
        return;   // the fast workers draw nothing for these either
    if ( SDL_LockSurface(src) != 0 )
        return;
    if ( SDL_LockSurface(dst) != 0 )
    {
        SDL_UnlockSurface(src);
        return;
    }
    const uint8_t *sp = (const uint8_t *)src->pixels;
    uint8_t *dp = (uint8_t *)dst->pixels;
    if ( !sp || !dp )
    {
        SDL_UnlockSurface(dst);
        SDL_UnlockSurface(src);
        return;
    }
    uint32_t key = 0;
    if ( keyed )
        SDL_GetColorKey(src, &key);
    auto run = [&](auto zero) {
        typedef decltype(zero) T;
        if ( keyed && key == (uint32_t)(T)key )
        {
            const T k = (T)key;
            FillClip::FillPixels<T>(sp, src->pitch, s, dp, dst->pitch, d, vis, [k](const T &a, T &b) { if ( a != k ) b = a; });
        }
        else if ( !keyed && amask )
        {
            const T m = (T)amask;
            FillClip::FillPixels<T>(sp, src->pitch, s, dp, dst->pitch, d, vis, [m](const T &a, T &b) { if ( a & m ) b = a; });
        }
        else   // no key, no alpha; or a key that cannot equal any pixel value (DrawFillIntCKey: a plain copy)
            FillClip::FillPixels<T>(sp, src->pitch, s, dp, dst->pitch, d, vis, [](const T &a, T &b) { b = a; });
    };
    if ( bpp == 4 )
        run(uint32_t(0));
    else if ( bpp == 2 )
        run(uint16_t(0));
    else if ( bpp == 1 )
        FillClip::FillPixels<uint8_t>(sp, src->pitch, s, dp, dst->pitch, d, vis, [](const uint8_t &a, uint8_t &b) { b = a; });
    else if ( bpp == 3 )
        FillClip::FillPixels<Pix24>(sp, src->pitch, s, dp, dst->pitch, d, vis, [](const Pix24 &a, Pix24 &b) { b = a; });
    SDL_UnlockSurface(dst);
    SDL_UnlockSurface(src);
}

void GFXEngine::DrawFill(SDL_Surface *src, const Common::Rect &sRect, SDL_Surface *dst, const Common::Rect &dRect)
{
    if (!src || !dst || sRect.IsEmpty() || dRect.IsEmpty())
        return;

    // Both paths below repeat the source rect from the rects' corners: the source must lie on its surface and the
    // rects inside FillClip's checked domain. A destination rect partly off the surface is drawn clipped; a source
    // rect off its surface, or a destination wholly off it, draws nothing.
    FillClip::Rect vis;
    const FillClip::Rect s(sRect.left, sRect.top, sRect.right, sRect.bottom);
    const FillClip::Rect d(dRect.left, dRect.top, dRect.right, dRect.bottom);
    const FillClip::Kind k = FillClip::Classify(s, src->w, src->h, d, dst->w, dst->h, &vis);
    if ( k != FillClip::INSIDE )
    {
        static int told = 0;
        if ( told < 3 )
        {
            told++;
            fmt::printf("gfx: a fill (%d,%d)-(%d,%d) from (%d,%d)-(%d,%d) crosses its surface's edge (%dx%d, source %dx%d): %s\n",
                        d.l, d.t, d.r, d.b, s.l, s.t, s.r, s.b, dst->w, dst->h, src->w, src->h,
                        k == FillClip::CLIPPED ? "clipped" : "not drawn");
        }
        if ( k == FillClip::NONE )
            return;
    }

    if (src->format->format == dst->format->format)
    {
        // the fast workers step whole rows from the corners: only for rects inside their surfaces
        if ( k == FillClip::CLIPPED )
        {
            DrawFillClipped(src, s, dst, d, vis);
            return;
        }

#if SDL_VERSION_ATLEAST(2, 0, 9)
        if (SDL_HasColorKey(src))
#else
        uint32_t tmp;
        if (SDL_GetColorKey(src, &tmp) == 0)
#endif
        {
            switch(src->format->BytesPerPixel)
            {

                case 2:
                    DrawFillIntCKey<uint16_t>(src, sRect, dst, dRect);
                    break;

                case 4:
                    DrawFillIntCKey<uint32_t>(src, sRect, dst, dRect);
                    break;

                default:
                break;
            }
        }
        else
        {
            if (src->format->Amask)
            {
                switch(src->format->BytesPerPixel)
                {

                    case 2:
                        DrawFillIntACpy<uint16_t>(src, sRect, dst, dRect);
                        break;

                    case 4:
                        DrawFillIntACpy<uint32_t>(src, sRect, dst, dRect);
                        break;

                    default:
                    break;
                }
            }
            else
                DrawFillIntCpy(src, sRect, dst, dRect);
        }  
    }
    else
    {
        // a copy per repeat of the source rect (SDL clips each one), only the repeats that touch the visible part:
        // the first at or before its top left corner, in the whole fill's pattern phase
        if ( k == FillClip::INSIDE )
            vis = d;
        const int sw = s.W(), sh = s.H();
        for (int y = FillClip::FirstRepeat(d.t, vis.t, sh); y < vis.b; y += sh)
        {
            for (int x = FillClip::FirstRepeat(d.l, vis.l, sw); x < vis.r; x += sw)
            {
                SDL_Rect lsrc = {s.l, s.t, std::min(sw, d.r - x), std::min(sh, d.b - y)};
                SDL_Rect ldst = {x, y, 0, 0};   // (SDL writes the clipped rect back into it)
                SDL_BlitSurface(src, &lsrc, dst, &ldst);
            }
        }
    }
}

void GFXEngine::Draw(SDL_Surface *src, const Common::Rect &sRect, SDL_Surface *dst, Common::Point dPoint)
{
    SDL_Rect Ssrc = sRect;
    SDL_Rect Sdst = dPoint;
    SDL_BlitSurface(src, &Ssrc, dst, &Sdst);
}

void GFXEngine::Draw(SDL_Surface *src, const Common::Rect &sRect, SDL_Surface *dst, Common::PointRect dRect)
{
    SDL_Rect Ssrc = sRect;
    if (Ssrc.w > dRect.w)
        Ssrc.w = dRect.w;
    if (Ssrc.h > dRect.h)
        Ssrc.h = dRect.h;
    SDL_Rect Sdst = dRect;
    SDL_BlitSurface(src, &Ssrc, dst, &Sdst);
}

void GFXEngine::GetGlPixTypeFmt(GLint *format, GLint *type)
{
    *format = _glPixfmt;
    *type = _glPixtype;
}

// ---------------------------------------------------------------------------
// Hi-density UI bitmap layer
//
// The hi-res text layer fixed the TTF half of "the UI looks like 1998". The
// other half - every icon, gauge, panel frame, map cursor and HUD digit - is
// bitmap TILE art (.ILB pages indexed by .FON tables) that ProcessDrawSeq
// software-blits 1:1 into ScreenSurface. ScreenSurface is the LOGICAL 2D mode
// (640x480 by default), stretched over the whole drawable as one GL_LINEAR
// quad, so those blits arrive on a 2K panel ~3x magnified and smeared.
//
// Fix: make ScreenSurface _resolution * _uiScale and multiply by _uiScale at
// the FINAL SDL call of each 2D primitive, never inside an interpreter. Every
// layout decision, the command-stream maths, _clip, ConvertPosTo2DStuff and all
// game logic keep running in logical pixels, so nothing can move; only the
// pixel density of what lands on the surface rises.
//
// The tile source has to grow with it, and for a reason worth spelling out:
// DrawFill() REPEATS the source rect over the destination rect (that is what
// draws a stretched panel edge from a 1px column) - it does not scale. Blowing
// up only the destination would therefore tile a tile N times instead of
// magnifying it. So each TileMap carries hiTex, exactly _uiScale times bigger,
// and the blit scales srcR and dstR by the same factor: sw/dw, the modulo and
// the row wrap are all preserved exactly, and the pattern is identical at N x
// the density. That is also why an installed pack's scale is authoritative
// (hd-textures/ui/pack.txt) rather than something derived from the drawable.
// ---------------------------------------------------------------------------
static const int UI_SCALE_MAX = 4;
// The UI backing surface's memory budget (CPU surface; the GPU texture is the same size).
// 512 MiB keeps every 0.8.5 case unchanged (4K with the 3x pack: 298 MiB).
const long long GFXEngine::kUiBackingBudget = 512LL << 20;
static const int SCR_TILE_W = 64;
static const int SCR_TILE_H = 32;

void GFXEngine::ResolveUiScale()
{
    if ( _uiScaleResolved )
        return;

    _uiScaleResolved = true;

    int mode = System::IniConf::GfxUiScale.Get<int32_t>();
    if ( const char *ev = getenv("UA_UI_SCALE") )
        mode = atoi(ev);

    const int pack = HDTex::UiPackScale();

    if ( mode <= 0 )
        _uiScale = pack > 0 ? pack : 1;      // auto: follow the pack, else classic
    else
        _uiScale = mode;

    if ( _uiScale < 1 )
        _uiScale = 1;
    if ( _uiScale > UI_SCALE_MAX )
        _uiScale = UI_SCALE_MAX;
    _uiScaleWant = _uiScale;   // RecreateScreenSurface may lower _uiScale to fit (BackingScale)

    if ( _uiScale > 1 )
        fmt::printf("ui-hd: UI bitmap scale %dx%s\n", _uiScale,
                    (pack == _uiScale) ? " (hd-textures/ui pack)"
                                       : " (no matching pack - sheets replicated)");
    else
        fmt::printf("ui-hd: UI bitmap scale 1x (classic)\n");
}

int GFXEngine::UiScale()
{
    // Sheets can be loaded before the first RecreateScreenSurface(), so resolve
    // on first use and then never change: hiTex surfaces built at one factor
    // must not outlive it.
    ResolveUiScale();
    return _uiScale;
}

// Exact pixel replication - no new information, but hard edges instead of the
// bilinear smear, and it keeps srcR*N / dstR*N in exact agreement for sheets
// with no HD twin.
static SDL_Surface *uiReplicate(SDL_Surface *src, int n)
{
    SDL_Surface *dst = SDL_CreateRGBSurfaceWithFormat(0, src->w * n, src->h * n,
                                                      src->format->BitsPerPixel,
                                                      src->format->format);
    if ( !dst )
        return NULL;

    const int bpp = src->format->BytesPerPixel;

    SDL_LockSurface(src);
    SDL_LockSurface(dst);

    for (int y = 0; y < src->h; y++)
    {
        const uint8_t *srow = (const uint8_t *)src->pixels + y * src->pitch;

        for (int ry = 0; ry < n; ry++)
        {
            uint8_t *drow = (uint8_t *)dst->pixels + (y * n + ry) * dst->pitch;

            for (int x = 0; x < src->w; x++)
            {
                const uint8_t *sp = srow + x * bpp;
                for (int rx = 0; rx < n; rx++)
                {
                    memcpy(drow, sp, bpp);
                    drow += bpp;
                }
            }
        }
    }

    SDL_UnlockSurface(dst);
    SDL_UnlockSurface(src);

    return dst;
}

// Turn a pack PNG (alpha-keyed, the pipeline's --key-out alpha contract) into a
// surface the software blitter can consume: same pixel format as the original
// sheet, transparency expressed as the SAME exact colour key, and no accidental
// key colour left inside the art (that would punch holes through an icon).
static SDL_Surface *uiFromPackPng(SDL_Surface *raw, SDL_Surface *like, uint32_t key)
{
    SDL_Surface *rgba = SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_RGBA32, 0);
    if ( !rgba )
        return NULL;

    SDL_Surface *dst = SDL_CreateRGBSurfaceWithFormat(0, raw->w, raw->h,
                                                      like->format->BitsPerPixel,
                                                      like->format->format);
    if ( !dst )
    {
        SDL_FreeSurface(rgba);
        return NULL;
    }

    // What the key colour must NOT be confused with: art that happens to be
    // pure yellow. Nudge it by one green level - invisible, and it keeps the
    // exact-match key honest.
    const uint32_t nearKey = SDL_MapRGB(dst->format, 255, 254, 0);

    SDL_LockSurface(rgba);
    SDL_LockSurface(dst);

    for (int y = 0; y < raw->h; y++)
    {
        const uint8_t *srow = (const uint8_t *)rgba->pixels + y * rgba->pitch;
        uint8_t *drow = (uint8_t *)dst->pixels + y * dst->pitch;

        for (int x = 0; x < raw->w; x++)
        {
            const uint8_t *sp = srow + x * 4;
            uint32_t px;

            if ( sp[3] < 128 )
            {
                px = key;
            }
            else
            {
                px = SDL_MapRGBA(dst->format, sp[0], sp[1], sp[2], 255);
                if ( px == key )
                    px = nearKey;
            }

            switch (dst->format->BytesPerPixel)
            {
                case 2: *(uint16_t *)(drow + x * 2) = (uint16_t)px; break;
                case 4: *(uint32_t *)(drow + x * 4) = px; break;
                default: break;
            }
        }
    }

    SDL_UnlockSurface(dst);
    SDL_UnlockSurface(rgba);
    SDL_FreeSurface(rgba);

    // Without this the whole surface is opaque and DrawFill takes its
    // alpha-copy path, painting the key colour as solid yellow. (Seen exactly
    // once, on the title screen's identity strip - the only shell element whose
    // tile actually relies on the key.)
    SDL_SetColorKey(dst, SDL_TRUE, key);

    return dst;
}

// Runtime guarantee for the tile blit: at _uiScale > 1 a hi-density source MUST
// exist, or srcR*N against dstR*N would repeat the tile instead of magnifying
// it. AttachUiSheet() fills hiTex from the pack at load; anything it never saw
// (or a scale changed underneath us) falls back to exact replication here.
SDL_Surface *GFXEngine::UiSheetFor(TileMap *tileset)
{
    if ( UiScale() <= 1 || !tileset )
        return NULL;

    if ( tileset->hiTex && tileset->hiScale == _uiScale )
        return tileset->hiTex;

    if ( tileset->hiTex )
    {
        SDL_FreeSurface(tileset->hiTex);
        tileset->hiTex = NULL;
    }
    _uiArtGen++;

    SDL_Surface *src = tileset->img ? tileset->img->GetSwTex() : NULL;
    if ( !src )
        return NULL;

    uint32_t key = 0;
    const bool keyed = ( SDL_GetColorKey(src, &key) == 0 );

    SDL_Surface *hi = uiReplicate(src, _uiScale);
    if ( !hi )
        return NULL;

    if ( keyed )
        SDL_SetColorKey(hi, SDL_TRUE, key);
    SDL_SetSurfaceBlendMode(hi, SDL_BLENDMODE_NONE);

    tileset->hiTex = hi;
    tileset->hiScale = _uiScale;
    return hi;
}

void GFXEngine::AttachUiSheet(TileMap *tileset, const std::string &sheetName)
{
    if ( !tileset || !tileset->img )
        return;

    SDL_Surface *src = tileset->img->GetSwTex();
    if ( !src )
        return;

    const std::string base = HDTex::UiFileName(sheetName, src);

    // The 2D layer never reaches PrepareTexture, so UA_TEX_DUMP cannot see
    // these sheets at all; UA_UI_DUMP is their own hook and feeds exactly the
    // same hd-pipeline.
    if ( HDTex::UiDumpEnabled() )
    {
        HDTex::MakeDir("hd-dump");
        HDTex::MakeDir("hd-dump/ui");

        const std::string path = "hd-dump/ui/" + base;
        if ( !HDTex::FileExists(path) )
            IMG_SavePNG(src, path.c_str());
    }

    const int n = UiScale();
    if ( n <= 1 || tileset->hiTex )
        return;

    uint32_t key = 0;
    const bool keyed = ( SDL_GetColorKey(src, &key) == 0 );

    SDL_Surface *hi = NULL;

    const std::string path = HDTex::UiPackDir() + base;
    if ( HDTex::FileExists(path) )
    {
        SDL_Surface *raw = IMG_Load(path.c_str());
        if ( raw )
        {
            if ( raw->w == src->w * n && raw->h == src->h * n && keyed )
            {
                hi = uiFromPackPng(raw, src, key);
                if ( hi )
                    fmt::printf("ui-hd: %s (%dx%d -> %dx%d)\n", HDTex::LogName(path),
                                src->w, src->h, hi->w, hi->h);
            }
            else
            {
                fmt::printf("ui-hd: %s IGNORED - %dx%d is not %dx sheet %dx%d\n",
                            HDTex::LogName(path), raw->w, raw->h, n, src->w, src->h);
            }
            SDL_FreeSurface(raw);
        }
    }

    if ( !hi )
    {
        hi = uiReplicate(src, n);
        if ( hi && keyed )
            SDL_SetColorKey(hi, SDL_TRUE, key);
    }

    if ( !hi )
        return;

    SDL_SetSurfaceBlendMode(hi, SDL_BLENDMODE_NONE);

    tileset->hiTex = hi;
    tileset->hiScale = n;
    _uiArtGen++;   // window keys (WinSlot): a sheet's look changed
}

int GFXEngine::MaxTextureSize()
{
    if ( _maxTexSize <= 0 )
    {
        GLint v = 0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &v);
        _maxTexSize = v > 0 ? v : 4096;
        if ( const char *t = getenv("UA_MAX_TEX") ) // test aid: pretend a smaller GPU limit
            if ( atoi(t) > 0 && atoi(t) < _maxTexSize )
                _maxTexSize = atoi(t);
    }
    return _maxTexSize;
}

bool GFXEngine::RecreateScreenSurface()
{
    FlushFills();
    ResolveUiScale();

    if ( !screenTex )
        glGenTextures(1, &screenTex);

    _states.Tex = screenTex;
    _states.TexMip = false;
    SetRenderStates(0);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    // The UI backing surface is logical x scale, as a CPU surface AND one GL texture. Start
    // at the scale that fits the GPU's texture limit and the memory budget (LayoutLogical
    // already clamped the logical size, at 1x too); allocate both and check GL; on failure
    // step the scale down, then try the classic 640x480. The previous surface stays in use
    // until a new pair is valid, so the HUD never has a missing surface. Scale >= 2 keeps
    // the dirty-tile uploads. Sheets built at another scale are rebuilt on use (UiSheetFor).
    SDL_Surface *old = ScreenSurface;
    const int oldScale = _uiScale;
    const Common::Point oldRes = _surfaceRes;
    int start = DisplayLayout::BackingScale(_uiScaleWant, DisplayLayout::Size(_resolution.x, _resolution.y),
                                            MaxTextureSize(), kUiBackingBudget);
    if ( start != _uiScaleWant )
        fmt::printf("ui-hd: UI bitmap scale %dx -> %dx for %dx%d (texture limit %d, budget %d MiB)\n", _uiScaleWant,
                    start, _resolution.x, _resolution.y, MaxTextureSize(), (int)(kUiBackingBudget >> 20));

    // One candidate pair: a zero-filled CPU surface becomes ScreenSurface and its GL texture
    // is made from that surface (a cleared texture, never uninitialised GPU memory; the one
    // upload call below is what tests/gl_texture_init_test.cpp checks). A GL error puts the
    // previous surface back and frees the candidate.
    auto tryAdopt = [&](const Common::Point &res, int s) -> bool {
        if ( (long long)res.x * s > MaxTextureSize() || (long long)res.y * s > MaxTextureSize() )
            return false;
        SDL_Surface *n = SDL_CreateRGBSurface(0, res.x * s, res.y * s, _pixfmt->BitsPerPixel, _pixfmt->Rmask,
                                              _pixfmt->Gmask, _pixfmt->Bmask, _pixfmt->Amask);
        if ( !n )
        {
            fmt::printf("ui-hd: %dx%d UI surface failed (%s)\n", res.x * s, res.y * s, SDL_GetError());
            return false;
        }
        ScreenSurface = n;
        while ( glGetError() != GL_NO_ERROR ) {}
        TexImageFromSurface(ScreenSurface, _glPixfmt, _glPixtype);
        GLenum e = glGetError();
        static int failAid = getenv("UA_UI_ALLOC_FAIL") ? atoi(getenv("UA_UI_ALLOC_FAIL")) : 0; // test aid
        if ( failAid > 0 && e == GL_NO_ERROR )
        {
            failAid--;
            e = GL_OUT_OF_MEMORY;
        }
        if ( e != GL_NO_ERROR )
        {
            fmt::printf("ui-hd: %dx%d UI texture failed (GL error 0x%x)\n", res.x * s, res.y * s, (unsigned)e);
            ScreenSurface = old;
            SDL_FreeSurface(n);
            return false;
        }
        return true;
    };

    bool ok = false;
    for ( int s = start; s >= 1 && !ok; s-- )
        if ( (ok = tryAdopt(_resolution, s)) )
            _uiScale = s;
    const bool requested = ok; // the layout asked for (any scale); the fallbacks below report false
    if ( !ok && _resolution != Common::Point(DEFAULT_WIDTH, DEFAULT_HEIGHT) )
    {
        fmt::printf("ui-hd: falling back to the classic %dx%d layout\n", DEFAULT_WIDTH, DEFAULT_HEIGHT);
        SetResVariables(Common::Point(DEFAULT_WIDTH, DEFAULT_HEIGHT));
        if ( (ok = tryAdopt(_resolution, 1)) )
            _uiScale = 1;
    }
    if ( !ok )
    {
        // nothing could be allocated: keep the working surface (ScreenSurface == old) and its
        // layout, and make its texture from it again (a failed attempt may have replaced it)
        fmt::printf("ui-hd: no new UI surface; keeping the previous one\n");
        if ( old )
        {
            _uiScale = oldScale;
            SetResVariables(oldRes);
            TexImageFromSurface(old, _glPixfmt, _glPixtype);
        }
        return false;
    }
    if ( old && old != ScreenSurface )
        SDL_FreeSurface(old);
    _surfaceRes = _resolution;
    _screenHashValid = false;
    _screenNzValid = false;
    CheckNewLayerTexture("screen layer", ScreenSurface->w, ScreenSurface->h);

    // Tiled upload only for the hi-density UI (UI pack on); the classic 1x path
    // (preset Original) keeps the full clear + upload exactly as before.
    const char *tv = getenv("UA_UI_TILED");
    // VR: never tiled - the VR 2D path has its own dirty-row clear/upload (perf).
    _scrTiled = !_vrMode && _uiScale > 1 && ScreenSurface && ScreenSurface->format->BytesPerPixel == 4 &&
                !(tv && tv[0] == '0');
    _scrVerify = (_scrTiled && tv && tv[0] == '2') ? 1 : 0;
    if ( _scrTiled )
    {
        _scrTilesX = (ScreenSurface->w + SCR_TILE_W - 1) / SCR_TILE_W;
        _scrTilesY = (ScreenSurface->h + SCR_TILE_H - 1) / SCR_TILE_H;
        _scrTileNow.assign(_scrTilesX * _scrTilesY, 1);   // unknown content: clear + upload all once
        _scrTileGpu.assign(_scrTilesX * _scrTilesY, 1);   // conservative: re-upload every tile once
        _scrGpuAny = true;
    }
    {
        const char *sv = getenv("UA_UI_1XSCAN");
        _scr1x = !_scrTiled && !_vrMode && ScreenSurface && ScreenSurface->format->BytesPerPixel == 4 &&
                 !(sv && sv[0] == '0');
        if ( _scr1x )
        {
            _scrTilesX = (ScreenSurface->w + SCR_TILE_W - 1) / SCR_TILE_W;
            _scrTilesY = (ScreenSurface->h + SCR_TILE_H - 1) / SCR_TILE_H;
            _scrTileGpu.assign(_scrTilesX * _scrTilesY, 1);   // unknown GPU content: send every tile once
            _scrGpuAny = true;
        }
    }
    {
        static int hz = -1;
        if ( hz < 0 )
        {
            const char *v = getenv("UA_MAP_HZ");
            hz = v ? std::max(0, atoi(v)) : 30;
        }
        _rg.Setup(_scrTiled ? ScreenSurface->w : 0, _scrTiled ? ScreenSurface->h : 0, SCR_TILE_W, SCR_TILE_H, _scrTiled ? hz : 0);
        _rgHz = hz;
        std::vector<uint8_t>().swap(_blendTiles);
        if ( _scrTiled && WinOverWanted() )
        {
            try { _blendTiles.assign((size_t)_scrTilesX * _scrTilesY, 0); }
            catch ( const std::bad_alloc & ) { std::vector<uint8_t>().swap(_blendTiles); }
        }
        _blendTrack = false;
        std::vector<uint32_t>().swap(_rgSnap);
        std::vector<uint32_t>().swap(_rgA);
        std::vector<uint32_t>().swap(_rgTextSnap);
        std::vector<uint32_t>().swap(_rgTextA);
        _rgTextRects.clear();
        _rgTextRectsA.clear();
        _rgTextDrawing = 0;
        std::vector<uint8_t>().swap(_rgWinPass[kMapProbe]);
        std::vector<uint8_t>().swap(_rgWinTileOk[kMapProbe]);
        _rgWinComp[kMapProbe] = false;
        _rgWinUnderRecent[kMapProbe] = 0;
        _winProbePending[kMapProbe] = 0;
        _winProbeDefer[kMapProbe] = false;
        {
            const char *v = getenv("UA_WIN_CACHE");
            _winCacheOn = !(v && v[0] == '0');
#ifdef UA_TEST_HOOKS
            v = getenv("UA_WIN_VERIFY");   // (test builds only)
            _winVerify = v && v[0] == '1';
#endif
        }
        // off (UA_WIN_CACHE=0) or no tiled layer: the window trackers get no tile masks and are never walked
        _winTrackersOn = _scrTiled && _winCacheOn;
        for (int i = 0; i < kWinRegions; i++)
        {
            _rgWin[i].SetKeyOnly(true);
            _rgWin[i].Setup(_winTrackersOn ? ScreenSurface->w : 0, _winTrackersOn ? ScreenSurface->h : 0, SCR_TILE_W, SCR_TILE_H,
                            _winTrackersOn ? 1 : 0);
            std::vector<uint32_t>().swap(_rgWinSnap[i]);
            std::vector<uint32_t>().swap(_rgWinTextSnap[i]);
            _rgWinTextRects[i].clear();
            std::vector<uint8_t>().swap(_rgWinPass[i]);
            std::vector<uint8_t>().swap(_rgWinTileOk[i]);
            _rgWinComp[i] = false;
            _rgWinUnderRecent[i] = 0;
            _winProbePending[i] = 0;
            _winProbeDefer[i] = false;
            _rgGate[i].Reset();
        }
        _rgGate[kMapProbe].Reset();
        _winProbeDirty = false;
        std::vector<uint32_t>().swap(_winProbeSave);
        std::vector<uint32_t>().swap(_winProbeTextSave);
        _rgPlaced.clear();
        _textRectsFrame.clear();
        _winDrawing = -1;
        _uiArtGen++;
    }

    RecreateTextSurface();
    return requested;
}

// Tiled screen surface (see gfx.h). Marks every tile holding a non-zero pixel.
void GFXEngine::MarkScreen(int x, int y, int w, int h)
{
    if ( !_scrTiled || w <= 0 || h <= 0 )
        return;
    int x0 = std::max(0, x), y0 = std::max(0, y);
    int x1 = std::min(ScreenSurface->w, x + w), y1 = std::min(ScreenSurface->h, y + h);
    if ( x1 <= x0 || y1 <= y0 || _rgVerifyMute )
        return;
    auto clearTile = [this](int tx, int ty, int tw, int th) { ClearRetainedTile(tx, ty, tw, th); };
    _rg.OnMark(x0, y0, x1 - x0, y1 - y0, clearTile);
    for (int i = 0; i < kWinRegions && _winTrackersOn; i++)
        if ( _rgWinIdle[i] <= 1 )   // only windows placed last frame (an idle one holds nothing)
            _rgWin[i].OnMark(x0, y0, x1 - x0, y1 - y0, clearTile);
    for (int ty = y0 / SCR_TILE_H; ty <= (y1 - 1) / SCR_TILE_H; ty++)
        for (int tx = x0 / SCR_TILE_W; tx <= (x1 - 1) / SCR_TILE_W; tx++)
            _scrTileNow[ty * _scrTilesX + tx] = 1;
}

// Retained UI region (gfx.h RegionSlot, rules in ui_region.h).
static double RegionNowMs()
{
    return SDL_GetPerformanceCounter() * 1000.0 / SDL_GetPerformanceFrequency();
}

void GFXEngine::RegionClearTiles()
{
    _rg.ForEachHeld([this](int x, int y, int w, int h) { ClearRetainedTile(x, y, w, h); });
    _rg.DropHeld();
}

// A retained tile given up (map or window): zeroed whole, never through SDL_FillRect, which obeys
// the clip a text draw may have installed at that moment (ui_region.h ClearPixels32).
void GFXEngine::ClearRetainedTile(int x, int y, int w, int h)
{
#ifdef UA_TEST_HOOKS
    // test aid UA_UI_OLDCLEAR=1: the clipped fill this replaced (to reproduce what it left behind)
    static int oldClear = -1;
    if ( oldClear < 0 ) { const char *v = getenv("UA_UI_OLDCLEAR"); oldClear = (v && v[0] == '1') ? 1 : 0; }
    if ( oldClear )
    {
        SDL_Rect r = {x, y, w, h};
        SDL_FillRect(ScreenSurface, &r, 0);
    }
    else
#endif
        UiRegion::ClearPixels32((uint8_t *)ScreenSurface->pixels, ScreenSurface->pitch, ScreenSurface->w, ScreenSurface->h, x, y, w, h);
    if ( _scrVerify )
    {
        // UA_UI_TILED=2: a tile given up must be empty now, whatever clip is installed
        static long long released = 0, notClear = 0;
        released++;
        bool clean = true;
        for (int yy = std::max(0, y); yy < std::min(ScreenSurface->h, y + h) && clean; yy++)
        {
            const uint32_t *row = (const uint32_t *)((const uint8_t *)ScreenSurface->pixels + (size_t)yy * ScreenSurface->pitch);
            for (int xx = std::max(0, x); xx < std::min(ScreenSurface->w, x + w); xx++)
                if ( row[xx] ) { clean = false; break; }
        }
        if ( !clean )
            notClear++;
        if ( !clean || released % 500 == 0 )
            printf("ui-region clear check: %lld retained tiles given up, %lld not fully cleared%s\n", released, notClear,
                   clean ? "" : " (this one)");
    }
}

int UaBlit(SDL_Surface *s, const SDL_Rect *sr, SDL_Surface *d, SDL_Rect *dr)
{
    SDL_Rect whole;
    if ( !dr && d ) { whole = SDL_Rect{0, 0, d->w, d->h}; }
    const int rc = SDL_UpperBlit(s, sr, d, dr);
    if ( rc == 0 )
        Engine.NoteBlit(s, d, dr ? dr : &whole);
    return rc;
}

int UaBlitScaled(SDL_Surface *s, const SDL_Rect *sr, SDL_Surface *d, SDL_Rect *dr)
{
    SDL_Rect whole;
    if ( !dr && d ) { whole = SDL_Rect{0, 0, d->w, d->h}; }
    const int rc = SDL_UpperBlitScaled(s, sr, d, dr);
    if ( rc == 0 )
        Engine.NoteBlit(s, d, dr ? dr : &whole);
    return rc;
}

void GFXEngine::NoteBlit(SDL_Surface *src, SDL_Surface *dst, const SDL_Rect *dr)
{
    if ( !_blendTrack || _rgVerifyMute || dst != ScreenSurface || !src || !dr || dr->w <= 0 || dr->h <= 0 || _blendTiles.empty() )
        return;
    SDL_BlendMode bm = SDL_BLENDMODE_NONE;
    if ( SDL_GetSurfaceBlendMode(src, &bm) == 0 && bm == SDL_BLENDMODE_NONE )
        return;   // a replacement (colour-keyed or not): composable
    const int x0 = std::max(0, (int)dr->x), y0 = std::max(0, (int)dr->y);
    const int x1 = std::min(ScreenSurface->w, dr->x + dr->w), y1 = std::min(ScreenSurface->h, dr->y + dr->h);
    for (int ty = y0 / SCR_TILE_H; ty <= (y1 - 1) / SCR_TILE_H && x1 > x0 && y1 > y0; ty++)
        for (int tx = x0 / SCR_TILE_W; tx <= (x1 - 1) / SCR_TILE_W; tx++)
            _blendTiles[(size_t)ty * _scrTilesX + tx] = 1;
}

bool GFXEngine::RgMayProbe(int id, bool timerOnly) const
{
    double fpp = id == kMapProbe ? (1000.0 / std::max(1, _rgHz)) / std::max(0.5, _frameMsAvg) : -1.0;
#ifdef UA_TEST_HOOKS
    // test aid UA_PROBE_ANYRATE=1 (test builds): the map's frames-per-period rule off, so that a verifier run (slow frames)
    // still exercises the map composed over markers; every other rule stays
    static int anyRate = -1;
    if ( anyRate < 0 ) { const char *v = getenv("UA_PROBE_ANYRATE"); anyRate = (v && v[0] == '1') ? 1 : 0; }
    if ( anyRate )
        fpp = -1.0;
#endif
    return _rgGate[id].MayProbe(timerOnly, _rgFrame, fpp);
}

void GFXEngine::WinProbeAbort(int id)
{
    if ( id >= 0 && id <= kMapProbe && _winProbeDefer[id] )
        _winProbeOk[id] = false;   // WinProbeBegin then finishes without composing
}

// 4K at 3x, half the screen: 2 x 75 MB. Bigger maps are drawn every frame as before.
const size_t GFXEngine::kRegionBudget = 160u << 20;
const uint32_t GFXEngine::kWinProbe;

void GFXEngine::SetFadeRound(bool round)
{
#ifndef UA_GLES
    _fogFlag = round ? 2.0f : 1.0f;   // RenderStates refreshes Fog.x / AlphaFog.x on the next draw
#else
    (void)round;                      // Quest: depth fade as before
#endif
}

// Exact-size storage for a region copy (no geometric growth past the cap); false = no memory.
static bool RegionBuf(std::vector<uint32_t> &buf, size_t n)
{
    if ( buf.size() == n && buf.capacity() == n )
        return true;
    std::vector<uint32_t>().swap(buf);
#ifdef UA_TEST_HOOKS
    // test aid UA_UI_ALLOC_FAIL=region:<n> (test builds only): the next n map / window copy allocations fail
    static int failAid = -1;
    if ( failAid < 0 )
    {
        const char *v = getenv("UA_UI_ALLOC_FAIL");
        failAid = (v && !strncmp(v, "region:", 7)) ? atoi(v + 7) : 0;
    }
    if ( failAid > 0 )
    {
        failAid--;
        printf("ui-region: copy of %zu px not made (test aid)\n", n);
        return false;
    }
#endif
    try
    {
        std::vector<uint32_t>(n).swap(buf);
    }
    catch ( const std::bad_alloc & )
    {
        std::vector<uint32_t>().swap(buf);
        return false;
    }
    return true;
}

static void RectListAdd(std::vector<SDL_Rect> &list, const SDL_Rect &r);   // (text layer, below)

int GFXEngine::RegionSlot(int lx, int ly, int lw, int lh, uint64_t key, uint64_t keyA)
{
    if ( !RegionEligible() )
        return 1;   // no slot this frame: the tracker drops what it holds
    Screen();   // any queued tile fills land first
    const int n = _uiScale;
    int x0 = std::max(0, lx * n), y0 = std::max(0, ly * n);
    int x1 = std::min(ScreenSurface->w, (lx + lw) * n), y1 = std::min(ScreenSurface->h, (ly + lh) * n);
    UiRegion::Rect r(x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0));
    const UiRegion::Rect T = TextSurface ? WinTextRect(lx, ly, lw, lh) : UiRegion::Rect();
    // one budget for every saved copy: its own copies, its probe mask (if any) and everything the windows keep
    if ( ((size_t)r.w * r.h + (size_t)T.w * T.h) * 4 * 2 + _rgWinPass[kMapProbe].capacity() + RgWindowsResident() > kRegionBudget )
    {
        // over the memory cap: no slot this frame, so the tracker drops what it holds
        std::vector<uint32_t>().swap(_rgSnap);
        std::vector<uint32_t>().swap(_rgA);
        std::vector<uint32_t>().swap(_rgTextSnap);
        std::vector<uint32_t>().swap(_rgTextA);
        return 1;
    }
    // a retained window already placed under it this frame: drawn as before (no slot), so two
    // regions never hold the same tile
    if ( RgPlacedOverlap(r) )
        return 1;
    _rgPlaced.push_back(r);
    _rgIdleFrames = 0;
    // layer or window changes (surface scale, drawable size) never reuse an old drawing
    const Common::Point drw = System::GetResolution();
    bool textUnder = false;
    if ( !TextSurface )
    {
        const int geo[] = {n, ScreenSurface->w, ScreenSurface->h, drw.x, drw.y};
        key = UiRegion::Fnv(key, geo, sizeof(geo));
        keyA = UiRegion::Fnv(keyA, geo, sizeof(geo));
    }
    else
    {
        // with the text layer also its size, the logical size and the interface art (tile sheets, fonts,
        // palette: the map's text is kept as drawn with the hi-res font of that moment)
        const int geo[] = {n, ScreenSurface->w, ScreenSurface->h, drw.x, drw.y, _resolution.x, _resolution.y,
                           TextSurface->w, TextSurface->h};
        key = UiRegion::FnvV(UiRegion::Fnv(key, geo, sizeof(geo)), _uiArtGen);
        keyA = UiRegion::FnvV(UiRegion::Fnv(keyA, geo, sizeof(geo)), _uiArtGen);
        // text drawn under the map this frame: its saved drawing would cover those glyphs where the
        // fresh one clears them (text cover); drawn as before (the tracker sees it as drawn under)
        const UiRegion::Rect U = UnderTextRect(r, T);   // (the text cover's own mapping, as WinSlot)
        for (const SDL_Rect &q : _textRectsFrame)
            if ( q.x < U.x + U.w && U.x < q.x + q.w && q.y < U.y + U.h && U.y < q.y + q.h )
            {
                _rg.NoteBefore(r.x, r.y, r.w, r.h);
                textUnder = true;
                break;
            }
    }
    static int reuse = -1;
    if ( reuse < 0 ) { const char *v = getenv("UA_MAP_LAYER"); reuse = (v && v[0] == '0') ? 0 : 1; }
    const double now = RegionNowMs();
    {
        // UA_MAP_STATS=1: one line every 5 s (measurements).
        static int on = -1;
        static double last = 0;
        if ( on < 0 ) { const char *v = getenv("UA_MAP_STATS"); on = (v && v[0] == '1') ? 1 : 0; last = now; }
        if ( on && now - last >= 5000.0 )
        {
            const UiRegion::Tracker::Stats &st = _rg.GetStats();
            long long tpx = 0;
            for (const SDL_Rect &q : _rgTextRects)
                tpx += (long long)q.w * q.h;
            printf("ui-region: map %dx%d px, drawn %lld, reused %lld, tiles copied back %lld, uploads skipped %lld, held dropped %lld; drawing %.2f ms avg; units only %lld (tiles restored %lld); last other write %d,%d %dx%d; text rects %zu (%lld px, layer part %zu); slots with: no valid drawing %ld, drew outside %ld, text %ld, rect change %ld, key change %ld, timer %ld, drawn under %ld, under in the saved drawing %ld (last box drawn under it %d,%d %dx%d); reused over an underlay %ld; probed copy %s (%d of its tiles blend or were left out, %ld probe drawings)\n",
                   r.w, r.h, st.fresh, st.replay, st.copied, st.keptSkips, st.dropped, st.fresh ? _rgDrawMs / st.fresh : 0.0, st.unitsOnly, st.restored,
                   _rg.LastForeign().x, _rg.LastForeign().y, _rg.LastForeign().w, _rg.LastForeign().h, _rgTextRects.size(), tpx, _rgTextRectsA.size(),
                   _rgWhy[0], _rgWhy[1], _rgWhy[2], _rgWhy[3], _rgWhy[4], _rgWhy[5], _rgWhy[6], _rgWhy[7],
                   _rgUnderBox.x, _rgUnderBox.y, _rgUnderBox.w, _rgUnderBox.h, _rgWinOver[kMapProbe],
                   _rgWinComp[kMapProbe] ? "in use" : "none", RgBlendTiles(kMapProbe), _rgWinProbeDraws[kMapProbe]);
            last = now;
        }
    }
    const size_t tn = (size_t)T.w * T.h;
    if ( _rg.Valid() && (_rgSnap.size() != (size_t)_rg.R().w * _rg.R().h ||
                         (TextSurface && !_rgTextRects.empty() && _rgTextSnap.size() != tn)) )
        _rg.Invalidate();   // (never: a valid drawing has its copies) drawn anew rather than copied from nothing
    if ( TextSurface && _rg.Valid() )
    {
        // putting its text back (REPLAY / unit-layer drawing) must not run out of memory half way
        bool room = TextPutReserve(std::max(_rgTextRects.size(), _rgTextRectsA.size()) + 1);
        if ( room )
        {
            try { _rgTextRects.reserve(_rgTextRectsA.size()); }
            catch ( const std::bad_alloc & ) { room = false; }
        }
        if ( !room )
            _rg.Invalidate();   // drawn instead
    }
    // the window/sector layer is reused only with its text copy (when it drew any text)
    const bool aText = !TextSurface || _rgTextRectsA.empty() || (_rgTextA.size() == tn && T == _rgTextR);
    // units' markers drawn under the map (drawn before the windows): its last drawing is reused over them where it
    // composes with them exactly (as a window's, WinSlot); the probes need the window switch on too
    const bool overOn = WinOverOn() && _winCacheOn;
    const bool compBefore = _rgWinComp[kMapProbe];
    const UiRegion::Tracker::Action act = _rg.SlotOver(r, key, keyA, now, reuse && _rgA.size() == (size_t)r.w * r.h && aText,
        [&](const UiRegion::Rect &rr) { return overOn && !textUnder && WinUnderComposable(kMapProbe, rr); });
    _winTextUnder[kMapProbe] = textUnder;
    if ( _rg.UnderNow() && !textUnder && overOn )
        _rgWinUnderRecent[kMapProbe] = 600;   // drawings of the next ~10 s are probed (RegionDrawn)
    (void)compBefore;
    {
        // probe gating (gfx.h): key stability and gap, the pay-off of a probed copy, a timed redraw alone never probes
        const bool keyChanged = key != _rgMapLastKey;
        _rgMapLastKey = key;
        _rgGate[kMapProbe].KeySeen(keyChanged);
        _rgGate[kMapProbe].Outcome(act != UiRegion::Tracker::REPLAY, _rgFrame);
        _rgFrameKind[kMapProbe] = act == UiRegion::Tracker::REPLAY ? UiRegion::ProbeGate::FRAME_REUSED : UiRegion::ProbeGate::FRAME_DRAWN;
        _rgMapTimerOnly = _rg.LastWhy() == 32;
    }
    for (int b = 0; b < 8; b++)
        if ( _rg.LastWhy() & (1 << b) )
            _rgWhy[b]++;   // (UA_MAP_STATS)
    if ( _rg.UnderNow() )
        _rgUnderBox = _rg.BeforeBox();
    _drawFail = false;   // this frame's map drawing steps (RegionLayerDone / RegionDrawn)
    if ( act != UiRegion::Tracker::REPLAY )
        _rgWinComp[kMapProbe] = false;   // its saved pixels change (a unit-layer drawing too): composed again only after new probes
    if ( act == UiRegion::Tracker::DRAW )
    {
        RegionClearTiles();   // the old drawing, wherever it was
        _rgDrawT0 = now;
        _rgTextR = T;
        _rgTextRects.clear();
        _rgTextRectsA.clear();
        _rgTextDrawing = TextSurface ? 1 : 0;   // its text is recorded (TextLayerDirty)
#ifdef UA_TEST_HOOKS
        _vHashOn = _winVerify;
        _vHash = UiRegion::kFnvSeed;
#endif
        BlendTrackStart();
        _probeClip[kMapProbe] = _clip;
        _probePen[kMapProbe] = _field_4;
        return 1;
    }
    const UiRegion::Rect &R = _rg.R();
    if ( act == UiRegion::Tracker::DRAW_UNITS )
    {
        _rgDrawT0 = now;
        if ( TextSurface )
        {
            // the window/sector layer's text back in place (the unit layer's text is drawn now, recorded)
            RgTextPutBack(_rgTextRectsA, _rgTextA);
            _rgTextRects = _rgTextRectsA;   // (capacity reserved before the slot: RgTextReserve)
            _rgTextDrawing = 2;
        }
#ifdef UA_TEST_HOOKS
        _vHashOn = _winVerify;
        _vHash = _rgHashA;   // what the kept window/sector layer drew, then the unit layer
#endif
        _rg.ForEachRestore([this, &R](int x, int y, int w, int h) {
            MarkScreen(x, y, w, h);
            uint8_t *dst = (uint8_t *)ScreenSurface->pixels;
            for (int yy = y; yy < y + h; yy++)
                memcpy(dst + (size_t)yy * ScreenSurface->pitch + (size_t)x * 4,
                       &_rgA[(size_t)(yy - R.y) * R.w + (x - R.x)], (size_t)w * 4);
        });
        return 2;
    }
    const bool over = _rg.UnderNow();   // reused over units' markers drawn under it (composable tiles only: SlotOver)
    _mapVerifyOver = false;
    if ( over )
    {
        _rgWinOver[kMapProbe]++;
#ifdef UA_TEST_HOOKS
        if ( _winVerify )
        {
            // what lies under it now (a kept tile holds only the map's own last drawing: nothing under there)
            _mapVerifyUnder.resize((size_t)R.w * R.h);
            for (int yy = 0; yy < R.h; yy++)
            {
                const uint32_t *row = (const uint32_t *)((const uint8_t *)ScreenSurface->pixels + (size_t)(R.y + yy) * ScreenSurface->pitch) + R.x;
                for (int xx = 0; xx < R.w; xx++)
                    _mapVerifyUnder[(size_t)yy * R.w + xx] =
                        _rg.Keep((size_t)((R.y + yy) / SCR_TILE_H) * _scrTilesX + (R.x + xx) / SCR_TILE_W) ? 0 : row[xx];
            }
            _mapVerifyOver = true;
        }
#endif
    }
    const std::vector<uint8_t> &pass = _rgWinPass[kMapProbe];
    _rg.ForEachCopyBack([this, &R, over, &pass](int x, int y, int w, int h) {
        uint8_t *dst = (uint8_t *)ScreenSurface->pixels;
        for (int sx = x; sx < x + w; )
        {
            // per tile: copied back, or composed over what was drawn under it there
            const int ex = std::min(x + w, (sx / SCR_TILE_W + 1) * SCR_TILE_W);
            const bool compose = over && _rg.BeforeTile((size_t)(y / SCR_TILE_H) * _scrTilesX + sx / SCR_TILE_W);
            for (int yy = y; yy < y + h; yy++)
            {
                const size_t o = (size_t)(yy - R.y) * R.w + (sx - R.x);
                uint32_t *d = (uint32_t *)(dst + (size_t)yy * ScreenSurface->pitch) + sx;
                if ( compose )
                    UiRegion::ComposeOver(d, &_rgSnap[o], &pass[o], ex - sx);
                else
                    memcpy(d, &_rgSnap[o], (size_t)(ex - sx) * 4);
            }
            sx = ex;
        }
        MarkScreen(x, y, w, h);
    });
    if ( TextSurface )
        RgTextPutBack(_rgTextRects, _rgTextSnap);   // and its text, as drawn
    return 0;
}

// The map's text rects back into the text layer (cleared at frame start) from a copy taken right after
// the drawing (RgTextKeep), and counted as drawn now: uploaded, cleared next frame, under the text cover
// of later tiles and seen by later windows' text-under test (as WinSlot does for a window's text).
bool GFXEngine::RgTextPutBack(const std::vector<SDL_Rect> &rects, const std::vector<uint32_t> &px)
{
    const UiRegion::Rect &TR = _rgTextR;
    if ( !TextSurface || rects.empty() || px.size() != (size_t)TR.w * TR.h )
        return false;
    uint8_t *dst = (uint8_t *)TextSurface->pixels;
    for (const SDL_Rect &q : rects)
    {
        for (int yy = q.y; yy < q.y + q.h; yy++)
            memcpy(dst + (size_t)yy * TextSurface->pitch + (size_t)q.x * 4, &px[(size_t)(yy - TR.y) * TR.w + (q.x - TR.x)], (size_t)q.w * 4);
        RectListAdd(_textDirtyCur, q);
        if ( _textRectsFrame.size() < 4096 )
            _textRectsFrame.push_back(q);
        if ( TextCoverOn() )
            _textDrawn.Add(TextCover::Rect(q.x, q.y, q.w, q.h));
    }
    return true;
}

// Copy the given text rects (all inside _rgTextR) out of the text layer; false = no memory.
bool GFXEngine::RgTextKeep(const std::vector<SDL_Rect> &rects, std::vector<uint32_t> &px)
{
    const UiRegion::Rect &TR = _rgTextR;
    if ( rects.empty() )
        return true;
    if ( !TextSurface || !RegionBuf(px, (size_t)TR.w * TR.h) )
        return false;
    const uint8_t *src = (const uint8_t *)TextSurface->pixels;
    for (const SDL_Rect &q : rects)
        for (int yy = q.y; yy < q.y + q.h; yy++)
            memcpy(&px[(size_t)(yy - TR.y) * TR.w + (q.x - TR.x)], src + (size_t)yy * TextSurface->pitch + (size_t)q.x * 4, (size_t)q.w * 4);
    return true;
}

void GFXEngine::RegionFrameEnd()
{
    WinAbFrame();
    _rgFrame++;
    {
        const double now = RegionNowMs();
        if ( _frameEndLast > 0 )
        {
            _frameMsAvg = _frameMsAvg * 0.9 + std::min(200.0, now - _frameEndLast) * 0.1;
            // what each region did this frame, against how long the frame took (the pay-off of its probes)
            for (int i = 0; i <= kMapProbe; i++)
                _rgGate[i].FrameTime(_rgFrameKind[i], now - _frameEndLast);
        }
        for (int i = 0; i <= kMapProbe; i++)
            _rgFrameKind[i] = -1;
        _frameEndLast = now;
    }
    _rg.FrameEnd();
    for (int i = 0; i < kWinRegions && _winTrackersOn; i++)
    {
        _rgWin[i].FrameEnd();
        if ( _rgWinUnderRecent[i] > 0 )
            _rgWinUnderRecent[i]--;
        if ( ++_rgWinIdle[i] == 600 )   // ~10 s without that window: give its copies back
        {
            std::vector<uint32_t>().swap(_rgWinSnap[i]);
            std::vector<uint32_t>().swap(_rgWinTextSnap[i]);
            std::vector<uint8_t>().swap(_rgWinPass[i]);
            _rgWinComp[i] = false;
        }
    }
    _rgPlaced.clear();
    _textRectsFrame.clear();
    _winVerifyOver = false;
    _mapVerifyOver = false;
    if ( _rgWinUnderRecent[kMapProbe] > 0 )
        _rgWinUnderRecent[kMapProbe]--;
    if ( _rgFrame - _winProbeLast == 600 )   // ~10 s without a probe drawing: give its working copies back
    {
        std::vector<uint32_t>().swap(_winProbeSave);
        std::vector<uint32_t>().swap(_winProbeTextSave);
    }
    if ( ++_rgIdleFrames == 600 )   // ~10 s without the map: give the buffers back
    {
        std::vector<uint32_t>().swap(_rgSnap);
        std::vector<uint32_t>().swap(_rgA);
        std::vector<uint32_t>().swap(_rgTextSnap);
        std::vector<uint32_t>().swap(_rgTextA);
        std::vector<uint8_t>().swap(_rgWinPass[kMapProbe]);
        _rgWinComp[kMapProbe] = false;
    }
    _rgTextDrawing = 0;
    _vHashOn = false;
}

void GFXEngine::RegionLayerDone()
{
    if ( !_scrTiled || !_rg.On() || !_rg.Inside() || _rg.UnitsPath() )
        return;
    // the unit layer's text follows; the layer's own text rects so far
    _rgTextDrawing = _rgTextDrawing ? 2 : 0;
#ifdef UA_TEST_HOOKS
    _rgHashA = _vHash;
#endif
    _rgTextRectsA.clear();
    static int reuse = -1;
    if ( reuse < 0 ) { const char *v = getenv("UA_MAP_LAYER"); reuse = (v && v[0] == '0') ? 0 : 1; }
    if ( !reuse || _rg.Spilled() || _rg.TextSeen() || _rg.UnderNow() || _drawFail )
        return;   // the copy could not be reused (or a draw step failed): don't make it
    if ( TextSurface && !RgTextKeep(_rgTextRects, _rgTextA) )
        return;   // no memory for its text: the layer is not reused
    if ( TextSurface )
    {
        try { _rgTextRectsA = _rgTextRects; }
        catch ( const std::bad_alloc & ) { std::vector<SDL_Rect>().swap(_rgTextRectsA); return; }   // the layer is not reused
    }
    Screen();
    const UiRegion::Rect &R = _rg.R();
    if ( !RegionBuf(_rgA, (size_t)R.w * R.h) )
        return;   // no memory: the layer is not reused
    const uint8_t *src = (const uint8_t *)ScreenSurface->pixels;
    for (int y = 0; y < R.h; y++)
        memcpy(&_rgA[(size_t)y * R.w], src + (size_t)(R.y + y) * ScreenSurface->pitch + (size_t)R.x * 4, (size_t)R.w * 4);
    _rg.LayerDone();
}

void GFXEngine::RegionDrawn()
{
    if ( !_scrTiled || !_rg.On() || !_rg.Inside() )
        return;
    Screen();   // the map's queued fills are part of its drawing
    static int told = 0;
    if ( (_rg.Spilled() || _rg.TextSeen()) && told < 3 )
    {
        told++;
        printf("ui-region: map drew %s; drawn every frame while that lasts\n",
               _rg.Spilled() ? "outside its window" : "into the text layer");
    }
    const UiRegion::Rect &R = _rg.R();
    const uint8_t *src = (const uint8_t *)ScreenSurface->pixels;
    bool copied = !_drawFail;   // a failed draw step: not kept
    _rgTextDrawing = 0;
#ifdef UA_TEST_HOOKS
    _rgHashFull = _vHash;
    _vHashOn = false;
#endif
    // units' markers drawn under it lately (and no text under it now): its copy is made from probe drawings
    // (WinProbeBegin with kMapProbe), which also tell how it composes with them; not on a unit-layer drawing
    const int M = kMapProbe;
    const bool under = _rg.UnderNow();
    // (the map is drawn at its timed rate: it is probed only while something is under it, not "lately")
    _blendTrack = false;   // (the drawing's blended tiles stay in _blendTiles for the probes)
    bool probe = WinOverOn() && _winCacheOn && copied && under && !_rg.Spilled() && !_rg.TextSeen() && !_rg.UnitsPath() &&
                 !_winTextUnder[M] && RgMayProbe(M, _rgMapTimerOnly);
    // the probe mask (1 byte a pixel) must fit the copies' budget as well
    if ( probe && ((size_t)R.w * R.h + (size_t)_rgTextR.w * _rgTextR.h) * 4 * 2 + (size_t)R.w * R.h + RgWindowsResident() > kRegionBudget )
        probe = false;
    if ( probe && !RegionBuf(_winProbeSave, (size_t)R.w * R.h) )
        probe = false;
    if ( _rg.Spilled() || _rg.TextSeen() || (under && !probe) )
        ;   // drawn again next frame anyway (Slot): no snapshot
    else if ( copied && TextSurface && !RgTextKeep(_rgTextRects, _rgTextSnap) )
        copied = false;   // no memory for its text: not reused
    // (with something under it: the copy is this drawing, its tiles with something under them replaced from the probe
    // drawing over an empty rect: WinProbeEnd)
    else if ( _rg.UnitsPath() && _rgSnap.size() == (size_t)R.w * R.h && !under )
        _rg.ForEachSnapUpdate([this, &R, src](int x, int y, int w, int h) {
            for (int yy = y; yy < y + h; yy++)
                memcpy(&_rgSnap[(size_t)(yy - R.y) * R.w + (x - R.x)], src + (size_t)yy * ScreenSurface->pitch + (size_t)x * 4, (size_t)w * 4);
        });
    else if ( !RegionBuf(_rgSnap, (size_t)R.w * R.h) )
        copied = false;   // no memory: not reused (Drawn would otherwise mark it valid without a copy)
    else
    {
        for (int y = 0; y < R.h; y++)
            memcpy(&_rgSnap[(size_t)y * R.w], src + (size_t)(R.y + y) * ScreenSurface->pitch + (size_t)R.x * 4, (size_t)R.w * 4);
    }
    const double nowD = RegionNowMs();
    _rgDrawMs += nowD - _rgDrawT0;
    if ( probe && copied )
    {
        // the frame's own picture of the rect, put back after each probe drawing
        for (int y = 0; y < R.h; y++)
            memcpy(&_winProbeSave[(size_t)y * R.w], src + (size_t)(R.y + y) * ScreenSurface->pitch + (size_t)R.x * 4, (size_t)R.w * 4);
        _winProbePending[M] = (under ? 1 : 0) | 2;
        _rgWinProbeAt[M] = _rgFrame;
        _winProbeDefer[M] = true;
        _winProbeOk[M] = true;
        _winProbeUnder[M] = under;
        return;   // _rg.Drawn after the probes (WinProbeBegin)
    }
    _rg.Drawn(nowD, copied);
}


// Retained in-mission windows (gfx.h WinSlot): the map's tracker in key-only mode, one per window.
bool GFXEngine::RgAnyHeld() const
{
    if ( _rg.AnyHeld() )
        return true;
    for (int i = 0; i < kWinRegions && _winTrackersOn; i++)
        if ( _rgWin[i].AnyHeld() )
            return true;
    return false;
}

bool GFXEngine::RgHeld(size_t t) const
{
    if ( _rg.Held(t) )
        return true;
    for (int i = 0; i < kWinRegions && _winTrackersOn; i++)
        if ( _rgWin[i].Held(t) )
            return true;
    return false;
}

bool GFXEngine::RgSkipUpload(size_t t)
{
    if ( _rg.AnyHeld() && _rg.SkipUpload(t) )
        return true;
    for (int i = 0; i < kWinRegions && _winTrackersOn; i++)
        if ( _rgWin[i].AnyHeld() && _rgWin[i].SkipUpload(t) )
            return true;
    return false;
}

bool GFXEngine::RgPlacedOverlap(const UiRegion::Rect &r) const
{
    for (const UiRegion::Rect &q : _rgPlaced)
        if ( q.x < r.x + r.w && r.x < q.x + q.w && q.y < r.y + r.h && r.y < q.y + q.h )
            return true;
    return false;
}

void GFXEngine::WinClearTiles(int id)
{
    _rgWin[id].ForEachHeld([this](int x, int y, int w, int h) { ClearRetainedTile(x, y, w, h); });
    _rgWin[id].DropHeld();
}

void GFXEngine::WinStatsLine(double now)
{
    // UA_WIN_STATS=1 (measurements): one line every 5 s.
    static int on = -1;
    static double last = 0;
    if ( on < 0 ) { const char *v = getenv("UA_WIN_STATS"); on = (v && v[0] == '1') ? 1 : 0; last = now; }
    if ( !on || now - last < 5000.0 )
        return;
    last = now;
    std::string out = "ui-window:";
    for (int i = 0; i < kWinRegions; i++)
    {
        const UiRegion::Tracker::Stats &st = _rgWin[i].GetStats();
        if ( st.fresh || st.replay )
            out += " [" + std::to_string(i) + "] drawn " + std::to_string(st.fresh) + " reused " + std::to_string(st.replay) +
                   " (over an underlay " + std::to_string(_rgWinOver[i]) + ", probe drawings " + std::to_string(_rgWinProbeDraws[i]) + ")" +
                   " tiles copied " + std::to_string(st.copied) + " uploads skipped " + std::to_string(st.keptSkips) +
                   " (redrawn: new key " + std::to_string(_rgWinWhy[i][0]) + ", text under " + std::to_string(_rgWinWhy[i][1]) +
                   ", own text outside " + std::to_string(_rgWinWhy[i][2]) + ", drawn under " + std::to_string(_rgWinWhy[i][3]) +
                   ", drew outside " + std::to_string(_rgWinWhy[i][4]) + ", other " + std::to_string(_rgWinWhy[i][5]) + ")";
        if ( _rgWinWhy[i][3] )
        {
            const UiRegion::Rect &u = _rgWinUnderBox[i], &w = _rgWin[i].R();
            out += " (window " + std::to_string(w.x) + "," + std::to_string(w.y) + " " + std::to_string(w.w) + "x" + std::to_string(w.h) +
                   ", last drawn under it: box " + std::to_string(u.x) + "," + std::to_string(u.y) + " " + std::to_string(u.w) + "x" + std::to_string(u.h) + ")";
        }
    }
    if ( _winVerify )
        out += " | verify: " + std::to_string(_winVerifyChecked) + " reused drawings checked, " + std::to_string(_winVerifyBad) + " differ" +
               (_winVerifySkipped ? " (" + std::to_string(_winVerifySkipped) + " not compared: the fresh drawing had a failed step)" : "");
    printf("%s\n", out.c_str());
}

// Measurement aid: UA_WIN_AB=<s> turns the window reuse on and off every <s> seconds within one
// run and prints the frame rate of each state every 10 s, so a busy machine's load changes fall on
// both alike. Inert unless set (and only with the tiled path and the reuse not turned off).
void GFXEngine::WinAbFrame()
{
    if ( _winAbPeriod < 0.0 )
    {
        const char *v = getenv("UA_WIN_AB");
        _winAbPeriod = v ? std::max(0.0, atof(v)) : 0.0;
    }
    const double period = _winAbPeriod;
    if ( period <= 0.0 || !_scrTiled )
        return;
    static bool init = false, on = true;
    static double phase0 = 0, last = 0, lastPrint = 0, t[2] = {0, 0};
    static long n[2] = {0, 0}, nTotal[2] = {0, 0};
    static double tTotal[2] = {0, 0}, d2[2][4] = {{0}}, d2Total[2][4] = {{0}};
    const double now = RegionNowMs();
    if ( !init ) { init = true; phase0 = last = lastPrint = now; on = _winCacheOn; }
    // only mission frames (menus and loading do not count), not the first 0.1 s of a state (its
    // first redraws), and no single frame over 100 ms (a hitch would land on one state only)
    const bool count = _winAbMission && now - phase0 >= 100.0 && now - last < 100.0;
    _winAbMission = false;
    if ( count )
    {
        t[on] += now - last;
        n[on]++;
        for (int k = 0; k < 3; k++)
            d2[on][k] += _winAb2D[k] * 1000.0 / SDL_GetPerformanceFrequency();
        d2[on][3] += _winAbBytes / 1048576.0;
    }
    _winAb2D[0] = _winAb2D[1] = _winAb2D[2] = 0;
    _winAbBytes = 0;
    last = now;
    if ( now - phase0 >= period * 1000.0 )
    {
        on = !on;
        _winCacheOn = on;
        phase0 = now;
    }
    if ( now - lastPrint >= 10000.0 )
    {
        for (int k = 0; k < 2; k++)
        {
            nTotal[k] += n[k];
            tTotal[k] += t[k];
            for (int j = 0; j < 4; j++) { d2Total[k][j] += d2[k][j]; d2[k][j] = 0; }
        }
        const double a1 = nTotal[1] ? 1.0 / nTotal[1] : 0.0, a0 = nTotal[0] ? 1.0 / nTotal[0] : 0.0;
        printf("win-ab: reuse on %.1f fps (%ld frames), off %.1f fps (%ld frames); run so far on %.1f, off %.1f; "
               "per frame on: drawing %.3f ms, upload %.3f ms, clear %.3f ms, %.2f MB sent; off: drawing %.3f ms, upload %.3f ms, clear %.3f ms, %.2f MB sent\n",
               t[1] > 0 ? n[1] * 1000.0 / t[1] : 0.0, n[1], t[0] > 0 ? n[0] * 1000.0 / t[0] : 0.0, n[0],
               tTotal[1] > 0 ? nTotal[1] * 1000.0 / tTotal[1] : 0.0, tTotal[0] > 0 ? nTotal[0] * 1000.0 / tTotal[0] : 0.0,
               d2Total[1][0] * a1, d2Total[1][1] * a1, d2Total[1][2] * a1, d2Total[1][3] * a1,
               d2Total[0][0] * a0, d2Total[0][1] * a0, d2Total[0][2] * a0, d2Total[0][3] * a0);
        n[0] = n[1] = 0;
        t[0] = t[1] = 0;
        lastPrint = now;
    }
}

// Test aid (test builds only): UA_UI_DRAW_FAIL=glyph:<n>|sheet:<n> makes the next n glyph renders /
// hi-density sheet lookups fail, as a transient memory shortage would.
bool GFXEngine::DrawFailAid(int kind)
{
#ifdef UA_TEST_HOOKS
    int *left = _drawFailLeft;
    static bool init = false;
    if ( !init )
    {
        init = true;
        if ( const char *v = getenv("UA_UI_DRAW_FAIL") )
        {
            if ( !strncmp(v, "glyph:", 6) ) left[DRAWFAIL_GLYPH] = atoi(v + 6);
            if ( !strncmp(v, "sheet:", 6) ) left[DRAWFAIL_SHEET] = atoi(v + 6);
        }
    }
    if ( kind < 0 || kind > 1 || left[kind] <= 0 )
        return false;
    left[kind]--;
    printf("ui: %s render failed (test aid, %d more)\n", kind == DRAWFAIL_GLYPH ? "glyph" : "sheet", left[kind]);
    return true;
#else
    (void)kind;
    return false;
#endif
}

bool GFXEngine::WinSlot(int id, int lx, int ly, int lw, int lh, uint64_t key)
{
    if ( !WinEligible() || id < 0 || id >= kWinRegions )
        return true;
    Screen();   // any queued tile fills land first
    const int n = _uiScale;
    int x0 = std::max(0, lx * n), y0 = std::max(0, ly * n);
    int x1 = std::min(ScreenSurface->w, (lx + lw) * n), y1 = std::min(ScreenSurface->h, (ly + lh) * n);
    UiRegion::Rect r(x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0));
    UiRegion::Tracker &tr = _rgWin[id];
    const double now = RegionNowMs();
    WinStatsLine(now);
    // over the memory cap, or over a region already placed this frame: no slot this frame
    // (drawn as before; the tracker drops what it holds)
    // one budget for every saved copy: the other windows' bitmap and text copies, this window's text copy
    // and the map's two copies
    size_t others = (_rgSnap.capacity() + _rgA.capacity() + _rgTextSnap.capacity() + _rgTextA.capacity() + _rgWinTextSnap[id].capacity()) * 4;
    for (int i = 0; i < kWinRegions; i++)
        if ( i != id )
            others += (_rgWinSnap[i].capacity() + _rgWinTextSnap[i].capacity()) * 4 + _rgWinPass[i].capacity();
    // its probe mask (one byte a pixel of its rect, made only after something was drawn under it) counted as if made
    others += std::max(_rgWinPass[id].capacity(), (size_t)r.w * r.h) + _rgWinPass[kMapProbe].capacity() +
              (_winProbeSave.capacity() + _winProbeTextSave.capacity()) * 4;
    if ( r.Empty() || others + (size_t)r.w * r.h * 4 > kRegionBudget || RgPlacedOverlap(r) )
    {
        if ( !r.Empty() && others + (size_t)r.w * r.h * 4 > kRegionBudget )
            std::vector<uint32_t>().swap(_rgWinSnap[id]);
        return true;
    }
    if ( _rgWinIdle[id] > 1 )
    {
        // back after a frame or more without a slot: its tracker did not see this frame's
        // earlier writes, so this frame is drawn as before and the next one may reuse
        _rgWinIdle[id] = 0;
        return true;
    }
    _rgPlaced.push_back(r);
    _rgWinIdle[id] = 0;
    const Common::Point drw = System::GetResolution();
    const int geo[] = {n, ScreenSurface->w, ScreenSurface->h, drw.x, drw.y, _resolution.x, _resolution.y,
                       TextSurface ? TextSurface->w : 0, TextSurface ? TextSurface->h : 0};
    key = UiRegion::Fnv(key, geo, sizeof(geo));
    key = UiRegion::FnvV(key, _uiArtGen);
    const UiRegion::Rect T = TextSurface ? WinTextRect(lx, ly, lw, lh) : UiRegion::Rect();
    // text drawn under the window this frame: the window would have to clear the glyphs under
    // its tiles, which a reused drawing does not do; drawn as before (Slot: under) instead. "Under" = its own
    // text rect and every text pixel the text cover maps into its bitmap rect (TextCover::CoveredText, ties
    // included: the same mapping as a fresh drawing's cover)
    bool textUnder = false;
    if ( TextSurface )
    {
        const UiRegion::Rect U = UnderTextRect(r, T);
        for (const SDL_Rect &q : _textRectsFrame)
            if ( q.x < U.x + U.w && U.x < q.x + q.w && q.y < U.y + U.h && U.y < q.y + q.h )
            {
                tr.NoteBefore(r.x, r.y, r.w, r.h);   // counts as drawn under the slot's rect
                textUnder = true;
                break;
            }
    }
    const bool spilled = tr.Spilled();
    if ( tr.Valid() && _rgWinSnap[id].size() != (size_t)tr.R().w * tr.R().h )
        tr.Invalidate();   // (never: a valid drawing has its copy) drawn anew rather than copied from nothing
    if ( TextSurface && tr.Valid() && !TextPutReserve(_rgWinTextRects[id].size()) )
        tr.Invalidate();   // no room to put its text back: drawn instead
    // something drawn under it: reused anyway where its saved drawing composes with that exactly
    const bool overOn = WinOverOn();
    const bool compBefore = _rgWinComp[id];
    const UiRegion::Tracker::Action act = tr.SlotOver(r, key, now, [&](const UiRegion::Rect &rr) {
        return overOn && !textUnder && WinUnderComposable(id, rr);
    });
    _winTextUnder[id] = textUnder;
    if ( tr.UnderNow() && !textUnder && overOn )
        _rgWinUnderRecent[id] = 600;   // drawings of the next ~10 s may be probed (WinDrawn)
    const bool keyChanged = key != _rgWinLastKey[id];
    _rgWinLastKey[id] = key;
    _rgGate[id].KeySeen(keyChanged);
    (void)compBefore;
    _rgGate[id].Outcome(act == UiRegion::Tracker::DRAW, _rgFrame);   // a probed copy reused, or replaced (its pay-off counted)
    _rgFrameKind[id] = act == UiRegion::Tracker::DRAW ? UiRegion::ProbeGate::FRAME_DRAWN : UiRegion::ProbeGate::FRAME_REUSED;
    // consecutive slots with a new key (a window that changes all the time: WinDrawn)
    _rgWinFreshRun[id] = keyChanged ? _rgWinFreshRun[id] + 1 : 0;
    if ( act == UiRegion::Tracker::DRAW )
    {
        _drawFail = false;   // this drawing's steps (WinDrawn)
        BlendTrackStart();
        _rgWinWhy[id][keyChanged ? 0 : textUnder ? 1 : _rgWinTextSpill[id] ? 2 : tr.UnderNow() ? 3 : spilled ? 4 : 5]++;
        if ( tr.UnderNow() )
            _rgWinUnderBox[id] = tr.BeforeBox();
        WinClearTiles(id);   // the old drawing, wherever it was
        _rgWinComp[id] = false;
        _probeClip[id] = _clip;
        _probePen[id] = _field_4;
        _winDrawing = id;
        _rgWinTextR[id] = T;
        _rgWinTextRects[id].clear();
        _rgWinTextSpill[id] = false;
        return true;
    }
    const UiRegion::Rect &R = tr.R();
    std::vector<uint32_t> &snap = _rgWinSnap[id];
    if ( snap.size() != (size_t)R.w * R.h )
    {
        tr.Invalidate();   // (cannot happen: a valid drawing always has its copy)
        return true;
    }
    const bool over = tr.UnderNow();   // reused over something drawn under it (composable tiles only: SlotOver)
#ifdef UA_TEST_HOOKS
    _winVerifyOver = false;
#endif
    if ( over )
    {
        _rgWinOver[id]++;
#ifdef UA_TEST_HOOKS
        if ( _winVerify )
        {
            // what lies under it now (a kept tile holds only the window's own last drawing: nothing under there)
            _winVerifyUnder.resize((size_t)R.w * R.h);
            for (int yy = 0; yy < R.h; yy++)
            {
                const uint32_t *row = (const uint32_t *)((const uint8_t *)ScreenSurface->pixels + (size_t)(R.y + yy) * ScreenSurface->pitch) + R.x;
                for (int xx = 0; xx < R.w; xx++)
                    _winVerifyUnder[(size_t)yy * R.w + xx] =
                        tr.Keep((size_t)((R.y + yy) / SCR_TILE_H) * _scrTilesX + (R.x + xx) / SCR_TILE_W) ? 0 : row[xx];
            }
            _winVerifyOver = true;
        }
#endif
    }
    const std::vector<uint8_t> &pass = _rgWinPass[id];
    tr.ForEachCopyBack([this, &R, &snap, &tr, over, &pass](int x, int y, int w, int h) {
        // per tile: a part of the saved drawing that is all empty is not copied (and so not marked and sent):
        // those pixels are empty already (a tile that is not kept was cleared at frame start, and nothing was
        // drawn under the window there this frame); a tile something was drawn under gets the drawing composed
        // over it (set pixels copied, let-through pixels kept)
        uint8_t *dst = (uint8_t *)ScreenSurface->pixels;
        for (int sx = x; sx < x + w; )
        {
            const int ex = std::min(x + w, (sx / SCR_TILE_W + 1) * SCR_TILE_W);
            if ( over && tr.BeforeTile((size_t)(y / SCR_TILE_H) * _scrTilesX + sx / SCR_TILE_W) )
            {
                MarkScreen(sx, y, ex - sx, h);
                for (int yy = y; yy < y + h; yy++)
                {
                    const size_t o = (size_t)(yy - R.y) * R.w + (sx - R.x);
                    UiRegion::ComposeOver((uint32_t *)(dst + (size_t)yy * ScreenSurface->pitch) + sx, &snap[o], &pass[o], ex - sx);
                }
                sx = ex;
                continue;
            }
            bool any = false;
            for (int yy = y; yy < y + h && !any; yy++)
            {
                const uint32_t *row = &snap[(size_t)(yy - R.y) * R.w + (sx - R.x)];
                for (int i = 0; i < ex - sx; i++)
                    if ( row[i] ) { any = true; break; }
            }
            if ( any )
            {
                MarkScreen(sx, y, ex - sx, h);   // before the write, as every writer does
                for (int yy = y; yy < y + h; yy++)
                    memcpy(dst + (size_t)yy * ScreenSurface->pitch + (size_t)sx * 4,
                           &snap[(size_t)(yy - R.y) * R.w + (sx - R.x)], (size_t)(ex - sx) * 4);
            }
            sx = ex;
        }
    });
    if ( TextSurface && !_rgWinTextRects[id].empty() )
    {
        // the window's text back into the text layer (cleared at frame start), as drawn
        const UiRegion::Rect &TR = _rgWinTextR[id];
        const std::vector<uint32_t> &ts = _rgWinTextSnap[id];
        uint8_t *dst = (uint8_t *)TextSurface->pixels;
        for (const SDL_Rect &q : _rgWinTextRects[id])
        {
            for (int yy = q.y; yy < q.y + q.h; yy++)
                memcpy(dst + (size_t)yy * TextSurface->pitch + (size_t)q.x * 4,
                       &ts[(size_t)(yy - TR.y) * TR.w + (q.x - TR.x)], (size_t)q.w * 4);
            RectListAdd(_textDirtyCur, q);
            if ( _textRectsFrame.size() < 4096 )
                _textRectsFrame.push_back(q);   // text drawn this frame, as if drawn now (later windows' text-under test)
            if ( TextCoverOn() )
                _textDrawn.Add(TextCover::Rect(q.x, q.y, q.w, q.h));   // later tiles still clear these glyphs
        }
    }
    return false;
}

bool GFXEngine::TextPutReserve(size_t n)
{
    try
    {
        _textRectsFrame.reserve(std::min((size_t)4096, _textRectsFrame.size() + n));
        _textDirtyCur.reserve(_textDirtyCur.size() + n + 1);
        _textDrawn.Reserve(n);
        return true;
    }
    catch ( const std::bad_alloc & )
    {
        return false;
    }
}

size_t GFXEngine::RgWindowsResident() const
{
    size_t b = (_winProbeSave.capacity() + _winProbeTextSave.capacity()) * 4;
    for (int i = 0; i < kWinRegions; i++)
        b += (_rgWinSnap[i].capacity() + _rgWinTextSnap[i].capacity()) * 4 + _rgWinPass[i].capacity();
    return b;
}

UiRegion::Rect GFXEngine::UnderTextRect(const UiRegion::Rect &r, const UiRegion::Rect &T) const
{
    if ( !TextSurface || !ScreenSurface )
        return T;
    const TextCover::Rect c = TextCover::CoveredText(TextCover::Rect(r.x, r.y, r.w, r.h), TextSurface->w, TextSurface->h,
                                                     ScreenSurface->w, ScreenSurface->h);
    if ( c.Empty() )
        return T;
    if ( T.Empty() )
        return UiRegion::Rect(c.x, c.y, c.w, c.h);
    const int x0 = std::min(T.x, c.x), y0 = std::min(T.y, c.y);
    const int x1 = std::max(T.x + T.w, c.x + c.w), y1 = std::max(T.y + T.h, c.y + c.h);
    return UiRegion::Rect(x0, y0, x1 - x0, y1 - y0);
}

// A window's rect (logical) in text-layer pixels, edges mapped as DrawTextEntry maps them.
UiRegion::Rect GFXEngine::WinTextRect(int lx, int ly, int lw, int lh) const
{
    const double sx = (double)TextSurface->w / (double)_resolution.x, sy = (double)TextSurface->h / (double)_resolution.y;
    int x0 = (int)(lx * sx + 0.5), y0 = (int)(ly * sy + 0.5);
    int x1 = (int)((lx + lw) * sx + 0.5), y1 = (int)((ly + lh) * sy + 0.5);
    x0 = std::max(0, x0); y0 = std::max(0, y0);
    x1 = std::min(TextSurface->w, x1); y1 = std::min(TextSurface->h, y1);
    return UiRegion::Rect(x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0));
}

void GFXEngine::WinDrawn(int id)
{
    if ( id < 0 || id >= kWinRegions || !_scrTiled )
        return;
    UiRegion::Tracker &tr = _rgWin[id];
    if ( _winDrawing == id )
        _winDrawing = -1;
    if ( !tr.On() || !tr.Inside() )
        return;
    Screen();   // the window's queued fills are part of its drawing
    if ( _rgWinTextSpill[id] )
        tr.OnText();   // text outside the window: drawn every frame while that lasts
    // A window that changed on every one of its last slots (a busy list in a battle) skips the
    // copies (the next frame draws it anyway); the first frame it holds still takes them again.
    const bool busy = _rgWinFreshRun[id] >= 8;
    bool drop = busy;   // no copies: not reused, drawn again next frame
#ifdef UA_TEST_HOOKS
    // test aid UA_UI_OLDKEEP=1: keep such a drawing anyway (what this replaced, to reproduce it)
    static int oldKeep = -1;
    if ( oldKeep < 0 ) { const char *v = getenv("UA_UI_OLDKEEP"); oldKeep = (v && v[0] == '1') ? 1 : 0; }
    if ( oldKeep )
        _drawFail = false;
#endif
    if ( _drawFail )
    {
        // a draw step failed (a glyph, a blit, a sheet, the hi-res font): this drawing is incomplete and
        // must not be kept; the next frame draws it again (as the drawing-every-frame path would)
        drop = true;
        _rgWinDrawFails++;
        if ( _rgWinDrawFails <= 5 )
            printf("ui-window: window %d drawn with a failed step: not kept, drawn again next frame\n", id);
    }
    // something drawn under it lately (and no text under it now): its copy is made from probe drawings
    // (WinProbeBegin), which also tell how it composes with an underlay
    const bool under = tr.UnderNow();
    _blendTrack = false;   // (the drawing's blended tiles stay in _blendTiles for the probes)
    bool probe = WinOverOn() && !busy && !drop && !tr.Spilled() && !tr.TextSeen() && !_winTextUnder[id] && _rgWinUnderRecent[id] > 0 &&
                 RgMayProbe(id, false);
    const UiRegion::Rect &R0 = tr.R();
    if ( probe && !RegionBuf(_winProbeSave, (size_t)R0.w * R0.h) )
        probe = false;   // no memory: as before (nothing under: plain copy; under: no copy)
    if ( busy || tr.Spilled() || tr.TextSeen() || (under && !probe) )
        ;   // nothing of this drawing is reused: no copies
    else if ( TextSurface && !_rgWinTextRects[id].empty() )
    {
        const UiRegion::Rect &TR = _rgWinTextR[id];
        if ( !RegionBuf(_rgWinTextSnap[id], (size_t)TR.w * TR.h) )
            drop = true;   // no memory
        else
        {
            const uint8_t *src = (const uint8_t *)TextSurface->pixels;
            for (int y = 0; y < TR.h; y++)
                memcpy(&_rgWinTextSnap[id][(size_t)y * TR.w], src + (size_t)(TR.y + y) * TextSurface->pitch + (size_t)TR.x * 4, (size_t)TR.w * 4);
        }
    }
    const UiRegion::Rect &R = tr.R();
    std::vector<uint32_t> &snap = _rgWinSnap[id];
    if ( drop || tr.Spilled() || tr.TextSeen() || (under && !probe) )
        ;   // drawn again next frame anyway (Slot): no copy
    // (with something under it: this drawing, its tiles with something under them replaced from the probe drawing over
    // an empty rect: WinProbeEnd)
    else if ( !RegionBuf(snap, (size_t)R.w * R.h) )
        drop = true;   // no memory
    else
    {
        const uint8_t *src = (const uint8_t *)ScreenSurface->pixels;
        for (int y = 0; y < R.h; y++)
            memcpy(&snap[(size_t)y * R.w], src + (size_t)(R.y + y) * ScreenSurface->pitch + (size_t)R.x * 4, (size_t)R.w * 4);
    }
    if ( probe && !drop )
    {
        // the frame's own picture of the rect, put back after each probe drawing
        const uint8_t *src = (const uint8_t *)ScreenSurface->pixels;
        for (int y = 0; y < R.h; y++)
            memcpy(&_winProbeSave[(size_t)y * R.w], src + (size_t)(R.y + y) * ScreenSurface->pitch + (size_t)R.x * 4, (size_t)R.w * 4);
        _winProbePending[id] = (under ? 1 : 0) | 2;
        _rgWinProbeAt[id] = _rgFrame;
        _winProbeDefer[id] = true;
        _winProbeOk[id] = true;
        _winProbeUnder[id] = under;
        return;   // tr.Drawn after the probes (WinProbeBegin)
    }
    tr.Drawn(RegionNowMs(), !drop);
}

// UA_MAP_STATS / UA_WIN_STATS: tiles of a probed copy that blend with an underlay (never reused over one)
int GFXEngine::RgBlendTiles(int id) const
{
    if ( !_rgWinComp[id] )
        return 0;
    const UiRegion::Rect &r = PTr(id).R();
    int n = 0;
    for (int ty = r.y / SCR_TILE_H; ty <= (r.y + r.h - 1) / SCR_TILE_H && ty < _scrTilesY; ty++)
        for (int tx = r.x / SCR_TILE_W; tx <= (r.x + r.w - 1) / SCR_TILE_W && tx < _scrTilesX; tx++)
            if ( (size_t)(ty * _scrTilesX + tx) < _rgWinTileOk[id].size() && !_rgWinTileOk[id][(size_t)ty * _scrTilesX + tx] )
                n++;
    return n;
}

bool GFXEngine::WinOverWanted()
{
    if ( _winOverOn < 0 )
    {
        // UA_WIN_OVER=1: compose a reused window / map over something drawn under it (probe drawings). Off by
        // default: with anything under it a region is drawn every frame, as in 0.8.6, and none of the probe
        // machinery runs or allocates.
        const char *v = getenv("UA_WIN_OVER");
        _winOverOn = (v && v[0] == '1') ? 1 : 0;
    }
    return _winOverOn == 1;
}

bool GFXEngine::WinOverOn()
{
    // asked for, and the blend mask exists (no mask: a blended tile could not be told apart, so never compose)
    return WinOverWanted() && _scrTiled && _blendTiles.size() == (size_t)_scrTilesX * _scrTilesY && !_blendTiles.empty();
}

// Every tile of r something was drawn under this frame is one where the saved drawing only sets pixels or
// lets them through (ProbeClassify): the reuse composed over it equals a fresh drawing over it.
bool GFXEngine::WinUnderComposable(int id, const UiRegion::Rect &r) const
{
    const UiRegion::Tracker &tr = PTr(id);
    if ( !_rgWinComp[id] || !tr.Valid() || r != tr.R() || _rgWinPass[id].size() != (size_t)r.w * r.h ||
         _rgWinTileOk[id].size() != (size_t)_scrTilesX * _scrTilesY )
        return false;
    const int a0 = r.x / SCR_TILE_W, a1 = std::min(_scrTilesX - 1, (r.x + r.w - 1) / SCR_TILE_W);
    const int b0 = r.y / SCR_TILE_H, b1 = std::min(_scrTilesY - 1, (r.y + r.h - 1) / SCR_TILE_H);
    for (int ty = b0; ty <= b1; ty++)
        for (int tx = a0; tx <= a1; tx++)
        {
            const size_t t = (size_t)ty * _scrTilesX + tx;
            if ( tr.BeforeTile(t) && !_rgWinTileOk[id][t] )
                return false;
        }
    return true;
}

// The probe drawings of a window drawn this frame (WinDrawn): over an empty rect (its copy, when something
// was drawn under it this frame) and over the probe colour (how it composes). Marks, text records and the
// text layer are left as they were; the frame's own picture of the rect is put back after each.
bool GFXEngine::WinProbeBegin(int id)
{
    if ( id < 0 || id > kMapProbe || !_winProbeDefer[id] )
        return false;
    UiRegion::Tracker &tr = PTr(id);
    const UiRegion::Rect &R = tr.R();
    if ( !_winProbePending[id] || !_winProbeOk[id] )
    {
        // done: the copy is valid unless the drawing over an empty rect failed (it was the copy)
        const bool copied = _winProbeOk[id] || !_winProbeUnder[id];
        if ( !_winProbeOk[id] )
            _rgWinComp[id] = false;
        if ( _winProbeDirty )
        {
            // a probe sequence that ended early: the frame's own picture of the rect back
            uint8_t *dp = (uint8_t *)ScreenSurface->pixels;
            for (int y = 0; y < R.h; y++)
                memcpy(dp + (size_t)(R.y + y) * ScreenSurface->pitch + (size_t)R.x * 4, &_winProbeSave[(size_t)y * R.w], (size_t)R.w * 4);
            _winProbeDirty = false;
        }
        _rgGate[id].CopyInUse(_rgWinComp[id]);   // its reuses are counted (ProbeGate::Outcome)
        _winProbeDefer[id] = false;
        _winProbePending[id] = 0;
        tr.Drawn(RegionNowMs(), copied, _winProbeUnder[id] && copied);
        return false;
    }
    Screen();
    const int bit = (_winProbePending[id] & 1) ? 1 : 2;
    if ( TextSurface )
    {
        // the probe drawing renders its text into the text layer too: keep that layer's rect (and a margin:
        // the text cover of its tiles rounds to text pixels) as it is
        const UiRegion::Rect &W = PTextR(id);
        const int x0 = std::max(0, W.x - 2), y0 = std::max(0, W.y - 2);
        const int x1 = std::min(TextSurface->w, W.x + W.w + 2), y1 = std::min(TextSurface->h, W.y + W.h + 2);
        _winProbeT = UiRegion::Rect(x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0));
        const UiRegion::Rect &T = _winProbeT;
        if ( !RegionBuf(_winProbeTextSave, (size_t)T.w * T.h) )
        {
            _winProbeOk[id] = false;
            return WinProbeBegin(id);
        }
        const uint8_t *tp = (const uint8_t *)TextSurface->pixels;
        for (int y = 0; y < T.h; y++)
            memcpy(&_winProbeTextSave[(size_t)y * T.w], tp + (size_t)(T.y + y) * TextSurface->pitch + (size_t)T.x * 4, (size_t)T.w * 4);
    }
    uint8_t *px = (uint8_t *)ScreenSurface->pixels;
    for (int y = 0; y < R.h; y++)
    {
        uint32_t *row = (uint32_t *)(px + (size_t)(R.y + y) * ScreenSurface->pitch) + R.x;
        if ( bit == 1 )
            memset(row, 0, (size_t)R.w * 4);
        else
            std::fill(row, row + R.w, kWinProbe);
    }
    _winProbeDirty = true;   // the rect holds a probe colour / probe drawing until put back
    try { _verifyDrawnSave = _textDrawn; }
    catch ( const std::bad_alloc & )
    {
        _winProbeOk[id] = false;   // no memory for the cover list's copy: no probe (the finish puts the rect back)
        return WinProbeBegin(id);
    }
    _rgVerifyMute = true;
    _drawFail = false;
    _rgFrameKind[id] = UiRegion::ProbeGate::FRAME_PROBED;   // this frame's time counts against the probes
    _winProbeBit = bit;
    _winProbeLast = _rgFrame;
    _rgWinProbeDraws[id]++;
    _winProbeClipAfter = _clip;   // the state the real drawing left (given back after the probe)
    _winProbePenAfter = _field_4;
    _clip = _probeClip[id];       // the state the real drawing started from
    _field_4 = _probePen[id];
    return true;
}

void GFXEngine::WinProbeEnd(int id)
{
    if ( !_rgVerifyMute || id < 0 || id > kMapProbe )
        return;
    Screen();   // the probe drawing's fills
    _rgVerifyMute = false;
    _textDrawn = _verifyDrawnSave;
    _clip = _winProbeClipAfter;
    _field_4 = _winProbePenAfter;
    const int bit = _winProbeBit;
    UiRegion::Tracker &tr = PTr(id);
    const UiRegion::Rect &R = tr.R();
    uint8_t *px = (uint8_t *)ScreenSurface->pixels;
    std::vector<uint32_t> &snap = PSnap(id);
    if ( _drawFail )
    {
        _drawFail = false;
        _winProbeOk[id] = false;   // an incomplete drawing tells nothing
    }
    else if ( bit == 1 )
    {
        // only the tiles something was drawn under differ from this frame's own drawing (the others had nothing
        // under them): take the drawing over an empty rect there
        if ( snap.size() != (size_t)R.w * R.h )
            _winProbeOk[id] = false;
        else
            for (int ty = R.y / SCR_TILE_H; ty <= (R.y + R.h - 1) / SCR_TILE_H && ty < _scrTilesY; ty++)
                for (int tx = R.x / SCR_TILE_W; tx <= (R.x + R.w - 1) / SCR_TILE_W && tx < _scrTilesX; tx++)
                {
                    if ( !tr.BeforeTile((size_t)ty * _scrTilesX + tx) )
                        continue;
                    const int x0 = std::max(R.x, tx * SCR_TILE_W), x1 = std::min(R.x + R.w, (tx + 1) * SCR_TILE_W);
                    for (int y = std::max(R.y, ty * SCR_TILE_H); y < std::min(R.y + R.h, (ty + 1) * SCR_TILE_H); y++)
                        memcpy(&snap[(size_t)(y - R.y) * R.w + (x0 - R.x)], px + (size_t)y * ScreenSurface->pitch + (size_t)x0 * 4, (size_t)(x1 - x0) * 4);
                }
    }
    else if ( snap.size() == (size_t)R.w * R.h )
    {
        try
        {
            // straight from the surface; with something under it only around it (the tiles it touched and their
            // neighbours: the others are not composed until the next probe), else all of it
            const bool around = _winProbeUnder[id];
            const int X = _scrTilesX, Y = _scrTilesY;
            auto pick = [&](size_t t) {
                if ( !around )
                    return true;
                const int tx = (int)(t % X), ty = (int)(t / X);
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++)
                    {
                        const int x = tx + dx, y = ty + dy;
                        if ( x >= 0 && y >= 0 && x < X && y < Y && tr.BeforeTile((size_t)y * X + x) )
                            return true;
                    }
                return false;
            };
            const uint32_t *sx = (const uint32_t *)(px + (size_t)R.y * ScreenSurface->pitch) + R.x;
            UiRegion::ProbeClassifyTiles(R, snap.data(), (size_t)R.w, sx, (size_t)ScreenSurface->pitch / 4, kWinProbe, SCR_TILE_W, SCR_TILE_H,
                                         X, Y, _rgWinPass[id], _rgWinTileOk[id], pick,
                                         _blendTiles.size() == (size_t)X * Y ? _blendTiles.data() : nullptr);
            _rgWinComp[id] = true;
        }
        catch ( const std::bad_alloc & )
        {
            std::vector<uint8_t>().swap(_rgWinPass[id]);
            _rgWinComp[id] = false;   // no memory: not composed (nothing under: still reused as before)
            if ( _winProbeUnder[id] )
                _winProbeOk[id] = false;
        }
    }
    // the frame's own picture of the rect after the last probe (the next probe fills the rect itself), and the text
    // layer as it was
    _winProbePending[id] &= ~bit;
    if ( !_winProbePending[id] || !_winProbeOk[id] )
    {
        for (int y = 0; y < R.h; y++)
            memcpy(px + (size_t)(R.y + y) * ScreenSurface->pitch + (size_t)R.x * 4, &_winProbeSave[(size_t)y * R.w], (size_t)R.w * 4);
        _winProbeDirty = false;
    }
    if ( TextSurface && !_winProbeT.Empty() && _winProbeTextSave.size() == (size_t)_winProbeT.w * _winProbeT.h )
    {
        const UiRegion::Rect &T = _winProbeT;
        uint8_t *tp = (uint8_t *)TextSurface->pixels;
        for (int y = 0; y < T.h; y++)
            memcpy(tp + (size_t)(T.y + y) * TextSurface->pitch + (size_t)T.x * 4, &_winProbeTextSave[(size_t)y * T.w], (size_t)T.w * 4);
    }
}

void GFXEngine::WinVerifyBegin(int id)
{
    if ( !_winVerify || id < 0 || id >= kWinRegions || !_rgWin[id].Valid() )
        return;
    Screen();
    const UiRegion::Rect &R = _rgWin[id].R();
    _winVerifyBuf.resize((size_t)R.w * R.h);
    uint8_t *px = (uint8_t *)ScreenSurface->pixels;
#ifdef UA_TEST_HOOKS
    const bool over = _winVerifyOver && _winVerifyUnder.size() == (size_t)R.w * R.h;
#endif
    for (int y = 0; y < R.h; y++)
    {
        uint8_t *row = px + (size_t)(R.y + y) * ScreenSurface->pitch + (size_t)R.x * 4;
        memcpy(&_winVerifyBuf[(size_t)y * R.w], row, (size_t)R.w * 4);
#ifdef UA_TEST_HOOKS
        if ( over )
        {
            memcpy(row, &_winVerifyUnder[(size_t)y * R.w], (size_t)R.w * 4);   // the fresh drawing goes over what was under it
            continue;
        }
#endif
        memset(row, 0, (size_t)R.w * 4);   // nothing else is under a reused window (Slot)
    }
    if ( TextSurface )
    {
        const UiRegion::Rect &T = _rgWinTextR[id];
        _winVerifyTextBuf.resize((size_t)T.w * T.h);
        uint8_t *tp = (uint8_t *)TextSurface->pixels;
        for (int y = 0; y < T.h; y++)
        {
            uint8_t *row = tp + (size_t)(T.y + y) * TextSurface->pitch + (size_t)T.x * 4;
            memcpy(&_winVerifyTextBuf[(size_t)y * T.w], row, (size_t)T.w * 4);
            memset(row, 0, (size_t)T.w * 4);
        }
    }
#ifdef UA_TEST_HOOKS
    _verifyDrawnSave = _textDrawn;   // (the fresh drawing's text must not count for the text cover)
#endif
    _rgVerifyMute = true;
    _drawFail = false;   // a failed step in the fresh drawing makes it no reference (WinVerifyEnd)
}

void GFXEngine::WinVerifyEnd(int id)
{
    if ( !_rgVerifyMute )
        return;
    Screen();   // the fresh drawing's fills
    _rgVerifyMute = false;
#ifdef UA_TEST_HOOKS
    _textDrawn = _verifyDrawnSave;
#endif
    const UiRegion::Rect &R = _rgWin[id].R();
    uint8_t *px = (uint8_t *)ScreenSurface->pixels;
    long diff = 0;
    int fx = -1, fy = -1;
    for (int y = 0; y < R.h; y++)
    {
        uint8_t *row = px + (size_t)(R.y + y) * ScreenSurface->pitch + (size_t)R.x * 4;
        const uint32_t *old = &_winVerifyBuf[(size_t)y * R.w];
        if ( memcmp(row, old, (size_t)R.w * 4) )
            for (int x = 0; x < R.w; x++)
                if ( ((const uint32_t *)row)[x] != old[x] )
                {
                    if ( fx < 0 ) { fx = R.x + x; fy = R.y + y; }
                    diff++;
                }
        memcpy(row, old, (size_t)R.w * 4);   // the reused picture stays on screen
    }
    if ( TextSurface && _winVerifyTextBuf.size() == (size_t)_rgWinTextR[id].w * _rgWinTextR[id].h )
    {
        const UiRegion::Rect &T = _rgWinTextR[id];
        uint8_t *tp = (uint8_t *)TextSurface->pixels;
        for (int y = 0; y < T.h; y++)
        {
            uint8_t *row = tp + (size_t)(T.y + y) * TextSurface->pitch + (size_t)T.x * 4;
            const uint32_t *old = &_winVerifyTextBuf[(size_t)y * T.w];
            if ( memcmp(row, old, (size_t)T.w * 4) )
                for (int x = 0; x < T.w; x++)
                    if ( ((const uint32_t *)row)[x] != old[x] )
                    {
                        if ( fx < 0 ) { fx = -(T.x + x); fy = -(T.y + y); }   // negative: in the text layer
                        diff++;
                    }
            memcpy(row, old, (size_t)T.w * 4);
        }
    }
    if ( _drawFail )
    {
        // the fresh drawing itself had a failed step: it is no reference; not counted either way
        _drawFail = false;
        _winVerifySkipped++;
        return;
    }
    _winVerifyChecked++;
    if ( diff && ++_winVerifyBad <= 10 )
        printf("ui-window verify: window %d reused drawing differs from a fresh one in %ld px (first %d,%d)\n", id, diff, fx, fy);
}

#ifdef UA_TEST_HOOKS
bool GFXEngine::MapVerifyBegin()
{
    if ( !_winVerify || !_scrTiled || !_rg.On() || !_rg.Valid() || _rgVerifyMute )
        return false;
    Screen();
    const UiRegion::Rect &R = _rg.R();
    _mapVerifyBuf.resize((size_t)R.w * R.h);
    uint8_t *px = (uint8_t *)ScreenSurface->pixels;
    for (int y = 0; y < R.h; y++)
    {
        uint8_t *row = px + (size_t)(R.y + y) * ScreenSurface->pitch + (size_t)R.x * 4;
        memcpy(&_mapVerifyBuf[(size_t)y * R.w], row, (size_t)R.w * 4);
        if ( _mapVerifyOver && _mapVerifyUnder.size() == (size_t)R.w * R.h )
            memcpy(row, &_mapVerifyUnder[(size_t)y * R.w], (size_t)R.w * 4);   // the fresh drawing goes over what was under it
        else
            memset(row, 0, (size_t)R.w * 4);   // nothing else is under a reused map (Slot)
    }
    _mapVerifyT = UiRegion::Rect();
    if ( TextSurface )
    {
        // its text rect and a small margin (the text cover of its tiles rounds to text pixels)
        const int x0 = std::max(0, _rgTextR.x - 2), y0 = std::max(0, _rgTextR.y - 2);
        const int x1 = std::min(TextSurface->w, _rgTextR.x + _rgTextR.w + 2), y1 = std::min(TextSurface->h, _rgTextR.y + _rgTextR.h + 2);
        _mapVerifyT = UiRegion::Rect(x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0));
        const UiRegion::Rect &T = _mapVerifyT;
        _mapVerifyTextBuf.resize((size_t)T.w * T.h);
        uint8_t *tp = (uint8_t *)TextSurface->pixels;
        for (int y = 0; y < T.h; y++)
        {
            uint8_t *row = tp + (size_t)(T.y + y) * TextSurface->pitch + (size_t)T.x * 4;
            memcpy(&_mapVerifyTextBuf[(size_t)y * T.w], row, (size_t)T.w * 4);
            // the map's own text (no other text lies under a reused map); the margin keeps what it holds
            if ( T.y + y >= _rgTextR.y && T.y + y < _rgTextR.y + _rgTextR.h )
                memset(row + (size_t)(_rgTextR.x - T.x) * 4, 0, (size_t)_rgTextR.w * 4);
        }
    }
    _verifyDrawnSave = _textDrawn;
    _rgVerifyMute = true;
    _drawFail = false;
    _vHashOn = true;
    _vHash = UiRegion::kFnvSeed;
    return true;
}

void GFXEngine::MapVerifyEnd()
{
    if ( !_rgVerifyMute )
        return;
    Screen();   // the fresh drawing's fills
    _rgVerifyMute = false;
    _vHashOn = false;
    _textDrawn = _verifyDrawnSave;
    long diff = 0;
    int fx = -1, fy = -1;
    auto cmp = [&](SDL_Surface *s, const UiRegion::Rect &R, const std::vector<uint32_t> &old, bool text) {
        uint8_t *px = (uint8_t *)s->pixels;
        for (int y = 0; y < R.h; y++)
        {
            uint8_t *row = px + (size_t)(R.y + y) * s->pitch + (size_t)R.x * 4;
            const uint32_t *o = &old[(size_t)y * R.w];
            if ( memcmp(row, o, (size_t)R.w * 4) )
                for (int x = 0; x < R.w; x++)
                    if ( ((const uint32_t *)row)[x] != o[x] )
                    {
                        if ( fx < 0 ) { fx = text ? -(R.x + x) : R.x + x; fy = text ? -(R.y + y) : R.y + y; }
                        diff++;
                    }
            memcpy(row, o, (size_t)R.w * 4);   // the reused picture stays on screen
        }
    };
    cmp(ScreenSurface, _rg.R(), _mapVerifyBuf, false);
    if ( TextSurface && !_mapVerifyT.Empty() && _mapVerifyTextBuf.size() == (size_t)_mapVerifyT.w * _mapVerifyT.h )
        cmp(TextSurface, _mapVerifyT, _mapVerifyTextBuf, true);
    if ( _drawFail )
    {
        _drawFail = false;
        _mapVerifySkipped++;   // the fresh drawing had a failed step: no reference
    }
    else if ( _vHash != _rgHashFull )
        _mapVerifyMoved++;     // it draws something else now (units moved since the kept drawing): not compared
    else
    {
        _mapVerifyChecked++;
        if ( diff && ++_mapVerifyBad <= 10 )
            printf("ui-region verify: reused map differs from a fresh drawing in %ld px (first %d,%d; negative = text layer)\n", diff, fx, fy);
    }
    static double last = 0;
    const double now = RegionNowMs();
    if ( now - last > 5000.0 )
    {
        printf("ui-region verify: %lld reused map drawings checked against a fresh one, %lld differ (%lld not compared: units moved since; %lld: failed step)\n",
               _mapVerifyChecked, _mapVerifyBad, _mapVerifyMoved, _mapVerifySkipped);
        last = now;
    }
}

#else
bool GFXEngine::MapVerifyBegin() { return false; }   // (release builds: no map verifier)
void GFXEngine::MapVerifyEnd() {}
#endif

void GFXEngine::ScanScreenTiles(std::vector<uint8_t> &out)
{
    out.assign(_scrTilesX * _scrTilesY, 0);
    // Tile-major with early exit: a non-zero tile stops at its first non-zero row.
    SDL_Surface *s = ScreenSurface;
    const uint8_t *base = (const uint8_t *)s->pixels;
    for (int ty = 0; ty < _scrTilesY; ty++)
    {
        int y0 = ty * SCR_TILE_H, y1 = std::min(s->h, y0 + SCR_TILE_H);
        for (int tx = 0; tx < _scrTilesX; tx++)
        {
            int x0 = tx * SCR_TILE_W, n = std::min(s->w, x0 + SCR_TILE_W) - x0;
            uint32_t acc = 0;
            if ( n == SCR_TILE_W )
            {
                for (int y = y0; y < y1 && !acc; y++)
                {
                    const uint64_t *p = (const uint64_t *)(base + (size_t)y * s->pitch + x0 * 4);
                    uint64_t b0 = 0, b1 = 0, b2 = 0, b3 = 0;
                    for (int i = 0; i < SCR_TILE_W / 2; i += 4)
                    {
                        b0 |= p[i]; b1 |= p[i + 1]; b2 |= p[i + 2]; b3 |= p[i + 3];
                    }
                    acc = (b0 | b1 | b2 | b3) != 0;
                }
            }
            else
            {
                for (int y = y0; y < y1 && !acc; y++)
                {
                    const uint32_t *p = (const uint32_t *)(base + (size_t)y * s->pitch) + x0;
                    for (int i = 0; i < n; i++)
                        acc |= p[i];
                }
            }
            out[ty * _scrTilesX + tx] = acc ? 1 : 0;
        }
    }
}

void GFXEngine::TileBoxes(const std::vector<uint8_t> &mask, std::vector<SDL_Rect> &out)
{
    out.clear();
    const int W = _scrTilesX, H = _scrTilesY;
    static std::vector<uint8_t> seen;
    seen.assign(mask.size(), 0);
    for (int i = 0; i < W * H; i++)
    {
        if ( !mask[i] || seen[i] )
            continue;
        int x0 = W, y0 = H, x1 = -1, y1 = -1;
        _scrStack.clear();
        _scrStack.push_back(i);
        seen[i] = 1;
        while ( !_scrStack.empty() )
        {
            int j = _scrStack.back(); _scrStack.pop_back();
            int x = j % W, y = j / W;
            x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y);
            const int nb[4] = { x > 0 ? j - 1 : -1, x < W - 1 ? j + 1 : -1, y > 0 ? j - W : -1, y < H - 1 ? j + W : -1 };
            for (int k : nb)
                if ( k >= 0 && mask[k] && !seen[k] ) { seen[k] = 1; _scrStack.push_back(k); }
        }
        out.push_back(SDL_Rect{x0, y0, x1 - x0 + 1, y1 - y0 + 1});
    }
    // Merge overlapping boxes (a box may cover tiles of another group).
    for (bool merged = true; merged; )
    {
        merged = false;
        for (size_t a = 0; a < out.size() && !merged; a++)
            for (size_t b = a + 1; b < out.size(); b++)
            {
                SDL_Rect &A = out[a], &B = out[b];
                if ( A.x < B.x + B.w && B.x < A.x + A.w && A.y < B.y + B.h && B.y < A.y + A.h )
                {
                    int nx = std::min(A.x, B.x), ny = std::min(A.y, B.y);
                    A.w = std::max(A.x + A.w, B.x + B.w) - nx; A.h = std::max(A.y + A.h, B.y + B.h) - ny;
                    A.x = nx; A.y = ny;
                    out[b] = out.back(); out.pop_back();
                    merged = true;
                    break;
                }
            }
    }
}

void GFXEngine::ClearScreenSurface()
{
    if ( !_scrTiled )
    {
        SDL_FillRect(Screen(), NULL, SDL_MapRGBA(Screen()->format, 0, 0, 0, 0) );
        return;
    }
    // Only tiles that held something are non-zero; the rest are already clear.
    // Tiles of the retained region kept for the next frame stay as they are.
    const bool held = RgAnyHeld();
    for (int ty = 0; ty < _scrTilesY; ty++)
        for (int tx = 0; tx < _scrTilesX; )
        {
            const int i0 = ty * _scrTilesX + tx;
            if ( !_scrTileNow[i0] || (held && RgHeld(i0)) ) { tx++; continue; }
            int t0 = tx;
            while ( tx < _scrTilesX && _scrTileNow[ty * _scrTilesX + tx] && !(held && RgHeld(ty * _scrTilesX + tx)) )
                _scrTileNow[ty * _scrTilesX + tx++] = 0;
            // whole tiles whatever clip is installed (ui_region.h ClearPixels32)
            UiRegion::ClearPixels32((uint8_t *)ScreenSurface->pixels, ScreenSurface->pitch, ScreenSurface->w, ScreenSurface->h,
                                    t0 * SCR_TILE_W, ty * SCR_TILE_H, (tx - t0) * SCR_TILE_W, SCR_TILE_H);
        }
}

// ---------------------------------------------------------------------------
// Hi-res UI text layer
//
// WHY: the whole 2D UI (background art, tile fonts, icons, panels AND the
// classic TTF ScreenText) is software-rendered into ScreenSurface, which is
// _resolution (the LOGICAL mode, 640x480 by default - ENV/vid.def) big. That
// one surface is uploaded as a single texture and stretched over the drawable
// with GL_LINEAR, so on a 2K panel every UI pixel is blown up ~3x. The 3D world
// renders at the real drawable resolution, which is why HD world textures look
// sharp while the UI still looks like 1998.
//
// This layer fixes the TEXT half of that: ScreenText glyphs are rasterised at
// the drawable resolution into their own RGBA surface and composited as a
// second fullscreen quad straight after the screen quad (still BEFORE
// Gui::Root::HwCompose(), so hardware-composited widgets stay on top). Layout
// is untouched: all positioning still happens in logical pixels with the 1x
// font, only the glyph raster gains pixels.
//
// Upload cost is kept to the union of the rectangles that actually changed.
// ---------------------------------------------------------------------------
static inline bool RectEmpty(const SDL_Rect &r) { return r.w <= 0 || r.h <= 0; }

static SDL_Rect RectUnion(const SDL_Rect &a, const SDL_Rect &b)
{
    if (RectEmpty(a)) return b;
    if (RectEmpty(b)) return a;

    SDL_Rect o;
    o.x = Common::MIN(a.x, b.x);
    o.y = Common::MIN(a.y, b.y);
    o.w = Common::MAX(a.x + a.w, b.x + b.w) - o.x;
    o.h = Common::MAX(a.y + a.h, b.y + b.h) - o.y;
    return o;
}

// Text entries are horizontal bands scattered down the screen; one bounding box
// over all of them would clear and upload most of the surface every frame. Keep
// a short list instead, merging only rectangles that actually touch, and fall
// back to a single union once the list would grow unreasonable.
static const size_t TEXT_DIRTY_MAX = 24;

static bool RectTouches(const SDL_Rect &a, const SDL_Rect &b)
{
    return !(b.x > a.x + a.w || b.x + b.w < a.x ||
             b.y > a.y + a.h || b.y + b.h < a.y);
}

static void RectListAdd(std::vector<SDL_Rect> &list, const SDL_Rect &r)
{
    if ( RectEmpty(r) )
        return;

    SDL_Rect acc = r;

    for ( size_t i = 0; i < list.size(); )
    {
        if ( RectTouches(list[i], acc) )
        {
            acc = RectUnion(acc, list[i]);
            list[i] = list.back();
            list.pop_back();
            i = 0;                 // the merge may now touch an earlier entry
        }
        else
            i++;
    }

    list.push_back(acc);

    if ( list.size() > TEXT_DIRTY_MAX )
    {
        SDL_Rect all = list[0];
        for ( const SDL_Rect &e : list )
            all = RectUnion(all, e);
        list.clear();
        list.push_back(all);
    }
}

void GFXEngine::TextLayerDirty(const SDL_Rect &r)
{
    if ( _rgVerifyMute )
    {
        // a verify redraw: its pixels are compared and replaced (WinVerifyEnd / MapVerifyEnd); its text
        // still counts for the text cover of its own later tiles, as in the drawing it stands in for
        if ( TextCoverOn() )
            _textDrawn.Add(TextCover::Rect(r.x, r.y, r.w, r.h));
        return;
    }
    bool kept = false;
    if ( _rgTextDrawing && r.x >= _rgTextR.x && r.y >= _rgTextR.y && r.x + r.w <= _rgTextR.x + _rgTextR.w &&
         r.y + r.h <= _rgTextR.y + _rgTextR.h && _rgTextRects.size() < 512 )
    {
        try { _rgTextRects.push_back(r); kept = true; }   // the map's own text: kept with its drawing
        catch ( const std::bad_alloc & ) {}
    }
    if ( !kept )
        _rg.OnText();   // text of the map's drawing outside its window (or too many / no memory): no reuse (only counts while it draws)
    if ( _winDrawing >= 0 )
    {
        // a retained window's own text: kept with its drawing when it lies inside the window
        const UiRegion::Rect &T = _rgWinTextR[_winDrawing];
        if ( r.x < T.x || r.y < T.y || r.x + r.w > T.x + T.w || r.y + r.h > T.y + T.h )
            _rgWinTextSpill[_winDrawing] = true;
        try { _rgWinTextRects[_winDrawing].push_back(r); }
        catch ( const std::bad_alloc & ) { _rgWinTextSpill[_winDrawing] = true; }   // no memory: not reused (as drawn outside)
    }
    if ( _winCacheOn && _scrTiled && _textRectsFrame.size() < 4096 )
        _textRectsFrame.push_back(r);
    else if ( _textRectsFrame.size() >= 4096 )
        _textRectsFrame.back() = SDL_Rect{0, 0, 1 << 15, 1 << 15};   // too many: all of the layer counts as text
    RectListAdd(_textDirtyCur, r);
    if ( TextCoverOn() )
        _textDrawn.Add(TextCover::Rect(r.x, r.y, r.w, r.h));
}

bool GFXEngine::TextCoverOn()
{
    if ( _textCoverOn < 0 )
    {
        const char *v = getenv("UA_TEXT_COVER");
        _textCoverOn = (v && v[0] == '0') ? 0 : 1;
        const char *st = getenv("UA_TEXT_COVER_STATS");
        _textCoverStats = (st && st[0] == '1') ? 1 : 0;
    }
    return _textCoverOn && !_vrMode;
}

void GFXEngine::TextLayerCover(SDL_Surface *src, const Common::Rect &sRect, const Common::Rect &dRect)
{
    if ( _textDrawn.Empty() || !TextSurface || !ScreenSurface || !src || !TextCoverOn() ||
         TextSurface->format->BytesPerPixel != 4 )
        return;
    const uint64_t t0 = _textCoverStats ? SDL_GetPerformanceCounter() : 0;
    const TextCover::Rect dst(dRect.left, dRect.top, dRect.Width(), dRect.Height());
    if ( !_textDrawn.Touches(TextCover::ToText(dst, TextSurface->w, TextSurface->h, ScreenSurface->w, ScreenSurface->h)) )
    {
        if ( _textCoverStats )
            _textCoverTicks += SDL_GetPerformanceCounter() - t0;
        return;   // the usual case: nothing drawn yet under this tile
    }
    const int sw = sRect.Width(), sh = sRect.Height();
    const int bpp = src->format->BytesPerPixel;
    if ( sw <= 0 || sh <= 0 || (bpp != 2 && bpp != 4) || sRect.left < 0 || sRect.top < 0 ||
         sRect.right > src->w || sRect.bottom > src->h )
        return;

    // which source pixels DrawFill writes: colour key, else alpha, else all of them
    uint32_t key = 0;
    const bool hasKey = SDL_GetColorKey(src, &key) == 0;
    const uint32_t amask = hasKey ? 0 : src->format->Amask;
    const uint8_t *px = (const uint8_t *)src->pixels;
    const int pitch = src->pitch;

    SDL_LockSurface(src);
    SDL_LockSurface(TextSurface);
    TextCover::Cover((uint32_t *)TextSurface->pixels, TextSurface->pitch / 4, TextSurface->w, TextSurface->h,
                     ScreenSurface->w, ScreenSurface->h,
                     dst, _textDrawn,
                     [&](int u, int v) -> bool {
                         // DrawFill repeats the source rect: dest (u, v) <- src (left + u % sw, top + v % sh)
                         const uint8_t *p = px + (size_t)(sRect.top + v % sh) * pitch + (size_t)(sRect.left + u % sw) * bpp;
                         const uint32_t c = bpp == 4 ? *(const uint32_t *)p : *(const uint16_t *)p;
                         if ( hasKey )
                             return c != key;
                         if ( amask )
                             return (c & amask) != 0;
                         return true;
                     });
    SDL_UnlockSurface(TextSurface);
    SDL_UnlockSurface(src);
    if ( _textCoverStats )
        _textCoverTicks += SDL_GetPerformanceCounter() - t0;
}

// UA_TEXT_COVER_STATS=1: every 600 frames, the time TextLayerCover took per frame (measurements)
void GFXEngine::TextCoverStatsFrame()
{
    if ( !_textCoverStats )
        return;
    if ( ++_textCoverFrames < 600 )
        return;
    printf("text cover: %.4f ms per frame over %u frames (%zu text rects this frame)\n",
           _textCoverTicks * 1000.0 / SDL_GetPerformanceFrequency() / _textCoverFrames, _textCoverFrames,
           _textDrawn.List().size());
    fflush(stdout);
    _textCoverTicks = 0;
    _textCoverFrames = 0;
}

// Wipe last frame's glyphs off the CPU surface. _textDirtyPrev is deliberately
// kept: DrawTextLayer still has to push the cleared area to the GPU.
void GFXEngine::ClearTextLayer()
{
    if ( !TextSurface || _textDirtyPrev.empty() )
        return;

    SDL_FillRects(TextSurface, _textDirtyPrev.data(), (int)_textDirtyPrev.size(),
                  SDL_MapRGBA(TextSurface->format, 0, 0, 0, 0));
}

bool GFXEngine::EnsureHiFont(int targetH)
{
    if ( targetH <= 0 || !_font.ttfFont || _font.face.empty() || _resolution.y <= 0 )
        return false;

    int want = (int)((double)_font.height * (double)targetH / (double)_resolution.y + 0.5);
    if (want < _font.height)
        want = _font.height;

    if ( _font.ttfFontHi && _font.hiHeight == want )
        return true;
    _uiArtGen++;   // another hi-res font: no window drawing made with the old one is reused

    if ( _font.ttfFontHi )
    {
        TTF_CloseFont(_font.ttfFontHi);
        _font.ttfFontHi = NULL;
        ClearHiTextCache();
    }

    _font.ttfFontHi = System::LoadFont(_font.face, want);
    if ( !_font.ttfFontHi )
    {
        _font.hiHeight = 0;
        return false;
    }

    TTF_SetFontHinting(_font.ttfFontHi, TTF_HINTING_LIGHT);
    _font.hiHeight = want;
    return true;
}

void GFXEngine::RecreateTextSurface()
{
    if ( TextSurface )
    {
        SDL_FreeSurface(TextSurface);
        TextSurface = NULL;
    }

    _textDirtyCur.clear();
    _textDirtyPrev.clear();
    _textDrawn.Clear();

    if ( _font.ttfFontHi )
    {
        TTF_CloseFont(_font.ttfFontHi);
        _font.ttfFontHi = NULL;
        ClearHiTextCache();
    }
    _font.hiHeight = 0;

    int mode = System::IniConf::GfxUiTextScale.Get<int32_t>();
    if ( const char *ev = getenv("UA_UI_TEXT_SCALE") )
        mode = atoi(ev);

    if ( mode == 1 )                 // explicit "classic 1998 text"
        return;

    // Auto matches the real drawable exactly, so glyph texels land on screen
    // pixels 1:1. The 4x ceiling only ever bites on a drawable more than four
    // times the logical mode (a 4K+ panel on a 640x480 shell), where the extra
    // sharpness is invisible but the per-frame upload grows with the square of
    // the factor.
    static const int TEXT_SCALE_MAX = 4;

    Common::Point want;
    if ( mode <= 0 )
    {
        want = System::GetResolution();
        if ( FrameBoxed() ) // boxed frame: match the box, not the drawable
        {
            int bx, by, bw, bh;
            FrameBox(&bx, &by, &bw, &bh);
            if ( bw > 0 && bh > 0 )
                want = Common::Point(bw, bh);
        }
        if ( want.x > _resolution.x * TEXT_SCALE_MAX ) want.x = _resolution.x * TEXT_SCALE_MAX;
        if ( want.y > _resolution.y * TEXT_SCALE_MAX ) want.y = _resolution.y * TEXT_SCALE_MAX;
    }
    else
    {
        if ( mode > TEXT_SCALE_MAX * 2 )
            mode = TEXT_SCALE_MAX * 2;
        want = Common::Point(_resolution.x * mode, _resolution.y * mode);
    }

    // Nothing to gain when the UI already owns every drawable pixel.
    if ( want.x <= _resolution.x || want.y <= _resolution.y )
        return;

    // Sanity clamp - a runaway multiplier must not allocate gigabytes.
    if ( want.x > 8192 ) want.x = 8192;
    if ( want.y > 8192 ) want.y = 8192;

    TextSurface = SDL_CreateRGBSurface(0, want.x, want.y, _pixfmt->BitsPerPixel,
                                       _pixfmt->Rmask, _pixfmt->Gmask, _pixfmt->Bmask, _pixfmt->Amask);
    if ( !TextSurface )
        return;

    _textForDrawable = System::GetResolution();

    SDL_SetSurfaceBlendMode(TextSurface, SDL_BLENDMODE_NONE);
    SDL_FillRect(TextSurface, NULL, SDL_MapRGBA(TextSurface->format, 0, 0, 0, 0));

    if ( !textTex )
        glGenTextures(1, &textTex);

    _states.Tex = textTex;
    _states.TexMip = false;
    SetRenderStates(0);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    // Cleared just above: DrawTextLayer only uploads dirty rects from here on.
    TexImageFromSurface(TextSurface, _glPixfmt, _glPixtype);
    CheckNewLayerTexture("text layer", TextSurface->w, TextSurface->h);

    ypa_log_out("gfx: hi-res UI text layer %dx%d (logical %dx%d)\n",
                TextSurface->w, TextSurface->h, _resolution.x, _resolution.y);
}

void GFXEngine::DrawTextLayer()
{
    if ( !TextSurface )
        return;
    TextCoverStatsFrame();

    // A bare window resize changes the drawable without going through
    // SetResolution; re-fit rather than stretch a stale surface.
    Common::Point drw = System::GetResolution();
    if ( drw != _textForDrawable )
    {
        RecreateTextSurface();
        return;
    }

    // Everything the CPU surface changed since the last upload: this frame's
    // glyphs plus the area ClearTextLayer() just wiped.
    std::vector<SDL_Rect> upload = _textDirtyCur;
    for ( const SDL_Rect &r : _textDirtyPrev )
        RectListAdd(upload, r);

    for ( SDL_Rect &r : upload )
    {
        if (r.x < 0) { r.w += r.x; r.x = 0; }
        if (r.y < 0) { r.h += r.y; r.y = 0; }
        if (r.x + r.w > TextSurface->w) r.w = TextSurface->w - r.x;
        if (r.y + r.h > TextSurface->h) r.h = TextSurface->h - r.y;
    }

    if ( upload.empty() )
    {
        _textDirtyPrev.swap(_textDirtyCur);
        _textDirtyCur.clear();
        _textDrawn.Clear();
        return;
    }

    GfxStates save = _states;

    Common::Point scrSz = System::GetResolution();
    glViewport(0, 0, scrSz.x, scrSz.y);

    SetProjectionMatrix( mat4x4f() );
    SetModelViewMatrix( mat4x4f() );

    _states.DepthTest = false;
    _states.Zwrite = false;
    _states.AlphaBlend = true;
    _states.SrcBlend = GL_SRC_ALPHA;
    _states.DstBlend = GL_ONE_MINUS_SRC_ALPHA;
    _states.Tex = textTex;
    _states.TexMip = false;
    _states.TexBlend = 2;
    _states.Prog = _stdShaderProg;
    _states.AlphaTest = false;
    _states.Shaded = true;
    _states.LinearFilter = true;

    SetRenderStates(0);

    glPixelStorei(GL_UNPACK_ROW_LENGTH, TextSurface->pitch / TextSurface->format->BytesPerPixel);

    for ( const SDL_Rect &r : upload )
    {
        if ( RectEmpty(r) )
            continue;

        glPixelStorei(GL_UNPACK_SKIP_PIXELS, r.x);
        glPixelStorei(GL_UNPACK_SKIP_ROWS, r.y);

        glTexSubImage2D(GL_TEXTURE_2D, 0, r.x, r.y, r.w, r.h,
                        _glPixfmt, _glPixtype, TextSurface->pixels);
        if ( _winAbPeriod > 0.0 )
            _winAbBytes += (uint64_t)r.w * r.h * 4;   // (UA_WIN_AB measurements)
    }

    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);

#if !defined(UA_GLES) && defined(UA_TEST_HOOKS)
    {
        // UA_UI_GPUCHECK=1 (test builds): every 60th frame also read the text layer back and compare it with
        // the CPU text surface (the dirty-rect uploads, reused windows' text put back).
        static int chk = -1;
        static long frames = 0, checks = 0, badChecks = 0;
        if ( chk < 0 ) { const char *v = getenv("UA_UI_GPUCHECK"); chk = (v && v[0] == '1') ? 1 : 0; }
        if ( chk && TextSurface->format->BytesPerPixel == 4 && ++frames % 60 == 0 )
        {
            static std::vector<uint8_t> back;
            back.resize((size_t)TextSurface->w * TextSurface->h * 4);
            GLint packAlign = 4;
            glGetIntegerv(GL_PACK_ALIGNMENT, &packAlign);
            glPixelStorei(GL_PACK_ALIGNMENT, 4);
            glGetTexImage(GL_TEXTURE_2D, 0, _glPixfmt, _glPixtype, back.data());
            glPixelStorei(GL_PACK_ALIGNMENT, packAlign);
            long badRows = 0;
            for (int y = 0; y < TextSurface->h; y++)
                if ( memcmp(&back[(size_t)y * TextSurface->w * 4], (const uint8_t *)TextSurface->pixels + (size_t)y * TextSurface->pitch,
                            (size_t)TextSurface->w * 4) )
                    badRows++;
            checks++;
            if ( badRows )
                badChecks++;
            if ( badRows || checks % 10 == 0 )
                printf("ui-gpucheck text: %ld checks, %ld with differences (this one: %ld rows differ)\n", checks, badChecks, badRows);
        }
    }
#endif

    float ql, qr, qt, qb;
    UiQuadRect(&ql, &qr, &qt, &qb);

    std::array<TVertex, 4> vtx = {
        GFX::TVertex( vec3f(ql, qt, 0.0), tUtV(0.0, 0.0) ),
        GFX::TVertex( vec3f(ql, qb, 0.0), tUtV(0.0, 1.0) ),
        GFX::TVertex( vec3f(qr, qb, 0.0), tUtV(1.0, 1.0) ),
        GFX::TVertex( vec3f(qr, qt, 0.0), tUtV(1.0, 0.0) )
    };

    DrawVtxQuad(vtx);

    _states = save;

    _textDirtyPrev.swap(_textDirtyCur);
    _textDirtyCur.clear();
    _textDrawn.Clear();
}

// ---------------------------------------------------------------------------
// Retained 2D panel (gfx.h PanelShow).
// ---------------------------------------------------------------------------
bool GFXEngine::PanelShow(const CmdStream &seq, int lw, int lh, int lx, int ly)
{
    static int on = -1;
    if ( on < 0 ) { const char *v = getenv("UA_UI_PANEL"); on = (v && v[0] == '0') ? 0 : 1; }
    if ( !on || _vrMode || !_vbo || !ScreenSurface || ScreenSurface->format->BytesPerPixel != 4 || _uiLodLast > 0 ||
         lw <= 0 || lh <= 0 || lw > _resolution.x * 2 || lh > _resolution.y )
        return false;
    if ( TextSurface && TextSurface->format->BytesPerPixel != 4 )
        return false;

    const int n = UiScale();
    const Common::Point drw = System::GetResolution();
    // everything the raster depends on: the sequence, the panel size, both layers' densities
    const int geo[] = {lw, lh, n, ScreenSurface->w, ScreenSurface->h, TextSurface ? TextSurface->w : 0,
                       TextSurface ? TextSurface->h : 0, _resolution.x, _resolution.y, drw.x, drw.y,
                       _font.hiHeight, _font.height};
    uint64_t key = UiRegion::Fnv(1469598103934665603ull, seq.data(), seq.size());
    key = UiRegion::Fnv(key, geo, sizeof(geo));
    if ( key == _panelFailKey )
        return false; // this panel could not be made here: the old path, without trying again every frame

    if ( !_panelReady || key != _panelKey )
    {
        _panelReady = false;
        // both surfaces must fit the GPU's texture limit (a 3x layer can fit while the padded panel does not)
        const int maxTex = MaxTextureSize();
        const int tw = TextSurface ? (int)ceil((double)lw * TextSurface->w / _resolution.x) : 0;
        const int th = TextSurface ? (int)ceil((double)lh * TextSurface->h / _resolution.y) : 0;
        if ( lw * n > maxTex || lh * n > maxTex || tw > maxTex || th > maxTex )
        {
            printf("ui-panel: %dx%d (text %dx%d) exceeds the texture limit %d: drawn the old way\n", lw * n, lh * n, tw, th, maxTex);
            _panelFailKey = key;
            return false;
        }
        FlushFills(); // nothing queued for the real layer may land in the panel's surface

        SDL_Surface *offS = SDL_CreateRGBSurface(0, lw * n, lh * n, _pixfmt->BitsPerPixel, _pixfmt->Rmask,
                                                 _pixfmt->Gmask, _pixfmt->Bmask, _pixfmt->Amask);
        SDL_Surface *offT = NULL;
        if ( TextSurface )
        {
            offT = SDL_CreateRGBSurface(0, tw, th, _pixfmt->BitsPerPixel, _pixfmt->Rmask, _pixfmt->Gmask,
                                        _pixfmt->Bmask, _pixfmt->Amask);
        }
        if ( !offS || (TextSurface && !offT) || offS->format->format != ScreenSurface->format->format )
        {
            if ( offS ) SDL_FreeSurface(offS);
            if ( offT ) SDL_FreeSurface(offT);
            return false;
        }
        SDL_FillRect(offS, NULL, 0);
        if ( offT )
        {
            SDL_SetSurfaceBlendMode(offT, SDL_BLENDMODE_NONE);
            SDL_FillRect(offT, NULL, SDL_MapRGBA(offT->format, 0, 0, 0, 0));
        }

        // Draw the sequence into the panel's surfaces exactly as into the real layers: the same
        // interpreter, tile sheets and fonts, with the logical area = the panel (so the hi-res text
        // keeps the real layer's density: text px per logical px, font size from the same ratio).
        SDL_Surface *keepS = ScreenSurface, *keepT = TextSurface;
        const Common::Point keepRes = _resolution;
        const bool keepTiled = _scrTiled;
        std::vector<SDL_Rect> keepDirty;
        keepDirty.swap(_textDirtyCur);
        TextCover::Drawn keepDrawn;
        keepDrawn.Swap(_textDrawn);
        ScreenSurface = offS;
        TextSurface = offT;
        _resolution = Common::Point(lw, lh);
        _scrTiled = false;   // no tile marks for the panel's own surface
        ProcessDrawSeq(seq);
        FlushFills();
        ScreenSurface = keepS;
        TextSurface = keepT;
        _resolution = keepRes;
        _scrTiled = keepTiled;
        _textDirtyCur.swap(keepDirty);
        _textDrawn.Swap(keepDrawn);

        GfxStates save = _states;
        SDL_Surface *src[2] = {offS, offT};
        bool uploaded = true;
        while ( glGetError() != GL_NO_ERROR ) {}
        for (int i = 0; i < 2; i++)
        {
            if ( !src[i] )
            {
                if ( _panelTex[i] )
                {
                    ForgetTexture(_panelTex[i]);
                    glDeleteTextures(1, &_panelTex[i]);
                    _panelTex[i] = 0;
                }
                continue;
            }
            if ( !_panelTex[i] )
                glGenTextures(1, &_panelTex[i]);
            _states.Tex = _panelTex[i];
            _states.TexMip = false;
            SetRenderStates(0);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            TexImageFromSurface(src[i], _glPixfmt, _glPixtype);
            const GLenum e = glGetError();
            if ( e != GL_NO_ERROR )
            {
                printf("ui-panel: texture %dx%d upload failed (GL error 0x%x): drawn the old way\n", src[i]->w, src[i]->h, e);
                uploaded = false;
                break;
            }
        }
        _states = save;
        SDL_FreeSurface(offS);
        if ( offT )
            SDL_FreeSurface(offT);
        static int failAid = getenv("UA_UI_PANEL_FAIL") ? 1 : 0; // test aid: as if the upload failed
        if ( !uploaded || failAid )
        {
            if ( failAid && uploaded )
                printf("ui-panel: dev aid UA_UI_PANEL_FAIL: upload treated as failed\n");
            PanelDrop();
            _panelFailKey = key;
            return false;
        }

        _panelKey = key;
        _panelLw = lw;
        _panelLh = lh;
        _panelReady = true;
        static int logged = 0;
        if ( logged++ < 5 )
            printf("ui-panel: drawn once %dx%d logical (%dx%d px%s)\n", lw, lh, lw * n, lh * n,
                   _panelTex[1] ? " + text layer" : "");
    }
    _panelShowNow = true;
    _panelX = lx;
    _panelY = ly;
    return true;
}

void GFXEngine::PanelDrop()
{
    // (the panel's vertex buffer stays: 4 vertices, reused by the next panel; freed in Deinit)
    for (GLuint &t : _panelTex)
        if ( t )
        {
            ForgetTexture(t);   // no cached binding may name a deleted texture
            glDeleteTextures(1, &t);
            t = 0;
        }
    _panelReady = false;
    _panelShowNow = false;
    _panelKey = 0;
}

void GFXEngine::PanelRelease()
{
    const bool had = _panelTex[0] || _panelTex[1] || _panelVbo;
    while ( had && glGetError() != GL_NO_ERROR ) {}
    PanelDrop();
    _panelFailKey = 0;
    if ( _panelVbo )
    {
        ForgetBuffer(_panelVbo);
        Glext::GLDeleteBuffers(1, &_panelVbo);
        _panelVbo = 0;
    }
    if ( had )
        printf("ui-panel: released at quit (GL error 0x%x)\n", (unsigned)glGetError());
}

void GFXEngine::DrawPanel()
{
    if ( !_panelShowNow )
        return;
    _panelShowNow = false;
    if ( !_panelReady || _resolution.x <= 0 || _resolution.y <= 0 )
        return;

    GfxStates save = _states;
    const Common::Point scrSz = System::GetResolution();
    glViewport(0, 0, scrSz.x, scrSz.y);
    SetProjectionMatrix( mat4x4f() );
    SetModelViewMatrix( mat4x4f() );
    _states.DepthTest = false;
    _states.Zwrite = false;
    _states.AlphaBlend = true;
    _states.SrcBlend = GL_SRC_ALPHA;
    _states.DstBlend = GL_ONE_MINUS_SRC_ALPHA;
    _states.TexMip = false;
    _states.TexBlend = 2;
    _states.AlphaTest = false;
    _states.Shaded = true;
    _states.LinearFilter = true;

    // the panel's logical rect inside the screen layer's quad (same mapping as the layer itself)
    float ql, qr, qt, qb;
    UiQuadRect(&ql, &qr, &qt, &qb);
    const float l = ql + (qr - ql) * (float)_panelX / _resolution.x;
    const float r = ql + (qr - ql) * (float)(_panelX + _panelLw) / _resolution.x;
    const float t = qt - (qt - qb) * (float)_panelY / _resolution.y;
    const float b = qt - (qt - qb) * (float)(_panelY + _panelLh) / _resolution.y;
    std::array<TVertex, 4> vtx = {
        GFX::TVertex( vec3f(l, t, 0.0), tUtV(0.0, 0.0) ),
        GFX::TVertex( vec3f(l, b, 0.0), tUtV(0.0, 1.0) ),
        GFX::TVertex( vec3f(r, b, 0.0), tUtV(1.0, 1.0) ),
        GFX::TVertex( vec3f(r, t, 0.0), tUtV(1.0, 0.0) )
    };

    // The panel's own vertex buffer, written only when its rect changes. (DrawVtxQuad rewrites one shared
    // buffer with BufferSubData right after the screen quad drew from it: the driver then waits for the
    // GPU, measured as a slower frame than the old per-frame hint.)
    const float vk[4] = {l, r, t, b};
    if ( !_panelVbo || memcmp(vk, _panelVtxKey, sizeof(vk)) != 0 )
    {
        if ( !_panelVbo )
            Glext::GLGenBuffers(1, &_panelVbo);
        Glext::GLBindBuffer(GL_ARRAY_BUFFER, _panelVbo);
        Glext::GLBufferData(GL_ARRAY_BUFFER, sizeof(TVertex) * vtx.size(), vtx.data(), GL_STATIC_DRAW);
        memcpy(_panelVtxKey, vk, sizeof(vk));
        _lastStates.DataBuf = _panelVbo; // bound here: SetRenderStates must not assume the old buffer
    }
    if ( !_stdQuadIndexBuf )
    {
        _states = save;
        DrawVtxQuad(vtx); // creates the shared index buffer once (first frame only), drawing nothing visible yet
        return;
    }
    for (int i = 0; i < 2; i++)
    {
        if ( !_panelTex[i] )
            continue;
        _states.Tex = _panelTex[i];
        // the bitmap part is minified like the screen layer: the same area filter (DrawScreenSurface)
        const bool down = i == 0 && _uiFootLastX > 0.0f && _uiDownFootLoc >= 0;
        _states.Prog = down ? _uiDownProg : _stdShaderProg;
        _states.DataBuf = _panelVbo;
        _states.IndexBuf = _stdQuadIndexBuf;
        SetRenderStates(0);
        if ( down )
        {
            Glext::GLUniform2f(_uiDownFootLoc, _uiFootLastX, _uiFootLastY);
            if ( _uiDownLodLoc >= 0 )
                Glext::GLUniform1i(_uiDownLodLoc, 0);
        }
        if ( _lastStates.Prog.PosLoc != -1 )
            Glext::GLVertexAttribPointer(_lastStates.Prog.PosLoc, 3, GL_FLOAT, GL_FALSE, sizeof(TVertex), (void *)offsetof(TVertex, Pos));
        if ( _lastStates.Prog.ColorLoc != -1 )
            Glext::GLVertexAttribPointer(_lastStates.Prog.ColorLoc, 4, GL_FLOAT, GL_FALSE, sizeof(TVertex), (void *)offsetof(TVertex, Color));
        if ( _lastStates.Prog.UVLoc != -1 )
            Glext::GLVertexAttribPointer(_lastStates.Prog.UVLoc, 2, GL_FLOAT, GL_FALSE, sizeof(TVertex), (void *)offsetof(TVertex, TexCoord));
        CommitUBOParameters();
        glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, NULL);
    }
    _states = save;
}

void GFXEngine::DrawVtxQuad(const std::array<GFX::TVertex, 4> &vtx)
{
    static const uint16_t indexes[6] = {0, 1, 2, 0, 2, 3};
    
    if (_vbo)
    {
        if (!_stdQuadDataBuf)
        {
            Glext::GLGenBuffers(1, &_stdQuadDataBuf);
            Glext::GLBindBuffer(GL_ARRAY_BUFFER, _stdQuadDataBuf);
            Glext::GLBufferData(GL_ARRAY_BUFFER, sizeof(TVertex) * vtx.size(), NULL, GL_STREAM_DRAW);
        }
        
        if (!_stdQuadIndexBuf)
        {
            Glext::GLGenBuffers(1, &_stdQuadIndexBuf);
            Glext::GLBindBuffer(GL_ELEMENT_ARRAY_BUFFER, _stdQuadIndexBuf);
            Glext::GLBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(indexes), &indexes, GL_STATIC_DRAW);
        }
        
        _states.DataBuf = _stdQuadDataBuf;
        _states.IndexBuf = _stdQuadIndexBuf;
        
        SetRenderStates(0);
        
        Glext::GLBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(TVertex) * vtx.size(), vtx.data()); 
        
        if (_lastStates.Prog.PosLoc != -1)
            Glext::GLVertexAttribPointer(_lastStates.Prog.PosLoc, 3, GL_FLOAT, GL_FALSE,  sizeof(TVertex), (void *)offsetof(TVertex, Pos));  
        if (_lastStates.Prog.ColorLoc != -1)
            Glext::GLVertexAttribPointer(_lastStates.Prog.ColorLoc, 4, GL_FLOAT, GL_FALSE,  sizeof(TVertex), (void *)offsetof(TVertex, Color));
        if (_lastStates.Prog.UVLoc != -1)
            Glext::GLVertexAttribPointer(_lastStates.Prog.UVLoc, 2, GL_FLOAT, GL_FALSE,  sizeof(TVertex), (void *)offsetof(TVertex, TexCoord));
        
        CommitUBOParameters();    
        glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, NULL);
    }
#ifndef UA_GLES
    else
    {
        glVertexPointer(3, GL_FLOAT, sizeof(TVertex), &vtx[0].Pos);
        glColorPointer(4, GL_FLOAT, sizeof(TVertex), &vtx[0].Color);
        glTexCoordPointer(2, GL_FLOAT, sizeof(TVertex), &vtx[0].TexCoord);

        glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, &indexes);
    }
#endif
}

// VR only (perf item): the 2D software surface used to be re-uploaded whole
// every frame (1920x1440 = 11 MB, 2.9 ms CPU on the M4). Hash every row, upload
// only the band between the first and last changed row, nothing when the frame's
// 2D is identical to the last one. Desktop (VR off) keeps the full upload,
// byte-identical. UA_VR_2D_FULL=1 restores the full upload in VR (A/B).
//
// perf: the row hash was one serial 64-bit multiply chain per row (latency
// bound: ~19 % of the main thread on the M4, ~3 ms on the Quest's A78). It is now
// 8 independent 32-bit words the compiler vectorises (NEON / SSE), so the scan
// runs at memory speed. Every word step (h ^ w) * odd is a bijection of w, and the
// words are folded with another bijective step, so any single changed pixel always
// changes the row hash. The same pass ORs each 64-byte block to find the non-zero
// blocks, which lets BeginFrame clear only those (see _screenRowMask).
namespace
{
// One row: 8 independent 32-bit words (vectorised by the compiler), and one
// "non-zero" bit per 64-byte block (16 pixels) into mask[].
inline uint64_t ScreenRowHash(const uint32_t *p, size_t n, uint64_t *mask)
{
    uint32_t h[8] = {0x9E3779B9u, 0x85EBCA6Bu, 0xC2B2AE35u, 0x27D4EB2Fu,
                     0x165667B1u, 0xD3A2646Cu, 0xFD7046C5u, 0xB55A4F09u};
    size_t i = 0;
    int blk = 0;
    for (; i + 16 <= n; i += 16, blk++)
    {
        uint32_t o[8] = {0, 0, 0, 0, 0, 0, 0, 0};
        for (int k = 0; k < 8; k++)
        {
            const uint32_t w = p[i + k];
            o[k] |= w;
            h[k] = (h[k] ^ w) * 0x01000193u;
        }
        for (int k = 0; k < 8; k++)
        {
            const uint32_t w = p[i + 8 + k];
            o[k] |= w;
            h[k] = (h[k] ^ w) * 0x01000193u;
        }
        const uint32_t any = (o[0] | o[1] | o[2] | o[3]) | (o[4] | o[5] | o[6] | o[7]);
        if (any && blk < 64 * GFXEngine::kScreenMaskWords)
            mask[blk >> 6] |= 1ull << (blk & 63);
    }
    uint32_t tail = 0;
    for (; i < n; i++)
    {
        tail |= p[i];
        h[0] = (h[0] ^ p[i]) * 0x01000193u;
    }
    if (tail && blk < 64 * GFXEngine::kScreenMaskWords)
        mask[blk >> 6] |= 1ull << (blk & 63);
    uint64_t r = 0xCBF29CE484222325ull;
    for (int k = 0; k < 8; k++)
        r = (r ^ h[k]) * 0x100000001B3ull;
    return r;
}

// perf: tiny worker pool for the 2D surface passes (row ranges). Workers
// spin-free: they sleep on a condition variable between jobs.
class RowPool
{
public:
    typedef void (*Fn)(void *ctx, int part, int parts);
    explicit RowPool(int workers) : _n(workers)
    {
        for (int i = 0; i < _n; i++)
            _t.emplace_back([this, i] { Loop(i); });
    }
    ~RowPool()
    {
        {
            std::lock_guard<std::mutex> l(_m);
            _quit = true;
        }
        _cv.notify_all();
        for (std::thread &t : _t)
            t.join();
    }
    int Workers() const { return _n; }
    // Runs fn on the workers (parts 1.._n when the caller takes part 0, else 0.._n-1).
    void Start(Fn fn, void *ctx, bool callerHelps)
    {
        std::lock_guard<std::mutex> l(_m);
        _fn = fn;
        _ctx = ctx;
        _parts = _n + (callerHelps ? 1 : 0);
        _first = callerHelps ? 1 : 0;
        _pending = _n;
        _gen++;
        _busy.store(true, std::memory_order_release);
        _cv.notify_all();
    }
    bool Busy() const { return _busy.load(std::memory_order_acquire); }
    void Wait()
    {
        if (!Busy())
            return;
        std::unique_lock<std::mutex> l(_m);
        _done.wait(l, [this] { return _pending == 0; });
    }
    int Parts() const { return _parts; }

private:
    void Loop(int i)
    {
        uint64_t seen = 0;
        for (;;)
        {
            Fn fn;
            void *ctx;
            int part, parts;
            {
                std::unique_lock<std::mutex> l(_m);
                _cv.wait(l, [&] { return _quit || _gen != seen; });
                if (_quit)
                    return;
                seen = _gen;
                fn = _fn;
                ctx = _ctx;
                part = _first + i;
                parts = _parts;
            }
            fn(ctx, part, parts);
            {
                std::lock_guard<std::mutex> l(_m);
                if (--_pending == 0)
                {
                    _busy.store(false, std::memory_order_release);
                    _done.notify_all();
                }
            }
        }
    }
    int _n;
    std::vector<std::thread> _t;
    std::mutex _m;
    std::condition_variable _cv, _done;
    Fn _fn = NULL;
    void *_ctx = NULL;
    int _parts = 1, _first = 0, _pending = 0;
    uint64_t _gen = 0;
    bool _quit = false;
    std::atomic<bool> _busy{false};
};

RowPool *g_rowPool = NULL;
int g_rowThreads = -1;

RowPool *Pool()
{
    if (g_rowThreads < 0)
    {
        const char *v = getenv("UA_VR_2D_THREADS");
        g_rowThreads = (v && v[0]) ? std::max(0, std::min(7, atoi(v))) : 3;
        if (g_rowThreads > 0)
            g_rowPool = new RowPool(g_rowThreads);
        printf("gfx: VR 2D surface passes on %d worker thread(s) + main\n", g_rowThreads);
    }
    return g_rowPool;
}

struct ScanJob
{
    const uint8_t *pixels;
    int pitch, h;
    size_t words;
    uint64_t *rowHash;
    uint64_t *rowMask;
    bool hashValid;
    int first[8], last[8];
};

void ScanPart(void *ctx, int part, int parts)
{
    ScanJob &j = *(ScanJob *)ctx;
    const int y0 = j.h * part / parts, y1 = j.h * (part + 1) / parts;
    int first = -1, last = -1;
    for (int y = y0; y < y1; y++)
    {
        const uint32_t *row = (const uint32_t *)(j.pixels + (size_t)y * j.pitch);
        uint64_t *mask = j.rowMask + (size_t)y * GFXEngine::kScreenMaskWords;
        for (int k = 0; k < GFXEngine::kScreenMaskWords; k++)
            mask[k] = 0;
        const uint64_t hsh = ScreenRowHash(row, j.words, mask);
        if (!j.hashValid || hsh != j.rowHash[y])
        {
            j.rowHash[y] = hsh;
            if (first < 0)
                first = y;
            last = y;
        }
    }
    j.first[part] = first;
    j.last[part] = last;
}

struct ClearJob
{
    uint8_t *pixels;
    int pitch, h, rowBytes;
    const uint64_t *rowMask;
};

void ClearRows(const ClearJob &j, int y0, int y1)
{
    for (int y = y0; y < y1; y++)
    {
        const uint64_t *mask = j.rowMask + (size_t)y * GFXEngine::kScreenMaskWords;
        uint8_t *row = j.pixels + (size_t)y * j.pitch;
        for (int k = 0; k < GFXEngine::kScreenMaskWords; k++)
        {
            uint64_t m = mask[k];
            while (m)
            {
                // one run of consecutive set bits = one memset
                const int b0 = __builtin_ctzll(m);
                const uint64_t shifted = m >> b0;
                const int run = (~shifted == 0) ? 64 - b0 : __builtin_ctzll(~shifted);
                const int x0 = (k * 64 + b0) * 64;
                const int x1 = std::min(j.rowBytes, (k * 64 + b0 + run) * 64);
                if (x1 > x0)
                    memset(row + x0, 0, x1 - x0);
                m = (b0 + run >= 64) ? 0 : (m & ~(((1ull << run) - 1) << b0));
            }
        }
    }
}

ClearJob g_clearJob;

void ClearPart(void *ctx, int part, int parts)
{
    const ClearJob &j = *(const ClearJob *)ctx;
    ClearRows(j, j.h * part / parts, j.h * (part + 1) / parts);
}
}

void GFXEngine::ScreenAsyncWait()
{
    if (g_rowPool && g_rowPool->Busy())
        g_rowPool->Wait();
}

// deferred colour-keyed tile fills ----------------------------------
namespace
{
struct FillJob
{
    const GFXEngine::QueuedFill *f;
    size_t n;
    uint8_t *pixels;
    int pitch, h;
    int band[17]; // perf: part p fills rows [band[p], band[p+1]); band[0] < 0 = equal bands
    const uint8_t *const *rowClass; // perf: per fill, NULL or GFXEngine::FillRowClass
};

// Rows [y0, y1) of every queued fill, in queue order. Same per-pixel rule as
// DrawFillIntCKey<uint32_t>: dest (x, y) <- src (left + x % sw, top + y % sh)
// unless that source pixel is the colour key.
void FillRows(const FillJob &j, int y0, int y1)
{
    for (size_t i = 0; i < j.n; i++)
    {
        const GFXEngine::QueuedFill &f = j.f[i];
        const int sw = f.s.Width(), sh = f.s.Height(), dw = f.d.Width();
        const int a = std::max(y0, f.d.top), b = std::min(y1, f.d.bottom);
        if (a >= b || sw <= 0 || sh <= 0 || dw <= 0)
            continue;
        const uint32_t key = f.key;
        const int nit = dw / sw, nit2 = dw % sw;
        const uint8_t *cls = j.rowClass ? j.rowClass[i] : NULL;
        for (int y = a; y < b; y++)
        {
            const int sy = (y - f.d.top) % sh;
            const uint32_t *s = (const uint32_t *)((const uint8_t *)f.src->pixels +
                                                   (size_t)(f.s.top + sy) * f.src->pitch) + f.s.left;
            uint32_t *d = (uint32_t *)(j.pixels + (size_t)y * j.pitch) + f.d.left;
            if (cls && cls[sy] == 2)
                continue; // every source pixel is the key: nothing to write
            if (cls && cls[sy] == 1)
            {
                // no key pixel in this source row: plain copies
                for (int n = 0; n < nit; n++, d += sw)
                    memcpy(d, s, (size_t)sw * 4);
                if (nit2)
                    memcpy(d, s, (size_t)nit2 * 4);
                continue;
            }
            for (int n = 0; n < nit; n++, d += sw)
                for (int x = 0; x < sw; x++)
                    if (s[x] != key)
                        d[x] = s[x];
            for (int x = 0; x < nit2; x++)
                if (s[x] != key)
                    d[x] = s[x];
        }
    }
}

void FillPart(void *ctx, int part, int parts)
{
    const FillJob &j = *(const FillJob *)ctx;
    if (j.band[0] >= 0)
        FillRows(j, j.band[part], j.band[part + 1]);
    else
        FillRows(j, j.h * part / parts, j.h * (part + 1) / parts);
}

// perf: the queued fills cluster in a few screen bands (bar, status windows), so
// equal row bands left one thread with ~2x the average work. Split at quantiles of
// the per-row pixel count instead (each row still belongs to exactly one thread and
// runs the queue in order, so the result is unchanged). UA_VR_2D_FILL_BALANCE=0: off.
int64_t BalanceFillBands(FillJob &j, int parts)
{
    static int on = -1;
    if (on < 0)
    {
        const char *v = getenv("UA_VR_2D_FILL_BALANCE");
        on = (v && v[0] == '0') ? 0 : 1;
    }
    j.band[0] = -1;
    if (!on || parts < 2 || parts > 16 || j.h <= 0)
        return -1;
    static std::vector<int64_t> diff;
    diff.assign((size_t)j.h + 1, 0);
    int64_t total = 0;
    for (size_t i = 0; i < j.n; i++)
    {
        const GFXEngine::QueuedFill &f = j.f[i];
        const int a = std::max(0, f.d.top), b = std::min(j.h, f.d.bottom);
        const int w = f.d.Width();
        if (a >= b || w <= 0)
            continue;
        diff[a] += w;
        diff[b] -= w;
        total += (int64_t)w * (b - a);
    }
    if (total <= 0)
        return 0;
    j.band[0] = 0;
    int64_t run = 0, perRow = 0;
    int p = 1;
    for (int y = 0; y < j.h && p < parts; y++)
    {
        perRow += diff[y];
        run += perRow;
        while (p < parts && run * parts >= total * p)
            j.band[p++] = y + 1;
    }
    for (; p <= parts; p++)
        j.band[p] = j.h;
    return total;
}
}

void GFXEngine::QueueFill(SDL_Surface *src, const Common::Rect &sRect, const Common::Rect &dRect)
{
    if (_fillDefer < 0)
    {
        const char *v = getenv("UA_VR_2D_DEFER");
        _fillDefer = (v && v[0]) ? (atoi(v) != 0) : 1;
    }
    SDL_Surface *dst = ScreenSurface;
    if (!src || !dst)
        return;
    // a fill that draws nothing (empty, outside the checked domain, its source off its surface, or wholly off the
    // screen: DrawFill's rule) covers no text either; the text cover gets only rects inside the checked domain
    const FillClip::Kind k = FillClip::Classify(FillClip::Rect(sRect.left, sRect.top, sRect.right, sRect.bottom), src->w, src->h,
                                                FillClip::Rect(dRect.left, dRect.top, dRect.right, dRect.bottom), dst->w, dst->h);
    if (k == FillClip::NONE)
        return;
    TextLayerCover(src, sRect, dRect);   // before or after the fill: it reads the source only
    uint32_t key = 0;
    if (!_vrMode || !_fillDefer || k != FillClip::INSIDE ||
        src->format->format != dst->format->format || src->format->BytesPerPixel != 4 ||
        SDL_GetColorKey(src, &key) != 0 || SDL_MUSTLOCK(src) || SDL_MUSTLOCK(dst))
    {
        FlushFills();
        DrawFill(src, sRect, dst, dRect);
        return;
    }
    _fills.push_back({src, sRect, dRect, key});
}

const uint8_t *GFXEngine::FillRowClass(const QueuedFill &f)
{
    const int sw = f.s.Width(), sh = f.s.Height();
    if (sw <= 0 || sh <= 0 || f.s.left < 0 || f.s.top < 0 || f.s.left + sw > f.src->w || f.s.top + sh > f.src->h)
        return NULL;
    auto k = std::make_tuple((const void *)f.src, (const void *)f.src->pixels, f.s.left, f.s.top, sw, sh, f.key);
    auto it = _fillRowClass.find(k);
    if (it != _fillRowClass.end())
        return it->second.data();
    // (eviction happens in FlushFills before a batch collects pointers, never here:
    // earlier entries of the same batch are still referenced)
    std::vector<uint8_t> &c = _fillRowClass[k];
    c.resize(sh);
    for (int y = 0; y < sh; y++)
    {
        const uint32_t *s = (const uint32_t *)((const uint8_t *)f.src->pixels + (size_t)(f.s.top + y) * f.src->pitch) + f.s.left;
        int keys = 0;
        for (int x = 0; x < sw; x++)
            keys += (s[x] == f.key);
        c[y] = keys == 0 ? 1 : (keys == sw ? 2 : 0);
    }
    return c.data();
}

void GFXEngine::FlushFills()
{
    if (_fills.empty())
        return;
    SDL_Surface *dst = ScreenSurface;
    _statFills += (uint32_t)_fills.size();
#ifdef UA_VR_ENABLED
    const double tFlush = VR::HudT0();
#endif
    // UA_VR_2D_DEFER_VERIFY=1 (dev check): also run the queue through the original
    // sequential DrawFill on a copy and compare the bytes.
    static int verify = -1;
    if (verify < 0)
        verify = getenv("UA_VR_2D_DEFER_VERIFY") ? 1 : 0;
    std::vector<uint8_t> ref;
    if (verify)
    {
        const size_t bytes = (size_t)dst->pitch * dst->h;
        std::vector<uint8_t> before((uint8_t *)dst->pixels, (uint8_t *)dst->pixels + bytes);
        for (const QueuedFill &f : _fills)
            DrawFill(f.src, f.s, dst, f.d);
        ref.assign((uint8_t *)dst->pixels, (uint8_t *)dst->pixels + bytes);
        memcpy(dst->pixels, before.data(), bytes);
    }
    FillJob j = {_fills.data(), _fills.size(), (uint8_t *)dst->pixels, dst->pitch, dst->h, {-1}, NULL};
    static std::vector<const uint8_t *> rowClass;
    if (_fillRowClassOn < 0)
    {
        const char *v = getenv("UA_VR_2D_FILL_ROWCLASS");
        _fillRowClassOn = (v && v[0] == '0') ? 0 : 1;
    }
    if (_fillRowClassOn)
    {
        rowClass.resize(_fills.size());
        // evict only between batches; map nodes are stable, so the
        // pointers collected below stay valid until this batch is drawn.
        if (_fillRowClass.size() + _fills.size() > 20000)
            _fillRowClass.clear();
        for (size_t i = 0; i < _fills.size(); i++)
            rowClass[i] = FillRowClass(_fills[i]);
        j.rowClass = rowClass.data();
    }
    _statFlushes++;
    // perf: a small queue (lines and text force flushes between window draws)
    // is cheaper on this thread than waking the workers. UA_VR_2D_FILL_MT_MIN=<px>.
    static int64_t mtMin = -1;
    if (mtMin < 0)
    {
        const char *v = getenv("UA_VR_2D_FILL_MT_MIN");
        mtMin = (v && v[0]) ? atoll(v) : 40000;
    }
    RowPool *pool = Pool();
    int64_t px = -1;
    if (pool)
        px = BalanceFillBands(j, pool->Workers() + 1);
    if (pool && (px < 0 || px >= mtMin))
    {
        pool->Start(FillPart, &j, true);
        FillPart(&j, 0, pool->Parts());
        pool->Wait();
    }
    else
        FillRows(j, 0, dst->h);
    if (verify)
    {
        static int checks = 0, bad = 0;
        checks++;
        if (memcmp(ref.data(), dst->pixels, ref.size()) != 0)
            bad++;
        if (checks % 500 == 0 || (bad && bad < 5))
            fprintf(stderr, "UAVR 2D defer verify: %d flushes, %d mismatched\n", checks, bad);
    }
    _fills.clear();
#ifdef UA_VR_ENABLED
    VR::HudAdd(VR::HUD_FLUSH, tFlush);
#endif
}

// Zero the blocks the last scan saw non-zero, rows [y0, y1), on the 2D workers.
void GFXEngine::ScreenClearMasked(int y0, int y1)
{
    SDL_Surface *s = ScreenSurface;
    g_clearJob = {(uint8_t *)s->pixels + (size_t)y0 * s->pitch, s->pitch, y1 - y0,
                  s->w * s->format->BytesPerPixel, _screenRowMask.data() + (size_t)y0 * kScreenMaskWords};
    if (RowPool *pool = Pool())
    {
        pool->Start(ClearPart, &g_clearJob, true);
        ClearPart(&g_clearJob, 0, pool->Parts());
        pool->Wait();
    }
    else
        ClearRows(g_clearJob, 0, g_clearJob.h);
}

void GFXEngine::UploadScreenSurfaceDirty()
{
    static int full = -1;
    if (full < 0)
    {
        const char *v = getenv("UA_VR_2D_FULL");
        full = (v && v[0] && v[0] != '0') ? 1 : 0;
    }
    ScreenAsyncWait();
    FlushFills();
    SDL_Surface *s = ScreenSurface;
    const int h = s->h;
    if (full)
    {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, s->w, h, _glPixfmt, _glPixtype, s->pixels);
        _screenHashValid = false;
        _screenNzValid = false;
        return;
    }
    if ((int)_screenRowHash.size() != h)
    {
        _screenRowHash.assign(h, 0);
        _screenHashValid = false;
    }
    _screenRowMask.resize((size_t)h * kScreenMaskWords);

    const uint64_t tScan0 = SDL_GetPerformanceCounter();
    ScanJob job;
    job.pixels = (const uint8_t *)s->pixels;
    job.pitch = s->pitch;
    job.h = h;
    job.words = ((size_t)s->w * s->format->BytesPerPixel + 3) / 4; // 4-byte pixels in practice
    job.rowHash = _screenRowHash.data();
    job.rowMask = _screenRowMask.data();
    job.hashValid = _screenHashValid;
    int parts = 1;
    if (RowPool *pool = Pool())
    {
        pool->Start(ScanPart, &job, true);
        parts = pool->Parts();
        ScanPart(&job, 0, parts);
        pool->Wait();
    }
    else
        ScanPart(&job, 0, 1);
    int first = -1, last = -1;
    for (int p = 0; p < parts; p++)
    {
        if (job.first[p] < 0)
            continue;
        if (first < 0)
            first = job.first[p];
        last = job.last[p];
    }
    _screenHashValid = true;
    // The block mask covers 64 * kScreenMaskWords blocks of 16 px: wider surfaces
    // (high logical modes x the 3x UI pack) keep the full clear.
    _screenNzValid = s->w <= 64 * kScreenMaskWords * 16;
    _screenRowsUploaded += (first < 0) ? 0 : (last - first + 1);
    _screenUploads++;
    const uint64_t tScan1 = SDL_GetPerformanceCounter();
    _statScanMs += (tScan1 - tScan0) * 1000.0 / SDL_GetPerformanceFrequency();
    if (first >= 0)
    {
        glPixelStorei(GL_UNPACK_ROW_LENGTH, s->pitch / s->format->BytesPerPixel);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, first, s->w, last - first + 1, _glPixfmt, _glPixtype,
                        (const uint8_t *)s->pixels + (size_t)first * s->pitch);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    }
    _statUploadMs += (SDL_GetPerformanceCounter() - tScan1) * 1000.0 / SDL_GetPerformanceFrequency();
}

void GFXEngine::DrawScreenSurface()
{
    GfxStates save = _states;
    
    Common::Point scrSz = System::GetResolution();
    glViewport(0, 0, scrSz.x, scrSz.y);
    
    SetProjectionMatrix( mat4x4f() );
    SetModelViewMatrix( mat4x4f() );
    
    _states.DepthTest = false;
    _states.Zwrite = false;
    _states.AlphaBlend = true;
    _states.SrcBlend = GL_SRC_ALPHA;
    _states.DstBlend = GL_ONE_MINUS_SRC_ALPHA;
    _states.Tex = screenTex;
    _states.TexMip = false;
    _states.TexBlend = 2;
    _states.Prog = _stdShaderProg;
    _states.AlphaTest = false;
    _states.Shaded = true;
    _states.LinearFilter = true;

    // Sharp layer shown smaller than its pixels on either axis: area filter (gfx.h
    // _uiDownProg). Off for the classic 1x layer (Sharpening Off keeps its look), at 1:1 or
    // enlarged, in VR, on GLES (Quest) and on the legacy GL path without shaders (gfx.vbo=0):
    // those draw exactly as before.
    float uiFootX = 0.0f, uiFootY = 0.0f;
    int uiLod = 0;
#ifndef UA_GLES
    if ( !_vrMode && _vbo && ScreenSurface && _uiScale > 1 )
    {
        float dl, dr, dt, db;
        UiQuadRect(&dl, &dr, &dt, &db);
        const double qw = (dr - dl) * 0.5 * scrSz.x, qh = (dt - db) * 0.5 * scrSz.y;
        const double kx = qw > 0 ? ScreenSurface->w / qw : 1.0, ky = qh > 0 ? ScreenSurface->h / qh : 1.0;
        if ( (kx > 1.0001 || ky > 1.0001) && _uiDownState >= 0 )
        {
            if ( _uiDownState == 0 )
            {
                const char *v = getenv("UA_UI_DOWNFILTER");
                _uiDownState = -1;
                if ( !(v && v[0] == '0') && _stdVsShader )
                {
                    uint32_t ps = CompileShader(GL_FRAGMENT_SHADER, _uiDownPShaderText);
                    if ( ps )
                    {
                        uint32_t id = Glext::GLCreateProgram();
                        Glext::GLAttachShader(id, ps);
                        Glext::GLAttachShader(id, _stdVsShader);
                        Glext::GLLinkProgram(id);
                        GLint ok = 0;
                        Glext::GLGetProgramiv(id, GL_LINK_STATUS, &ok);
                        Glext::GLDeleteShader(ps);
                        if ( ok )
                        {
                            _uiDownProg = TShaderProg(id);
                            BindVBOParameters(_uiDownProg);
                            _uiDownFootLoc = Glext::GLGetUniformLocation(id, "uiFoot");
                            _uiDownLodLoc = Glext::GLGetUniformLocation(id, "uiLod");
                            _uiDownState = 1;
                        }
                        else
                            Glext::GLDeleteProgram(id);
                    }
                }
                printf("ui-hd: minified 2D layer filter %s\n", _uiDownState > 0 ? "on" : "off");
            }
            if ( _uiDownState > 0 )
            {
                _states.Prog = _uiDownProg;
                // footprint in texels, at least one (= bilinear weights on an enlarged axis). Past 16
                // texels (a very small window) the filter reads a mip level (2x2 box reductions of the
                // layer, made below) where the footprint fits, so no stroke is ever skipped.
                double fx = std::max(1.0, kx), fy = std::max(1.0, ky);
                while ( (fx > 16.0 || fy > 16.0) && uiLod < 12 && Glext::GLGenerateMipmap )
                {
                    fx *= 0.5;
                    fy *= 0.5;
                    uiLod++;
                }
                uiFootX = (float)std::min(16.0, std::max(1.0, fx));
                uiFootY = (float)std::min(16.0, std::max(1.0, fy));
            }
        }
    }
#endif

    _uiFootLastX = uiFootX;
    _uiFootLastY = uiFootY;
    _uiLodLast = uiLod;

    bool anyNow = true;
    if ( _scrTiled )
    {
        if ( _scrVerify )
        {
            // Debug: every non-zero tile must have been marked by its writer.
            static std::vector<uint8_t> scan;
            static int frames = 0, missFrames = 0, missTiles = 0;
            ScanScreenTiles(scan);
            int miss = 0;
            for (size_t i = 0; i < scan.size(); i++)
                if ( scan[i] && !_scrTileNow[i] ) { miss++; _scrTileNow[i] = 1; }
            if ( miss ) { missFrames++; missTiles += miss; }
            if ( ++frames % 300 == 0 || (miss && missFrames <= 5) )
                printf("ui-tiled verify: frame %d, %d frames with unmarked tiles (%d tiles), this frame %d; marked %d of %d\n",
                       frames, missFrames, missTiles, miss,
                       (int)std::count(_scrTileNow.begin(), _scrTileNow.end(), 1), (int)_scrTileNow.size());
        }
        if ( _rg.MustDropBeforeUpload() )
            RegionClearTiles();   // the map was not drawn this frame: no stale copy survives
        for (int i = 0; i < kWinRegions && _winTrackersOn; i++)
            if ( _rgWin[i].MustDropBeforeUpload() )
                WinClearTiles(i);   // that window was closed or drawn as before: no stale copy survives
        anyNow = std::find(_scrTileNow.begin(), _scrTileNow.end(), 1) != _scrTileNow.end();
        // Nothing drawn now and nothing on the GPU: the quad would blend alpha 0
        // everywhere (dst unchanged), so skip the upload and the full-screen pass.
        if ( !anyNow && !_scrGpuAny )
        {
            _states = save;
            return;
        }
    }
    else if ( _scr1x )
    {
        Screen();   // queued fills first
        ScanScreenTiles(_scr1xNow);
        anyNow = std::find(_scr1xNow.begin(), _scr1xNow.end(), 1) != _scr1xNow.end();
        if ( !anyNow && !_scrGpuAny )
        {
            _states = save;   // all transparent here and on the GPU: the quad would change nothing
            return;
        }
    }

    SetRenderStates(0);
    if ( uiFootX > 0.0f && _uiDownFootLoc >= 0 )
        Glext::GLUniform2f(_uiDownFootLoc, uiFootX, uiFootY);
    if ( uiFootX > 0.0f && _uiDownLodLoc >= 0 )
        Glext::GLUniform1i(_uiDownLodLoc, uiLod);
    
    // Will be binded with SetRenderStates
    if (_vrMode)
        UploadScreenSurfaceDirty(); // perf (VR): dirty-row upload; _scrTiled is never on in VR
    else if ( _scr1x )
    {
        // tiles holding something now, or on the GPU (to clear them there), as row runs
        _scrMask.resize(_scr1xNow.size());
        for (size_t i = 0; i < _scrMask.size(); i++)
            _scrMask[i] = _scr1xNow[i] | _scrTileGpu[i];
        static std::vector<UiRegion::Rect> rects1x;
        UiRegion::MaskRects(_scrMask, _scrTilesX, _scrTilesY, rects1x);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, ScreenSurface->pitch / 4);
        for (const UiRegion::Rect &q : rects1x)
        {
            int x0 = q.x * SCR_TILE_W, y0 = q.y * SCR_TILE_H;
            int w = std::min(ScreenSurface->w, (q.x + q.w) * SCR_TILE_W) - x0;
            int h = std::min(ScreenSurface->h, (q.y + q.h) * SCR_TILE_H) - y0;
            const uint8_t *px = (const uint8_t *)ScreenSurface->pixels + (size_t)y0 * ScreenSurface->pitch + x0 * 4;
            glTexSubImage2D(GL_TEXTURE_2D, 0, x0, y0, w, h, _glPixfmt, _glPixtype, px);
            if ( _winAbPeriod > 0.0 )
                _winAbBytes += (uint64_t)w * h * 4;   // (UA_WIN_AB measurements)
        }
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);   // (skip rows/pixels stay 0, alignment 4: 4-byte rows)
        _scrTileGpu = _scr1xNow;
        _scrGpuAny = anyNow;
    }
    else if ( !_scrTiled )
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, ScreenSurface->w, ScreenSurface->h, _glPixfmt, _glPixtype, ScreenSurface->pixels);
    else
    {
        glPixelStorei(GL_UNPACK_ROW_LENGTH, ScreenSurface->pitch / 4);
        // Upload every tile that holds something now or held something on the
        // GPU (it must be cleared there), as one rect per group of such tiles.
        _scrMask.resize(_scrTileNow.size());
        if ( _rg.AnyHeld() )
        {
            // UA_MAP_VERIFY=1 (debug): every reused map tile must still hold the map's last
            // drawing byte for byte, else its skipped upload would leave the screen wrong.
            static int verify = -1;
            static long long checked = 0, bad = 0;
            if ( verify < 0 ) { const char *v = getenv("UA_MAP_VERIFY"); verify = (v && v[0] == '1') ? 1 : 0; }
            if ( verify && _rg.Valid() && _rgSnap.size() == (size_t)_rg.R().w * _rg.R().h )
            {
                const UiRegion::Rect &R = _rg.R();
                for (int t = 0; t < (int)_scrTileNow.size(); t++)
                {
                    if ( !_rg.Keep(t) )
                        continue;
                    const int x0 = (t % _scrTilesX) * SCR_TILE_W, y0 = (t / _scrTilesX) * SCR_TILE_H;
                    bool same = true;
                    for (int y = y0; y < y0 + SCR_TILE_H && same; y++)
                        same = !memcmp((const uint8_t *)ScreenSurface->pixels + (size_t)y * ScreenSurface->pitch + x0 * 4,
                                       &_rgSnap[(size_t)(y - R.y) * R.w + (x0 - R.x)], SCR_TILE_W * 4);
                    checked++;
                    if ( !same && ++bad <= 5 )
                        printf("ui-region verify: reused tile %d,%d differs from the map's drawing\n", x0, y0);
                }
                static double lastV = 0;
                const double nowV = RegionNowMs();
                if ( nowV - lastV > 5000.0 )
                {
                    printf("ui-region verify: %lld reused tiles checked, %lld differ\n", checked, bad);
                    lastV = nowV;
                }
            }
        }
        for (size_t i = 0; i < _scrMask.size(); i++)
            _scrMask[i] = (_scrTileNow[i] | _scrTileGpu[i]) && !RgSkipUpload(i);
        // Row runs merged vertically (UiRegion::MaskRects), not the bounding box of each
        // connected group: a big map's edges + crosshair are one group whose box is the whole
        // map, which re-sent ~18 MB on every map redraw (PC: 12-21 ms frames at 30 Hz).
        // UA_UI_UPLOAD=boxes = the old grouping (A/B).
        static int runs = -1;
        if ( runs < 0 ) { const char *v = getenv("UA_UI_UPLOAD"); runs = (v && !strcmp(v, "boxes")) ? 0 : 1; }
        if ( runs )
        {
            static std::vector<UiRegion::Rect> rects;
            UiRegion::MaskRects(_scrMask, _scrTilesX, _scrTilesY, rects);
            _scrBoxes.clear();
            for (const UiRegion::Rect &q : rects)
                _scrBoxes.push_back(SDL_Rect{q.x, q.y, q.w, q.h});
        }
        else
            TileBoxes(_scrMask, _scrBoxes);
        for (const SDL_Rect &b : _scrBoxes)
        {
            int x0 = b.x * SCR_TILE_W, y0 = b.y * SCR_TILE_H;
            int w = std::min(ScreenSurface->w, (b.x + b.w) * SCR_TILE_W) - x0;
            int h = std::min(ScreenSurface->h, (b.y + b.h) * SCR_TILE_H) - y0;
            const uint8_t *px = (const uint8_t *)ScreenSurface->pixels + (size_t)y0 * ScreenSurface->pitch + x0 * 4;
            glTexSubImage2D(GL_TEXTURE_2D, 0, x0, y0, w, h, _glPixfmt, _glPixtype, px);
            if ( _winAbPeriod > 0.0 )
                _winAbBytes += (uint64_t)w * h * 4;   // (UA_WIN_AB measurements)
        }
        _scrTileGpu = _scrTileNow;
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        _scrGpuAny = anyNow;
    }

    if ( uiLod > 0 )
    {
        // the layer's mip chain from this frame's level 0, for the filter's level read
        Glext::GLGenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_NEAREST);
    }

#ifndef UA_GLES
    {
        // UA_UI_GPUCHECK=1 (debug): every 60th frame read the layer texture back and compare
        // it with the CPU surface, byte for byte: proves the partial uploads (changed tiles,
        // kept map tiles, the 1x scan) leave the GPU exactly as a whole-layer upload would.
        static int chk = -1;
        static long frames = 0, checks = 0, badChecks = 0;
        if ( chk < 0 ) { const char *v = getenv("UA_UI_GPUCHECK"); chk = (v && v[0] == '1') ? 1 : 0; }
        if ( chk && !_vrMode && ScreenSurface && ScreenSurface->format->BytesPerPixel == 4 && ++frames % 60 == 0 )
        {
            static std::vector<uint8_t> back;
            back.resize((size_t)ScreenSurface->w * ScreenSurface->h * 4);
            GLint packAlign = 4;
            glGetIntegerv(GL_PACK_ALIGNMENT, &packAlign);
            glPixelStorei(GL_PACK_ALIGNMENT, 4);
            glGetTexImage(GL_TEXTURE_2D, 0, _glPixfmt, _glPixtype, back.data());
            glPixelStorei(GL_PACK_ALIGNMENT, packAlign);
            long badRows = 0;
            for (int y = 0; y < ScreenSurface->h; y++)
                if ( memcmp(&back[(size_t)y * ScreenSurface->w * 4], (const uint8_t *)ScreenSurface->pixels + (size_t)y * ScreenSurface->pitch,
                            (size_t)ScreenSurface->w * 4) )
                    badRows++;
            checks++;
            if ( badRows )
                badChecks++;
            if ( badRows || checks % 10 == 0 )
                printf("ui-gpucheck: %ld checks, %ld with differences (this one: %ld rows differ; %s path)\n", checks, badChecks, badRows,
                       _scrTiled ? "tiled" : (_scr1x ? "1x scan" : "1x full"));
        }
    }
#endif

    float ql, qr, qt, qb;
    UiQuadRect(&ql, &qr, &qt, &qb);
    const bool qFull = ql == -1.0f && qr == 1.0f && qt == 1.0f && qb == -1.0f;
    const float ex = 1.0f, ey = 1.0f; // the scissor path below only runs on the full quad

    std::array<TVertex, 4> vtx = {
        GFX::TVertex( vec3f(ql, qt, 0.0), tUtV(0.0, 0.0) ),
        GFX::TVertex( vec3f(ql, qb, 0.0), tUtV(0.0, 1.0) ),
        GFX::TVertex( vec3f(qr, qb, 0.0), tUtV(1.0, 1.0) ),
        GFX::TVertex( vec3f(qr, qt, 0.0), tUtV(1.0, 0.0) )
    };

    // Tiled path: blend the same full-screen quad, but scissored to the screen
    // area of the tiles holding something (each fragment is computed exactly as
    // in the unscissored draw; outside, every texel is alpha 0 = dst unchanged).
    // At 4K this skips ~90 % of a full-screen blended pass in-game.
    static int scis = -1;
    // UI graphics: OFF by default - measured Apple M-series 4K L7575 Low+UI 2 (2 reps): scissored per tile run 9.46 ms,
    // per tile group 6.83, one full-screen quad 5.88 (= the settings benchmark). The scissored draws cost
    // more than the blended texels they skip. UA_UI_SCISSOR=1 opts back in.
    if ( scis < 0 ) { const char *v = getenv("UA_UI_SCISSOR"); scis = (v && v[0] == '1') ? 1 : 0; }
    int used = 0;
    if ( _scrTiled && scis )
        used = (int)std::count(_scrTileNow.begin(), _scrTileNow.end(), 1);
    if ( !_scrTiled || !scis || used * 2 > (int)_scrTileNow.size() || !qFull )
        DrawVtxQuad(vtx);
    else
    {
        // Surface px -> window px (quad spans [-ex,ex] x [-ey,ey] of the viewport;
        // window y is bottom-up). One surface texel + 2 px margin covers the
        // GL_LINEAR footprint of a tile edge.
        const double vw = scrSz.x * ex, vh = scrSz.y * ey;
        const double ox = (scrSz.x - vw) * 0.5, oy = (scrSz.y - vh) * 0.5;
        const double kx = vw / ScreenSurface->w, ky = vh / ScreenSurface->h;
        glEnable(GL_SCISSOR_TEST);
        TileBoxes(_scrTileNow, _scrBoxes);
        for (const SDL_Rect &b : _scrBoxes)
        {
            double sx0 = b.x * SCR_TILE_W - 1.0, sx1 = std::min(ScreenSurface->w, (b.x + b.w) * SCR_TILE_W) + 1.0;
            double sy0 = b.y * SCR_TILE_H - 1.0, sy1 = std::min(ScreenSurface->h, (b.y + b.h) * SCR_TILE_H) + 1.0;
            int wx0 = (int)std::floor(ox + sx0 * kx) - 2, wx1 = (int)std::ceil(ox + sx1 * kx) + 2;
            int wyT = (int)std::floor(oy + sy0 * ky) - 2, wyB = (int)std::ceil(oy + sy1 * ky) + 2;
            glScissor(wx0, scrSz.y - wyB, wx1 - wx0, wyB - wyT);
            DrawVtxQuad(vtx);
        }
        glDisable(GL_SCISSOR_TEST);
    }

    if ( uiLod > 0 )
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);   // back to the layer's usual sampling

    _states = save;
}

#ifdef UA_GLES
// The engine's shaders are written as GLSL 4.10 core. GLSL ES 3.x is the same
// language for everything they use (std140 UBO, flat varyings, inverse(),
// determinant(), bit ops) except: the version line, default precision, and
// textureQueryLod (no GLSL ES equivalent), which becomes an explicit LOD from
// the UV derivatives. "320 es" on the Quest (Adreno); "300 es" where the
// context only offers ES 3.0 (the Mac ANGLE test build).
static std::string TranslateShaderForGLES(int32_t type, const std::string &src)
{
    static std::string version;
    if (version.empty())
    {
        const char *slv = (const char *)glGetString(GL_SHADING_LANGUAGE_VERSION);
        int maj = 0, min = 0;
        const char *p = slv ? strstr(slv, "ES ") : NULL; // (note: finds 'ES GLSL..' on the Quest -> 300 es, as shipped)
        if (p)
            sscanf(p + 3, "%d.%d", &maj, &min);
        version = (maj > 3 || (maj == 3 && min >= 20)) ? "320 es" : "300 es";
        printf("gfx: GLES shaders as #version %s (GL_SHADING_LANGUAGE_VERSION '%s')\n", version.c_str(), slv ? slv : "?");
    }

    std::string body = src;
    size_t vpos = body.find("#version");
    if (vpos != std::string::npos)
    {
        size_t eol = body.find('\n', vpos);
        body.erase(vpos, eol == std::string::npos ? std::string::npos : eol - vpos + 1);
    }

    std::string head = "#version " + version + "\n"
                       "precision highp float;\n"
                       "precision highp int;\n"
                       "precision mediump sampler2D;\n"
                       "precision mediump sampler2DArray;\n"   // floor detail arrays (no default in ES)
                       "precision mediump sampler2DShadow;\n";  // reforge shadows

    // textureQueryLod(<sampler>, <uv>).y -> uaTextureLod(<sampler>, <uv>) for every call (the floor shader
    // has its own call, on texSample/uv). Same quantity textureQueryLod().y reports (the LOD the hardware would
    // compute, before clamping), isotropic: log2 of the longer screen-space footprint in texels.
    bool tqlUsed = false;
    for (size_t q = body.find("textureQueryLod("); q != std::string::npos; q = body.find("textureQueryLod(", q))
    {
        size_t close = body.find(')', q);
        if (close == std::string::npos || body.compare(close + 1, 2, ".y") != 0)
        {
            q += 16;
            continue;
        }
        const std::string args = body.substr(q + 16, close - (q + 16));
        body.replace(q, close + 3 - q, "uaTextureLod(" + args + ")");
        tqlUsed = true;
    }
    if (tqlUsed)
        head += "float uaTextureLod(sampler2D s, vec2 uv)\n"
                "{\n"
                "    vec2 t = uv * vec2(textureSize(s, 0));\n"
                "    vec2 dx = dFdx(t), dy = dFdy(t);\n"
                "    return 0.5 * log2(max(max(dot(dx, dx), dot(dy, dy)), 1e-8));\n"
                "}\n";
    (void)type;
    return head + body;
}
#endif

uint32_t GFXEngine::CompileShader(int32_t type, const std::string &string)
{
    GLuint sh = Glext::GLCreateShader(type);
    if (!sh)
        return 0;
    
#ifdef UA_GLES
    const std::string translated = TranslateShaderForGLES(type, string);
    const GLchar *source = (const GLchar *)translated.c_str();
#else
    // Desktop: the distance fade can be measured by the true distance from the viewer, as the
    // original engine's own per-vertex fade did (skeleton.cpp: PolyVertex[i].length()), or by
    // view depth (the GL port; the visible edge is a straight line across the view, ~1.4x
    // farther at the sides). Every shader's fade term (depth cue, alpha fade, atmosphere haze)
    // picks it from Fog.x / AlphaFog.x = 2 (true distance) or 1 (depth), set from the View
    // shape choice (SetFadeRound), so a change applies at once. The Quest (GLES) keeps its
    // shaders and flags exactly as before.
    std::string radial;
    const char *srcText = string.c_str();
    if ( string.find("tformed.z - ") != std::string::npos )
    {
        radial = string;
        FadeShape::Rewrite(radial);
        srcText = radial.c_str();
    }
    const GLchar *source = (const GLchar *)srcText;
#endif
    
    Glext::GLShaderSource(sh, 1, &source, 0);
    {
        Perf::Scope perfShd(Perf::SHD);
        Glext::GLCompileShader(sh);
    }
    
    GLint tmpvar;
    Glext::GLGetShaderiv(sh, GL_COMPILE_STATUS, &tmpvar);
    
    if (tmpvar == GL_FALSE)
    {
        Glext::GLGetShaderiv(sh, GL_INFO_LOG_LENGTH, &tmpvar);
        if (tmpvar > 0)
        {
            char *logbuff = new char[tmpvar + 2];
            Glext::GLGetShaderInfoLog(sh, tmpvar, NULL, logbuff);
            printf("Shader error: %s\n", logbuff);
            g_statsShaderFailures++; // anonymous usage stats: counted only
            log_d3dlog("Shader error: %s\n", logbuff);
            delete[] logbuff;
        }
        Glext::GLDeleteShader(sh);
        return 0;
    }
    
    return sh;
}


uint32_t GFXEngine::LoadShader(int32_t type, const std::string &fl)
{
    FSMgr::FileHandle *f = FSMgr::iDir::openFileAlloc(fl, "rb");
    if (!f)
        return 0;

    f->seek(0, SEEK_END);
    size_t sz = f->tell();
    f->seek(0, SEEK_SET);

    char *tmp = new char[sz];
    f->read(tmp, sz);

    std::string b;
    b.assign(tmp, sz);

    delete[] tmp;

    delete f;
    
    return CompileShader(type, b);
}

// Offscreen render target (gfx.h UpdateRenderTarget). GL entry points by address: the
// multisample storage and the blit are GL 3.0 (the legacy 2.1 path may lack them: no target then).
typedef void (APIENTRY *PfnRtBlit)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
typedef void (APIENTRY *PfnRtMsStorage)(GLenum, GLsizei, GLenum, GLsizei, GLsizei);
typedef void (APIENTRY *PfnRtDel)(GLsizei, const GLuint *);
static PfnRtBlit s_rtBlit = NULL;
static PfnRtMsStorage s_rtMsStorage = NULL;
static PfnRtDel s_rtDelFbo = NULL, s_rtDelRbo = NULL;

void GFXEngine::FreeRenderTarget()
{
    if ( s_rtDelFbo )
    {
        if ( _rtResolveFbo && _rtResolveFbo != _rtFbo )
            s_rtDelFbo(1, &_rtResolveFbo);
        if ( _rtFbo )
            s_rtDelFbo(1, &_rtFbo);
    }
    if ( s_rtDelRbo )
    {
        if ( _rtColor )
            s_rtDelRbo(1, &_rtColor);
        if ( _rtDepth )
            s_rtDelRbo(1, &_rtDepth);
    }
    if ( _rtResolveTex )
        glDeleteTextures(1, &_rtResolveTex);
    _rtFbo = _rtColor = _rtDepth = _rtResolveFbo = _rtResolveTex = 0;
    _rtSamples = 0;
    _rtSize = Common::Point();
}

void GFXEngine::UpdateRenderTarget(const GfxMode &mode)
{
#if defined(__ANDROID__) || defined(UA_GLES)
    (void)mode;
#else
    if ( _vrMode )
        return;
    const Common::Point d = System::DrawableSize();
    // a high-DPI drawable that only the native choice asked for, with another size in a mission (a
    // stale choice: another profile, a fallback): drawn at window-unit size, no extra cost until the
    // restart that drops it. The menus keep their own size and are drawn into the drawable.
    const bool staleOnly = _layoutMission && System::NativeApplied() && !System::HighDpiSetting() && !mode.native;
    DisplayModes::Size want = DisplayModes::RenderSize(DisplayModes::Size(d.x, d.y), DisplayModes::Size(mode.w, mode.h),
                                                       mode.native, staleOnly, System::PixelRatio());
    if ( const char *e = getenv("UA_RENDER_TARGET") )   // test aid: 0 = always the drawable
        if ( e[0] == '0' )
            want = DisplayModes::Size();
    if ( want.Valid() && _rtFbo && _rtSize == Common::Point(want.w, want.h) )
        return;
    const bool wasOn = _rtFbo != 0;
    if ( _rtFbo )
    {
        Glext::GLBindFramebuffer(GL_FRAMEBUFFER, 0);
        FreeRenderTarget();
        System::SetRenderSize(Common::Point(), NULL);
    }
    if ( !want.Valid() )
    {
        if ( wasOn )
            printf("display: drawing into the %dx%d drawable again\n", d.x, d.y);
        return;
    }
    if ( !s_rtBlit )
    {
        s_rtBlit = (PfnRtBlit)UA_GL_GetProcAddress("glBlitFramebuffer");
        s_rtMsStorage = (PfnRtMsStorage)UA_GL_GetProcAddress("glRenderbufferStorageMultisample");
        s_rtDelFbo = (PfnRtDel)UA_GL_GetProcAddress("glDeleteFramebuffers");
        s_rtDelRbo = (PfnRtDel)UA_GL_GetProcAddress("glDeleteRenderbuffers");
    }
    if ( !s_rtBlit || !s_rtMsStorage || !s_rtDelFbo || !s_rtDelRbo || !Glext::GLGenFramebuffers || !Glext::GLGenRenderbuffers )
    {
        printf("display: no offscreen target on this GL (%dx%d drawn into the %dx%d drawable)\n", want.w, want.h, d.x, d.y);
        return;
    }
    while ( glGetError() != GL_NO_ERROR ) {}
    int samples = System::IniConf::GfxMSAA.Get<int32_t>();
    GLint maxSamples = 0;
    glGetIntegerv(GL_MAX_SAMPLES, &maxSamples);
    samples = samples > 1 ? std::min(samples, (int)maxSamples) : 0;
    if ( samples < 2 )
        samples = 0;

    // the picture the window shows: a plain texture (also the colour target without multisampling)
    glGenTextures(1, &_rtResolveTex);
    glBindTexture(GL_TEXTURE_2D, _rtResolveTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    TexImageNoData(GL_RGBA8, want.w, want.h, GL_RGBA, GL_UNSIGNED_BYTE);   // a render target: fully drawn / resolved before it is shown
    glBindTexture(GL_TEXTURE_2D, 0);

    Glext::GLGenFramebuffers(1, &_rtFbo);
    Glext::GLBindFramebuffer(GL_FRAMEBUFFER, _rtFbo);
    Glext::GLGenRenderbuffers(1, &_rtDepth);
    Glext::GLBindRenderbuffer(GL_RENDERBUFFER, _rtDepth);
    if ( samples )
        s_rtMsStorage(GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT24, want.w, want.h);
    else
        Glext::GLRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, want.w, want.h);
    Glext::GLFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, _rtDepth);
    if ( samples )
    {
        Glext::GLGenRenderbuffers(1, &_rtColor);
        Glext::GLBindRenderbuffer(GL_RENDERBUFFER, _rtColor);
        s_rtMsStorage(GL_RENDERBUFFER, samples, GL_RGBA8, want.w, want.h);
        Glext::GLFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, _rtColor);
    }
    else
        Glext::GLFrameBufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, _rtResolveTex, 0);
    Glext::GLBindRenderbuffer(GL_RENDERBUFFER, 0);
    bool ok = Glext::GLCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if ( ok && samples )
    {
        Glext::GLGenFramebuffers(1, &_rtResolveFbo);
        Glext::GLBindFramebuffer(GL_FRAMEBUFFER, _rtResolveFbo);
        Glext::GLFrameBufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, _rtResolveTex, 0);
        ok = Glext::GLCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }
    else
        _rtResolveFbo = _rtFbo;
    ok = ok && glGetError() == GL_NO_ERROR;
    if ( !ok )
    {
        Glext::GLBindFramebuffer(GL_FRAMEBUFFER, 0);
        FreeRenderTarget();
        printf("display: the %dx%d offscreen target could not be made: drawn into the %dx%d drawable\n", want.w, want.h, d.x, d.y);
        return;
    }
    _rtSamples = samples;
    _rtSize = Common::Point(want.w, want.h);
    Glext::GLBindFramebuffer(GL_FRAMEBUFFER, _rtFbo);
    glViewport(0, 0, want.w, want.h);
    System::SetRenderSize(_rtSize, &PresentRenderTargetCb);
    printf("display: drawing at %dx%d (%s) into an offscreen target, shown on the %dx%d drawable (MSAA %d)\n", want.w, want.h,
           mode.native ? "the native resolution" : "window units: the native choice is not this mission's size",
           d.x, d.y, samples);
#endif
}

void GFXEngine::PresentRenderTargetCb(bool afterSwap)
{
    Instance.PresentRenderTarget(afterSwap);
}

// Before the swap (afterSwap false): the frame resolved and drawn over the window's framebuffer, which is left
// bound for the swap (System::Flip). After the swap: the target, its viewport and scissor bound again for the next
// frame. A macOS swap with the target still bound left the window showing the last frame drawn without it.
void GFXEngine::PresentRenderTarget(bool afterSwap)
{
    if ( !_rtFbo )
        return;
    if ( afterSwap )
    {
        Glext::GLBindFramebuffer(GL_FRAMEBUFFER, _rtFbo);
        glViewport(_rtPresentVp[0], _rtPresentVp[1], _rtPresentVp[2], _rtPresentVp[3]);
        if ( _rtPresentScissor )
            glEnable(GL_SCISSOR_TEST);
        return;
    }
    glGetIntegerv(GL_VIEWPORT, _rtPresentVp);
    _rtPresentScissor = glIsEnabled(GL_SCISSOR_TEST) != GL_FALSE;
    glDisable(GL_SCISSOR_TEST);
    if ( _rtSamples )
    {
        Glext::GLBindFramebuffer(GL_READ_FRAMEBUFFER, _rtFbo);
        Glext::GLBindFramebuffer(GL_DRAW_FRAMEBUFFER, _rtResolveFbo);
        s_rtBlit(0, 0, _rtSize.x, _rtSize.y, 0, 0, _rtSize.x, _rtSize.y, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    // the window's framebuffer may be multisampled (no blit into it): a textured quad over all of it
    Glext::GLBindFramebuffer(GL_FRAMEBUFFER, 0);
    const Common::Point d = System::DrawableSize();
    glViewport(0, 0, d.x, d.y);
    DrawTextureQuad(_rtResolveTex);
    {
        // test aid: UA_RT_PROBE=<frame> compares the window's picture with the offscreen frame once (mean
        // colour of a centre patch in each), proving the present shows the frame. Inert unless set.
        static int probeAt = -2, frames = 0;
        if ( probeAt == -2 )
        {
            const char *e = getenv("UA_RT_PROBE");
            probeAt = e ? atoi(e) : -1;
        }
        if ( probeAt > 0 && ++frames == probeAt )
        {
            const int pw = 64, ph = 64;
            std::vector<uint8_t> a(pw * ph * 4), b(pw * ph * 4);
#ifndef UA_GLES
            glReadBuffer(GL_BACK);
#endif
            glReadPixels(d.x / 2 - pw / 2, d.y / 2 - ph / 2, pw, ph, GL_RGBA, GL_UNSIGNED_BYTE, a.data());
            Glext::GLBindFramebuffer(GL_READ_FRAMEBUFFER, _rtResolveFbo);
#ifndef UA_GLES
            glReadBuffer(GL_COLOR_ATTACHMENT0);
#endif
            glReadPixels(_rtSize.x / 2 - pw / 2, _rtSize.y / 2 - ph / 2, pw, ph, GL_RGBA, GL_UNSIGNED_BYTE, b.data());
            double ma[3] = {0, 0, 0}, mb[3] = {0, 0, 0};
            for (int i = 0; i < pw * ph; i++)
                for (int c = 0; c < 3; c++)
                {
                    ma[c] += a[i * 4 + c];
                    mb[c] += b[i * 4 + c];
                }
            const double n = pw * ph;
            printf("display: present check at frame %d: window %dx%d centre mean %.1f %.1f %.1f, offscreen %dx%d centre mean %.1f %.1f %.1f\n",
                   frames, d.x, d.y, ma[0] / n, ma[1] / n, ma[2] / n, _rtSize.x, _rtSize.y, mb[0] / n, mb[1] / n, mb[2] / n);
            Glext::GLBindFramebuffer(GL_FRAMEBUFFER, 0);   // read and draw: the window's framebuffer for the swap
        }
    }
}

#ifdef UA_TEST_HOOKS
// test aid: UA_WIN_PROBE=1 checks the picture that reaches the WINDOW. After the present step and before the swap it
// reads 9 rows of the window's own back buffer (framebuffer 0) at a grid of 864 places, hashes them and, when the
// frame came from the offscreen target, compares the same places of the offscreen frame. Right after the swap it
// reads the same places of the window's FRONT buffer: equal to the back buffer read before the swap = the swap
// showed the frame. Whether the front buffer can be read at all is decided from the frames drawn straight into the
// window in the same run (menus, loading): readable when at least 30 of them were read without a GL error and 90 %
// of those showed their frame. Frames from the offscreen target never count towards that.
// Once a second (and on the first frames of each mission) it logs the hash, the present path with both sizes, the GL
// error left by the frame, the framebuffers bound at the swap and the swap counts. UA_WIN_PROBE_CHECK=<n> (default
// 90) prints one verdict per mission after n mission frames: PASS, FAIL, or NOT JUDGED when the front buffer is not
// readable (a gate treats that as a failure). UA_WIN_PROBE_DUMP=<n> writes the window's picture of mission frame n
// (every 4th pixel) as winfb_<mission>_<n>.ppm into UA_SHOT_DIR. Inert unless set.

// The grid of a d-sized window read from framebuffer fb (buffer buf, src x src pixels: scaled places). Puts back the
// read framebuffer binding, that framebuffer's read buffer and the pack alignment; false on any GL error.
static bool TestReadGrid(GLuint fb, GLenum buf, const Common::Point &src, const Common::Point &d, std::vector<uint8_t> &out,
                         int rows, int cols)
{
    out.assign((size_t)rows * cols * 3, 0);
    if ( src.x <= 0 || src.y <= 0 || d.x <= 0 || d.y <= 0 )
        return false;
    GLint prevRead = 0, prevAlign = 4;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prevRead);
    glGetIntegerv(GL_PACK_ALIGNMENT, &prevAlign);
    while ( glGetError() != GL_NO_ERROR ) {}
    Glext::GLBindFramebuffer(GL_READ_FRAMEBUFFER, fb);
#ifndef UA_GLES
    GLint prevBuf = GL_BACK;
    glGetIntegerv(GL_READ_BUFFER, &prevBuf);
    glReadBuffer(buf);
#else
    (void)buf;
#endif
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    bool ok = glGetError() == GL_NO_ERROR;
    std::vector<uint8_t> line((size_t)src.x * 4);
    for (int r = 0; ok && r < rows; r++)
    {
        const int y = d.y * (r + 1) / (rows + 1);
        const int sy = std::min(src.y - 1, (int)((int64_t)y * src.y / d.y));
        glReadPixels(0, sy, src.x, 1, GL_RGBA, GL_UNSIGNED_BYTE, line.data());
        for (int c = 0; c < cols; c++)
        {
            const int x = (int)(((int64_t)d.x * (2 * c + 1)) / (2 * cols));
            const int sx = std::min(src.x - 1, (int)((int64_t)x * src.x / d.x));
            for (int k = 0; k < 3; k++)
                out[(r * cols + c) * 3 + k] = line[(size_t)sx * 4 + k];
        }
    }
    ok = ok && glGetError() == GL_NO_ERROR;
    glPixelStorei(GL_PACK_ALIGNMENT, prevAlign);
#ifndef UA_GLES
    glReadBuffer((GLenum)prevBuf);
#endif
    Glext::GLBindFramebuffer(GL_READ_FRAMEBUFFER, prevRead);
    while ( glGetError() != GL_NO_ERROR ) {}
    return ok;
}

void GFXEngine::TestWindowProbeCb(bool presented, bool afterSwap)
{
    GFXEngine &E = Instance;
    const int rows = 9, cols = 96;
    struct S
    {
        bool init = false;
        int check = 90, dump = -1;
        uint32_t lastSec = 0, prevHash = 0, menuHash = 0;
        bool menuSeen = false, wasMission = false, verdictDone = false;
        int secFrames = 0, secChanged = 0;
        // this run: frames drawn straight into the window, front buffer read after their swap / showing the frame
        int directRead = 0, directShown = 0;
        // this mission
        int missions = 0, mFrames = 0, mPresented = 0, mChanged = 0, mMenuEq = 0, mMatch = 0, mCompared = 0;
        int mOffChecked = 0, mOffShown = 0, mDirectChecked = 0, mDirectShown = 0;
        double lastDiff = -1;
        std::vector<uint8_t> back;   // the back buffer of the frame being swapped
        bool backOk = false, lastShown = false, lastRead = false;
    };
    static S s;
    if ( !s.init )
    {
        s.init = true;
        if ( const char *e = getenv("UA_WIN_PROBE_CHECK") )
            s.check = std::max(1, atoi(e));
        if ( const char *e = getenv("UA_WIN_PROBE_DUMP") )
            s.dump = atoi(e);
    }
    const Common::Point d = System::DrawableSize();
    if ( afterSwap )
    {
        // the front buffer now: what the swap showed
        std::vector<uint8_t> front;
        s.lastRead = s.backOk && TestReadGrid(0, GL_FRONT, d, d, front, rows, cols);
        s.lastShown = false;
        if ( s.lastRead )
        {
            double sum = 0;
            for (size_t i = 0; i < front.size(); i++)
                sum += std::abs((int)front[i] - (int)s.back[i]);
            s.lastShown = sum / front.size() <= 2.0;
        }
        if ( !s.lastRead )
            return;
        if ( !presented )
        {
            s.directRead++;
            s.directShown += s.lastShown;
        }
        if ( E._layoutMission )
        {
            if ( presented )
            {
                s.mOffChecked++;
                s.mOffShown += s.lastShown;
            }
            else
            {
                s.mDirectChecked++;
                s.mDirectShown += s.lastShown;
            }
        }
        return;
    }

    const GLenum err = glGetError();   // left by the frame and its present
    while ( glGetError() != GL_NO_ERROR ) {}
    GLint drawFb = 0, readFb = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFb);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFb);
    s.backOk = false;
    if ( d.x <= 0 || d.y <= 0 )
        return;
    const bool mission = E._layoutMission;
    if ( mission && !s.wasMission )
    {
        s.missions++;
        s.mFrames = s.mPresented = s.mChanged = s.mMenuEq = s.mMatch = s.mCompared = 0;
        s.mOffChecked = s.mOffShown = s.mDirectChecked = s.mDirectShown = 0;
        s.verdictDone = false;
    }
    s.wasMission = mission;

    std::vector<uint8_t> off;
    s.backOk = TestReadGrid(0, GL_BACK, d, d, s.back, rows, cols);
    const std::vector<uint8_t> &win = s.back;
    const bool canCompare = presented && E._rtFbo && E._rtResolveFbo && E._rtSize.x > 0 &&
                            TestReadGrid(E._rtResolveFbo, GL_COLOR_ATTACHMENT0, E._rtSize, d, off, rows, cols);
    uint32_t h = 2166136261u;
    double mean[3] = {0, 0, 0};
    for (size_t i = 0; i < win.size(); i++)
    {
        h = (h ^ win[i]) * 16777619u;
        mean[i % 3] += win[i];
    }
    const double n = rows * cols;
    double diff = -1;
    if ( canCompare && s.backOk )
    {
        double sum = 0;
        for (size_t i = 0; i < win.size(); i++)
            sum += std::abs((int)win[i] - (int)off[i]);
        diff = sum / win.size();
    }
    if ( s.dump >= 0 && mission && s.mFrames + 1 == s.dump )
    {
        // the whole window picture, every 4th pixel
        const int sw = d.x / 4, sh = d.y / 4;
        std::vector<uint8_t> full((size_t)d.x * d.y * 4);
        GLint prevAlign = 4;
        glGetIntegerv(GL_PACK_ALIGNMENT, &prevAlign);
        Glext::GLBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
#ifndef UA_GLES
        GLint prevBuf = GL_BACK;
        glGetIntegerv(GL_READ_BUFFER, &prevBuf);
        glReadBuffer(GL_BACK);
#endif
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glReadPixels(0, 0, d.x, d.y, GL_RGBA, GL_UNSIGNED_BYTE, full.data());
#ifndef UA_GLES
        glReadBuffer((GLenum)prevBuf);
#endif
        glPixelStorei(GL_PACK_ALIGNMENT, prevAlign);
        Glext::GLBindFramebuffer(GL_READ_FRAMEBUFFER, readFb);
        const bool ok = glGetError() == GL_NO_ERROR;
        while ( glGetError() != GL_NO_ERROR ) {}
        const char *dir = getenv("UA_SHOT_DIR");
        const std::string path = fmt::sprintf("%s/winfb_%d_%d.ppm", dir ? dir : ".", s.missions, s.dump);
        FILE *f = ok ? fopen(path.c_str(), "wb") : NULL;
        if ( f )
        {
            fprintf(f, "P6\n%d %d\n255\n", sw, sh);
            for (int y = sh - 1; y >= 0; y--)
                for (int x = 0; x < sw; x++)
                    fwrite(&full[((size_t)(y * 4) * d.x + x * 4) * 4], 1, 3, f);
            fclose(f);
            printf("winprobe: window picture of mission %d frame %d written (%dx%d of %dx%d): %s\n", s.missions, s.dump, sw,
                   sh, d.x, d.y, path.c_str());
        }
        else
            printf("winprobe: window picture of mission %d frame %d not written (%s)\n", s.missions, s.dump,
                   ok ? "file" : "read failed");
    }

    const bool changed = h != s.prevHash;
    const bool menuEq = s.menuSeen && h == s.menuHash;
    s.prevHash = h;
    if ( !mission && s.backOk )
    {
        s.menuHash = h;
        s.menuSeen = true;
    }
    s.secFrames++;
    s.secChanged += changed;
    if ( mission )
    {
        s.mFrames++;
        s.mPresented += presented;
        s.mChanged += changed;
        s.mMenuEq += menuEq;
        if ( diff >= 0 )
        {
            s.mCompared++;
            s.mMatch += diff <= 12.0;
        }
        s.lastDiff = diff;
    }
    const std::string path = presented ? fmt::sprintf("offscreen %dx%d (MSAA %d) -> window %dx%d", E._rtSize.x, E._rtSize.y,
                                                     E._rtSamples, d.x, d.y)
                                       : fmt::sprintf("direct into the window %dx%d", d.x, d.y);
    const uint32_t now = SDL_GetTicks();
    if ( (mission && s.mFrames <= 3) || now - s.lastSec >= 1000 )
    {
        // the swap counts are those of the frames before this one (this frame's swap comes after the line)
        printf("winprobe: %s frame%s %d: window hash %08x%s changed %s (%d of %d this second), equals last menu %s%s, mean %.0f %.0f %.0f, "
               "%s, offscreen diff %s, GL error 0x%x, at swap draw fb %d read fb %d, front after swap = back before: last %s, "
               "direct frames %d of %d shown, this mission's offscreen swaps %d of %d shown\n",
               mission ? "mission" : "menu", mission ? "" : "s", mission ? s.mFrames : s.secFrames, h, s.backOk ? "" : " (read failed)",
               changed ? "yes" : "no", s.secChanged, s.secFrames, menuEq ? "YES" : "no",
               mission ? fmt::sprintf(" (%d of %d mission frames)", s.mMenuEq, s.mFrames).c_str() : "", mean[0] / n, mean[1] / n,
               mean[2] / n, path.c_str(), diff >= 0 ? fmt::sprintf("%.1f", diff).c_str() : "-", err, drawFb, readFb,
               s.lastRead ? (s.lastShown ? "yes" : "no") : "not read", s.directShown, s.directRead, s.mOffShown, s.mOffChecked);
        if ( now - s.lastSec >= 1000 )
        {
            s.lastSec = now;
            s.secFrames = s.secChanged = 0;
        }
    }
    if ( mission && !s.verdictDone && s.mFrames >= s.check )
    {
        s.verdictDone = true;
        // readable: proven by frames drawn straight into the window in this run, never by offscreen ones
        const bool readable = s.directRead >= 30 && s.directShown * 10 >= s.directRead * 9;
        const bool okMenu = s.mMenuEq <= 2;
        // offscreen frames: each compared with the offscreen frame and each swap read; direct frames: their swaps
        const bool okOff = s.mPresented == 0 || (s.mCompared == s.mPresented && s.mMatch * 10 >= s.mCompared * 9);
        const int checked = s.mPresented ? s.mOffChecked : s.mDirectChecked;
        const int shown = s.mPresented ? s.mOffShown : s.mDirectShown;
        const int want = s.mPresented ? s.mPresented : s.mFrames - s.mPresented;
        const bool okSwap = checked > 0 && checked >= want - 1 && shown * 10 >= checked * 9;
        const char *verdict = !readable ? "NOT JUDGED" : ((okMenu && okOff && okSwap) ? "PASS" : "FAIL");
        printf("winprobe: CHECK mission %d window picture %s: %d frames, %d from the offscreen target, changed in %d, equal to "
               "the last menu picture in %d, matching the offscreen frame in %d of %d compared (last diff %.1f), swap shown in %d of "
               "%d checked %s frames, front buffer readable %s (%d of %d direct frames of this run shown)\n", s.missions, verdict,
               s.mFrames, s.mPresented, s.mChanged, s.mMenuEq, s.mMatch, s.mCompared, s.lastDiff, shown, checked,
               s.mPresented ? "offscreen" : "direct", readable ? "yes" : "NO", s.directShown, s.directRead);
    }
    fflush(stdout);
}
#endif

void GFXEngine::BindFrameForRead()
{
    if ( !_rtFbo )
        return;
    if ( _rtSamples )
    {
        Glext::GLBindFramebuffer(GL_READ_FRAMEBUFFER, _rtFbo);
        Glext::GLBindFramebuffer(GL_DRAW_FRAMEBUFFER, _rtResolveFbo);
        s_rtBlit(0, 0, _rtSize.x, _rtSize.y, 0, 0, _rtSize.x, _rtSize.y, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        Glext::GLBindFramebuffer(GL_DRAW_FRAMEBUFFER, _rtFbo);
    }
    Glext::GLBindFramebuffer(GL_READ_FRAMEBUFFER, _rtResolveFbo);
#ifndef UA_GLES
    glReadBuffer(GL_COLOR_ATTACHMENT0);
#endif
}

void GFXEngine::UnbindFrameForRead()
{
    if ( _rtFbo )
        Glext::GLBindFramebuffer(GL_FRAMEBUFFER, _rtFbo);
}

// one textured quad over the whole viewport (linear filter, no blending, no depth): the offscreen target's
// present and the render scale's upscale
void GFXEngine::DrawTextureQuad(uint32_t tex)
{
    GfxStates save = _states;
    SetProjectionMatrix( mat4x4f() );
    SetModelViewMatrix( mat4x4f() );
    _states.DepthTest = false;
    _states.Zwrite = false;
    _states.AlphaBlend = false;
    _states.AlphaTest = false;
    _states.Fog = false;
    _states.AFog = false;
    _states.Tex = tex;
    _states.TexMip = false;
    _states.TexBlend = 2;
    _states.Prog = _stdShaderProg;
    _states.Shaded = true;
    _states.LinearFilter = true;
    SetRenderStates(0);
    static const std::array<TVertex, 4> vtx = {
        GFX::TVertex( vec3f(-1.0,  1.0, 0.0), tUtV(0.0, 1.0) ),
        GFX::TVertex( vec3f(-1.0, -1.0, 0.0), tUtV(0.0, 0.0) ),
        GFX::TVertex( vec3f( 1.0, -1.0, 0.0), tUtV(1.0, 0.0) ),
        GFX::TVertex( vec3f( 1.0,  1.0, 0.0), tUtV(1.0, 1.0) )
    };
    DrawVtxQuad(vtx);
    _states = save;
    SetRenderStates(0);
}

// ---------------------------------------------------------------------------
// Render scale (src/render_scale.h; Options > Graphics > ADVANCED "Render scale", gfx.txt RSCALE). A mission's
// world pass (RenderGame: sky, shadows, the queued lists, weather, glow) is drawn into a smaller target and
// scaled up (linear) into the frame before the HUD and the 2D layer are drawn on it at full size. 100 % (level 0,
// every preset): WorldPassBegin returns at its first test, nothing is made or drawn: the frame of before.
// The world target follows the frame's framebuffer (the window, the native offscreen target, or the colour
// effects' target); it is not multisampled (see WorldPassBegin). Not in VR / GLES builds (the VR runtime owns the eye
// targets).
// ---------------------------------------------------------------------------
void GFXEngine::FreeWorldTarget()
{
    if ( s_rtDelFbo )
    {
        if ( _wsResolveFbo && _wsResolveFbo != _wsFbo )
            s_rtDelFbo(1, &_wsResolveFbo);
        if ( _wsFbo )
            s_rtDelFbo(1, &_wsFbo);
    }
    if ( s_rtDelRbo )
    {
        if ( _wsColor )
            s_rtDelRbo(1, &_wsColor);
        if ( _wsDepth )
            s_rtDelRbo(1, &_wsDepth);
    }
    if ( _wsResolveTex )
        glDeleteTextures(1, &_wsResolveTex);
    _wsFbo = _wsColor = _wsDepth = _wsResolveFbo = _wsResolveTex = 0;
    _wsSamples = 0;
    _wsSize = Common::Point();
}

int GFXEngine::RenderScaleLevel()
{
    static uint32_t gen = 0;
    static int level = 0;
    if ( gen != GfxSettings::Generation() )
    {
        gen = GfxSettings::Generation();
        level = gfxLevel("RSCALE", 0);
    }
    return level;
}

// Can this context draw the render scale's world target? Framebuffer objects, the blit and their delete calls must all
// be there (the legacy GL 2.1 fallback, gfx.vbo = 0 on an old driver, may have none of them: then nothing here ever
// touches a framebuffer and the setting stays at 100 %, the row shows 100 %). Checked once, after the GL entry points.
bool GFXEngine::RenderScaleAvailable()
{
#if !UA_RSCALE_ROW
    return false;
#else
    if ( _vrMode )
        return false;
    static int avail = -1;
    if ( avail < 0 )
    {
        if ( _glext && !s_rtBlit )
        {
            s_rtBlit = (PfnRtBlit)UA_GL_GetProcAddress("glBlitFramebuffer");
            s_rtMsStorage = (PfnRtMsStorage)UA_GL_GetProcAddress("glRenderbufferStorageMultisample");
            s_rtDelFbo = (PfnRtDel)UA_GL_GetProcAddress("glDeleteFramebuffers");
            s_rtDelRbo = (PfnRtDel)UA_GL_GetProcAddress("glDeleteRenderbuffers");
        }
        avail = (_glext && Glext::GLGenFramebuffers && Glext::GLBindFramebuffer && Glext::GLGenRenderbuffers &&
                 Glext::GLBindRenderbuffer && Glext::GLRenderbufferStorage && Glext::GLFramebufferRenderbuffer &&
                 Glext::GLFrameBufferTexture2D && Glext::GLCheckFramebufferStatus && s_rtBlit && s_rtMsStorage &&
                 s_rtDelFbo && s_rtDelRbo) ? 1 : 0;
#ifdef UA_TEST_HOOKS
        if ( const char *e = getenv("UA_RSCALE_NOFBO") )   // test aid: act as a context without framebuffer objects
            if ( e[0] == '1' )
                avail = 0;
#endif
        if ( !avail )
            printf("display: render scale: this OpenGL has no framebuffer objects: the world is always drawn at 100 %%\n");
    }
    return avail == 1;
#endif
}

// the world target and its allocation state go (100 % again, a frame too small to scale, graphics teardown)
void GFXEngine::DropWorldTarget()
{
    if ( _wsFbo || _wsResolveTex )
        FreeWorldTarget();
    _wsBroken = false;
    _wsWantSamples = 0;
    _wsFormat = 0;
    _wsSize = Common::Point();
    _wsActive = false;
}

bool GFXEngine::WorldPassBegin()
{
#if !UA_RSCALE_ROW
    return false;
#else
    const int level = RenderScaleLevel();
    if ( level <= RenderScale::LEVEL_FULL || _vrMode || !RenderScaleAvailable() )
    {
        if ( _wsFbo || _wsBroken )   // back to 100 %: the target goes, the world is drawn into the frame as before
        {
            DropWorldTarget();
            printf("display: render scale 100 %%: the world is drawn at the frame's size again\n");
        }
        return false;
    }
    const Common::Point out = System::GetResolution();
    const RenderScale::Size ws = RenderScale::WorldSize(RenderScale::Size(out.x, out.y), level);
    if ( ws == RenderScale::Size(out.x, out.y) )
    {
        if ( _wsFbo || _wsBroken )   // a frame too small to scale: as at 100 %
            DropWorldTarget();
        return false;
    }
    // The world target is not multisampled (gfx.msaa still applies to the window, so the HUD keeps it): with the
    // window's 4x MSAA in the target as well, 75 % measured slower than 100 % at 3840x2160 on a tile-based GPU (an
    // offscreen multisampled target is written out to memory, the window's is not); without it 75 % / 50 % were 1.17x /
    // 1.48x the frame rate of 100 %. The linear upscale softens the edges.
    int samples = 0;
#ifdef UA_TEST_HOOKS
    {
        // test aid: UA_RSCALE_SAMPLES=<0..16> = the world target's MSAA (cost measurements). Inert unless set.
        static int envSamples = -2;
        if ( envSamples == -2 )
        {
            envSamples = -1;
            if ( const char *e = getenv("UA_RSCALE_SAMPLES") )
            {
                char *end = NULL;
                const long v = strtol(e, &end, 10);
                if ( end != e && *end == 0 && v >= 0 && v <= 16 )
                    envSamples = (int)v;
                else
                    printf("display: UA_RSCALE_SAMPLES=%s ignored (0..16)\n", e);
            }
        }
        if ( envSamples >= 0 )
            samples = envSamples;
    }
#endif
    // the frame's framebuffer now (the window, the native target, or the colour effects' floating-point target): the
    // world target takes the colour effects' format when it is the destination, so additive light above 1.0 reaches
    // the colour transform as it does at 100 %
    GLint prev = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev);
    uint32_t format = (_colorEffects && _fbo && (GLuint)prev == _fbo) ? (uint32_t)FBOTEXTYPE : (uint32_t)GL_RGBA8;
#ifdef UA_TEST_HOOKS
    {
        static int force8 = -1;   // test aid: UA_RSCALE_RGBA8=1 = always RGBA8 (shows what the float format keeps)
        if ( force8 < 0 )
        {
            const char *e = getenv("UA_RSCALE_RGBA8");
            force8 = (e && e[0] == '1') ? 1 : 0;
        }
        if ( force8 )
            format = GL_RGBA8;
    }
#endif
    if ( !_wsFbo || _wsSize != Common::Point(ws.w, ws.h) || _wsWantSamples != samples || _wsFormat != format )
    {
        if ( _wsBroken && _wsSize == Common::Point(ws.w, ws.h) && _wsWantSamples == samples && _wsFormat == format )
            return false;
        FreeWorldTarget();
        _wsBroken = false;
        _wsWantSamples = samples;
        _wsFormat = format;
        _wsSize = Common::Point(ws.w, ws.h);
        bool ok = true;
        GLint maxSamples = 0;
        glGetIntegerv(GL_MAX_SAMPLES, &maxSamples);
        int ms = samples > 1 ? std::min(samples, (int)maxSamples) : 0;
        if ( ms < 2 )
            ms = 0;
        {
            while ( glGetError() != GL_NO_ERROR ) {}
            glGenTextures(1, &_wsResolveTex);
            glBindTexture(GL_TEXTURE_2D, _wsResolveTex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            TexImageNoData(format, ws.w, ws.h, GL_RGBA, GL_UNSIGNED_BYTE);   // fully drawn / resolved before it is shown
            glBindTexture(GL_TEXTURE_2D, _lastStates.Tex);   // the state cache's texture again
            Glext::GLGenFramebuffers(1, &_wsFbo);
            Glext::GLBindFramebuffer(GL_FRAMEBUFFER, _wsFbo);
            Glext::GLGenRenderbuffers(1, &_wsDepth);
            Glext::GLBindRenderbuffer(GL_RENDERBUFFER, _wsDepth);
            if ( ms )
                s_rtMsStorage(GL_RENDERBUFFER, ms, GL_DEPTH_COMPONENT24, ws.w, ws.h);
            else
                Glext::GLRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, ws.w, ws.h);
            Glext::GLFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, _wsDepth);
            if ( ms )
            {
                Glext::GLGenRenderbuffers(1, &_wsColor);
                Glext::GLBindRenderbuffer(GL_RENDERBUFFER, _wsColor);
                s_rtMsStorage(GL_RENDERBUFFER, ms, format, ws.w, ws.h);
                Glext::GLFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, _wsColor);
            }
            else
                Glext::GLFrameBufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, _wsResolveTex, 0);
            Glext::GLBindRenderbuffer(GL_RENDERBUFFER, 0);
            ok = Glext::GLCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
            if ( ok && ms )
            {
                Glext::GLGenFramebuffers(1, &_wsResolveFbo);
                Glext::GLBindFramebuffer(GL_FRAMEBUFFER, _wsResolveFbo);
                Glext::GLFrameBufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, _wsResolveTex, 0);
                ok = Glext::GLCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
            }
            else
                _wsResolveFbo = _wsFbo;
            ok = ok && glGetError() == GL_NO_ERROR;
        }
        Glext::GLBindFramebuffer(GL_FRAMEBUFFER, prev);
        if ( !ok )
        {
            FreeWorldTarget();
            _wsBroken = true;   // not tried again until the size, MSAA or format changes
            _wsSize = Common::Point(ws.w, ws.h);
            printf("display: render scale %d %%: the %dx%d world target could not be made: drawn at the frame's size\n",
                   RenderScale::Percent(level), ws.w, ws.h);
            return false;
        }
        _wsSamples = ms;
        printf("display: render scale %d %%: the world is drawn at %dx%d (%s) and scaled up to the %dx%d frame (MSAA %d); "
               "the interface at %dx%d\n", RenderScale::Percent(level), ws.w, ws.h,
               format == (uint32_t)GL_RGBA8 ? "RGBA8" : "floating point, as the colour effects", out.x, out.y, ms, out.x, out.y);
    }
    // the frame's framebuffer and its 3D viewport (BeginFrame: the whole frame or the Aspect box) are handed back
    // at WorldPassEnd
    glGetIntegerv(GL_VIEWPORT, _wsPrevVp);
    _wsPrevFbo = prev;
    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    glDisable(GL_SCISSOR_TEST);
    Glext::GLBindFramebuffer(GL_FRAMEBUFFER, _wsFbo);
    glViewport(0, 0, ws.w, ws.h);
    glDepthMask(GL_TRUE);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDepthMask(_lastStates.Zwrite ? GL_TRUE : GL_FALSE);
    if ( scissor )
        glEnable(GL_SCISSOR_TEST);
    _wsActive = true;
    int vp[4];
    FrameViewport(vp);
    glViewport(vp[0], vp[1], vp[2], vp[3]);
    return true;
#endif
}

void GFXEngine::WorldPassEnd()
{
    if ( !_wsActive )
        return;
    _wsActive = false;
    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    glDisable(GL_SCISSOR_TEST);
    if ( _wsSamples )
    {
        Glext::GLBindFramebuffer(GL_READ_FRAMEBUFFER, _wsFbo);
        Glext::GLBindFramebuffer(GL_DRAW_FRAMEBUFFER, _wsResolveFbo);
        s_rtBlit(0, 0, _wsSize.x, _wsSize.y, 0, 0, _wsSize.x, _wsSize.y, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    // the world over the whole frame (the Aspect box's bars are the target's cleared black, as the frame's)
    Glext::GLBindFramebuffer(GL_FRAMEBUFFER, _wsPrevFbo);
    const Common::Point out = System::GetResolution();
    glViewport(0, 0, out.x, out.y);
    DrawTextureQuad(_wsResolveTex);
    glViewport(_wsPrevVp[0], _wsPrevVp[1], _wsPrevVp[2], _wsPrevVp[3]);
    if ( scissor )
        glEnable(GL_SCISSOR_TEST);
}

Common::Point GFXEngine::FrameTargetSize()
{
    return _wsActive ? _wsSize : System::GetResolution();
}

bool GFXEngine::FrameViewport(int vp[4])
{
    const Common::Point out = System::GetResolution();
    vp[0] = 0;
    vp[1] = 0;
    vp[2] = out.x;
    vp[3] = out.y;
    bool boxed = false;
    if ( FrameBoxed() )
    {
        int bx, by, bw, bh;
        FrameBox(&bx, &by, &bw, &bh);
        if ( bw != out.x || bh != out.y )
        {
            vp[0] = bx; vp[1] = out.y - by - bh; vp[2] = bw; vp[3] = bh;   // GL counts y from the bottom
            boxed = true;
        }
    }
    if ( _wsActive )
    {
        const RenderScale::Size o(out.x, out.y), w(_wsSize.x, _wsSize.y);
        RenderScale::ScaleRect(o, w, vp[0], vp[1], vp[2], vp[3], &vp[0], &vp[1], &vp[2], &vp[3]);
    }
    return boxed;
}

void GFXEngine::DrawFBO()
{
    GfxStates save = _states;
    
    Common::Point scrSz = System::GetResolution();
    glViewport(0, 0, scrSz.x, scrSz.y);
        
    SetProjectionMatrix( mat4x4f() );
    SetModelViewMatrix( mat4x4f() );
    
    _states.DepthTest = false;
    _states.Zwrite = false;
    _states.AlphaBlend = true;
    
    if (_fboBlend == 0)
    {
        _states.SrcBlend = GL_ONE;
        _states.DstBlend = GL_ONE_MINUS_SRC_ALPHA;
    }
    else if (_fboBlend == 1)
    {
        _states.SrcBlend = GL_SRC_ALPHA;
        _states.DstBlend = GL_ONE_MINUS_SRC_ALPHA;
    }
    
    _states.Tex = _fboTex;
    _states.TexMip = false;
    _states.TexBlend = 2;
    _states.Prog = _colorEffectsShaderProg;
    
    _states.AlphaTest = false;
    _states.Shaded = true;
    _states.LinearFilter = true;

    // Apply texture and program
    SetRenderStates(0);
    
    if (_colorEffectsShaderProg.NormLoc >= 0)
        Glext::GLUniform3f(_colorEffectsShaderProg.NormLoc, _normClr.x, _normClr.y, _normClr.z);
    
    if (_colorEffectsShaderProg.InvLoc >= 0)
        Glext::GLUniform3f(_colorEffectsShaderProg.InvLoc, _invClr.x, _invClr.y, _invClr.z);
    
    if (_colorEffectsShaderProg.RandLoc >= 0)
        Glext::GLUniform1i(_colorEffectsShaderProg.RandLoc, rand());
    
    if (_colorEffectsShaderProg.ScrSizeLoc >= 0)
        Glext::GLUniform2i(_colorEffectsShaderProg.ScrSizeLoc, scrSz.x, scrSz.y);
    
    if (_colorEffectsShaderProg.MillisecsLoc >= 0)
        Glext::GLUniform1i(_colorEffectsShaderProg.MillisecsLoc, SDL_GetTicks());
    
    static std::array<TVertex, 4> vtx = {
        GFX::TVertex( vec3f(-1.0,  1.0, 0.0), tUtV(0.0, 1.0) ),
        GFX::TVertex( vec3f(-1.0, -1.0, 0.0), tUtV(0.0, 0.0) ),
        GFX::TVertex( vec3f( 1.0, -1.0, 0.0), tUtV(1.0, 0.0) ),
        GFX::TVertex( vec3f( 1.0,  1.0, 0.0), tUtV(1.0, 1.0) )
    };
    
    DrawVtxQuad(vtx);
    
    _states = save;
}
 
void GFXEngine::SetFBOBlending(int mode)
{
    _fboBlend = mode;
}

void GFXEngine::UpdateFBOSizes()
{
    if (_colorEffects)
    {
        Common::Point scrSz = System::GetResolution();

        _states.Tex = _fboTex;
        _states.TexMip = false;
        SetRenderStates(0);

        TexImageNoData(FBOTEXTYPE, scrSz.x, scrSz.y, GL_RGBA, GL_UNSIGNED_BYTE);

        Glext::GLBindRenderbuffer(GL_RENDERBUFFER, _fbod);
        Glext::GLRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, scrSz.x, scrSz.y);
        Glext::GLBindRenderbuffer(GL_RENDERBUFFER, 0);
    }
}

SDL_Color GFXEngine::Color(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    SDL_Color tmp;
    tmp.a = a;
    tmp.r = r;
    tmp.g = g;
    tmp.b = b;
    return tmp;
}

bool GFXEngine::ColorCmp(const SDL_Color &a, const SDL_Color &b)
{
    if (a.a != b.a || a.r != b.r || a.g != b.g || a.b != b.b)
        return false;
    return true;
}

float GFXEngine::GetColorEffectPower(int id)
{
    int32_t pwr = 0;
    switch(id)
    {
        default:
        case 0:
            return 1.0;
        
        case 1:
            pwr = System::IniConf::GfxColorEffPower1.Get<int32_t>();
            break;
        
        case 2:
            pwr = System::IniConf::GfxColorEffPower2.Get<int32_t>();
            break;
        
        case 3:
            pwr = System::IniConf::GfxColorEffPower3.Get<int32_t>();
            break;
        
        case 4:
            pwr = System::IniConf::GfxColorEffPower4.Get<int32_t>();
            break;
            
        case 5:
            pwr = System::IniConf::GfxColorEffPower5.Get<int32_t>();
            break;
            
        case 6:
            pwr = System::IniConf::GfxColorEffPower6.Get<int32_t>();
            break;
            
        case 7:
            pwr = System::IniConf::GfxColorEffPower7.Get<int32_t>();
            break;
    }
    
    if (pwr < 0)
        pwr = 0;
    
    if (pwr > 100)
        pwr = 100;
    
    return (float)pwr / 100.0;
}

// ---------------------------------------------------------------------------
// 2D letterbox (gfx.ui_letterbox / UA_UI_LETTERBOX, off by default)
//
// The 2D layer is authored 4:3 and the port stretches it over whatever shape
// the drawable is, so on a widescreen panel every icon, gauge and map cursor is
// horizontally fat. This draws the 2D quads aspect-correct instead, with bars
// where the shapes disagree. Off by default because it changes the framing the
// port has always had - and because in a LEVEL only the 2D layer is boxed: the
// 3D world still fills the drawable, so the HUD frame stops sitting on the
// screen edge. It is unambiguously right for the shell, a taste call in-game.
//
// Everything else - the software surface, layout, hit-testing in logical
// pixels - is untouched; only the final quad's extent and the inverse mapping
// used for the mouse know about the bars.
// ---------------------------------------------------------------------------
bool GFXEngine::UiLetterbox()
{
    if ( !_uiLetterboxResolved )
    {
        _uiLetterboxResolved = true;
        _uiLetterbox = System::IniConf::GfxUiLetterbox.Get<bool>();

        if ( const char *ev = getenv("UA_UI_LETTERBOX") )
            _uiLetterbox = ( ev[0] && ev[0] != '0' );
    }

    return _uiLetterbox;
}

// ---------------------------------------------------------------------------
// Screen-fit settings: Aspect + Interface size (maths in src/display_layout.h).
// Both only change the logical 2D size (LayoutLogical, applied by SetResolution)
// and the box the frame is drawn into (FrameBox: 3D viewport, 2D quad, text
// layer and the mouse mapping all use it, so the HUD stays on the 3D world).
// Defaults (Aspect AUTO, Interface AUTO) return the old logical size and the whole drawable, except the
// menus on a screen wider than 1.8:1 (a centred 4:3 box). A pointer in a box's bars reaches nothing
// (PointerInBar, used by the SDL mouse events in winp.cpp).
// Never in VR (the VR layer owns the 2D panel and its size); the Quest / phone keep STRETCH as the default.
// Env overrides for tests: UA_ASPECT=auto|stretch|keep43|fill, UA_UI_SIZE=auto|1|1.5|2|3,
// UA_TV_MODE=on|off.
// ---------------------------------------------------------------------------
void GFXEngine::ResolveDisplayLayoutEnv()
{
    if ( const char *a = getenv("UA_ASPECT") )
        _aspectMode = DisplayLayout::ParseAspect(a);
    if ( const char *u = getenv("UA_UI_SIZE") )
        _uiSizeSel = DisplayLayout::ParseUiSize(u);
    if ( const char *t = getenv("UA_TV_MODE") )
        _tvSel = DisplayLayout::ParseTvMode(t);
}

// TV mode on / off (profile, Options). The menus' box changes at once (the 3D aspect
// correction and the text layer follow it); a mission takes the new interface size at its
// next start, like Interface size.
void GFXEngine::SetTvMode(bool on)
{
    const bool was = TvMode();
    _tvPlayer = on;
    _tvSel = on;
    ResolveDisplayLayoutEnv();
    if ( TvMode() == was )
        return;
    UpdateAspectCorrection();
    _textForDrawable = Common::Point(0, 0);
    if ( ScreenSurface )
        RecreateTextSurface();
}

bool GFXEngine::TvMode()
{
#ifdef __ANDROID__
    return false;
#else
    return _tvSel && !_vrMode;
#endif
}

bool GFXEngine::FrameBoxed()
{
    return AspectMode() != DisplayLayout::ASPECT_STRETCH || TvMode();
}

void GFXEngine::SetDisplayLayout(int aspect, int uiSize)
{
    _aspectMode = (aspect >= 0 && aspect < DisplayLayout::ASPECT_COUNT) ? aspect : DisplayLayout::ASPECT_STRETCH;
#ifdef __ANDROID__
    if ( _aspectMode == DisplayLayout::ASPECT_AUTO )
        _aspectMode = DisplayLayout::ASPECT_STRETCH;   // the Quest / phone keep STRETCH as the untouched value
#endif
    _uiSizeSel = (uiSize >= 0 && uiSize < DisplayLayout::UISIZE_COUNT) ? uiSize : DisplayLayout::UISIZE_AUTO;
    _aspectPlayer = _aspectMode;   // what the profile saves (never an env override)
    _uiSizePlayer = _uiSizeSel;
    const int oldAspect = _aspectApplied;
    ResolveDisplayLayoutEnv();
    _aspectApplied = _aspectMode;
    // The box may change at once (menus): the 3D aspect correction and the text
    // layer (sized to the box) follow it.
    UpdateAspectCorrection();
    if ( oldAspect != _aspectMode && ScreenSurface )
        RecreateTextSurface();
}

int GFXEngine::AspectMode()
{
    if ( _vrMode )
        return DisplayLayout::ASPECT_STRETCH;
#ifdef __ANDROID__
    return _aspectMode == DisplayLayout::ASPECT_AUTO ? (int)DisplayLayout::ASPECT_STRETCH : _aspectMode;   // as in 22868e5
#endif
    // AUTO (not chosen): STRETCH, but the menus keep their shape on a screen wider than 16:9, and in the Reforged
    // look this run started with on any screen wider than 4:3 (TV mode too: the box sits inside the safe area)
    const Common::Point drw = System::GetResolution();
    return DisplayLayout::EffectiveAspect(_aspectMode, DisplayLayout::Size(drw.x, drw.y), _layoutMission,
                                          !_layoutMission && GfxSettings::StartLookReforged());
}

int GFXEngine::UiSizeSetting()
{
    return _vrMode ? (int)DisplayLayout::UISIZE_AUTO : _uiSizeSel;
}

Common::Point GFXEngine::LayoutLogical(const GfxMode &picked, bool mission)
{
    const Common::Point drw = System::GetResolution();
    DisplayLayout::Size l = DisplayLayout::Logical(DisplayLayout::Size(picked.w, picked.h),
                                                   DisplayLayout::Size(drw.x, drw.y),
                                                   AspectMode(), UiSizeSetting(), mission, TvMode());
    // A logical size whose UI surface would not fit even at 2x (texture limit / budget) is
    // shrunk, keeping its shape, so the dirty-tile path stays in use (MaxTextureSize needs
    // the GL context, which exists whenever a resolution is set).
    ResolveUiScale();
    l = DisplayLayout::CapLogicalForBacking(l, _uiScaleWant, MaxTextureSize(), kUiBackingBudget);
    return Common::Point(l.w, l.h);
}

bool GFXEngine::LayoutStale(bool mission)
{
    if ( !GfxSelectedMode )
        return false;
    return LayoutLogical(GfxSelectedMode, mission) != _resolution;
}

void GFXEngine::FrameBox(int *x, int *y, int *w, int *h)
{
    const Common::Point drw = System::GetResolution();
    DisplayLayout::Box b = DisplayLayout::FrameBox(DisplayLayout::Size(_resolution.x, _resolution.y),
                                                   DisplayLayout::Size(drw.x, drw.y), AspectMode(), _layoutMission,
                                                   TvMode());
    *x = b.x;
    *y = b.y;
    *w = b.w;
    *h = b.h;
}

// Fraction of the drawable the 2D layer covers on each axis: (1,1) when
// stretching (the classic behaviour), else <= 1 on the axis with the bars.
void GFXEngine::UiQuadExtent(float *ex, float *ey)
{
    *ex = 1.0f;
    *ey = 1.0f;

    if ( FrameBoxed() )
    {
        int bx, by, bw, bh;
        FrameBox(&bx, &by, &bw, &bh);
        const Common::Point drw = System::GetResolution();
        DisplayLayout::BoxExtent(DisplayLayout::Box(bx, by, bw, bh), DisplayLayout::Size(drw.x, drw.y), ex, ey);
        return;
    }

    if ( !UiLetterbox() )
        return;

    const Common::Point drw = System::GetResolution();
    if ( drw.x <= 0 || drw.y <= 0 || _resolution.x <= 0 || _resolution.y <= 0 )
        return;

    const double want = (double)_resolution.x / (double)_resolution.y;
    const double have = (double)drw.x / (double)drw.y;

    if ( have > want )
        *ex = (float)(want / have);      // wider drawable  -> pillars L/R
    else if ( have < want )
        *ey = (float)(have / want);      // taller drawable -> bars T/B
}

// The 2D quads' rectangle in NDC: the frame box's exact integer pixels when an aspect mode
// boxes the frame (the same origin and extent as the 3D viewport), else the legacy
// symmetric extent.
void GFXEngine::UiQuadRect(float *l, float *r, float *t, float *b)
{
    if ( FrameBoxed() )
    {
        int bx, by, bw, bh;
        FrameBox(&bx, &by, &bw, &bh);
        const Common::Point drw = System::GetResolution();
        DisplayLayout::BoxNdc(DisplayLayout::Box(bx, by, bw, bh), DisplayLayout::Size(drw.x, drw.y), l, r, t, b);
        return;
    }
    float ex, ey;
    UiQuadExtent(&ex, &ey);
    *l = -ex; *r = ex; *t = ey; *b = -ey;
}

// A drawable pixel in a black bar beside / above the boxed frame (Aspect AUTO on a wide screen, KEEP 4:3, FILL in
// the menus, TV mode's margin). Never with the frame covering the drawable (STRETCH, VR).
bool GFXEngine::PointerInBar(const Common::Point &pos)
{
    if ( !FrameBoxed() )   // the frame covers the drawable (STRETCH without TV mode's margin, VR)
        return false;
    int bx, by, bw, bh;
    FrameBox(&bx, &by, &bw, &bh);
    return !DisplayLayout::InBox(pos.x, pos.y, DisplayLayout::Box(bx, by, bw, bh));
}

Common::Point GFXEngine::ConvertPosTo2DStuff(const Common::Point &pos)
{
    Common::Point real = System::GetResolution();

    if ( FrameBoxed() )
    {
        // boxed frame: one integer transform, the one the unit tests check
        int bx, by, bw, bh, lx, ly;
        FrameBox(&bx, &by, &bw, &bh);
        DisplayLayout::ToLogical(pos.x, pos.y, DisplayLayout::Box(bx, by, bw, bh),
                                 DisplayLayout::Size(_resolution.x, _resolution.y), &lx, &ly);
        return Common::Point(lx, ly);
    }

    float ex, ey;
    UiQuadExtent(&ex, &ey);

    if (real == _resolution && ex == 1.0f && ey == 1.0f)
        return pos;

    // Undo the bars before the drawable -> logical divide, or every click in a
    // letterboxed shell lands to the right of / below the thing it hit.
    Common::Point t( pos.x, pos.y );

    if ( ex != 1.0f )
        t.x = (int)((pos.x - real.x * (1.0f - ex) * 0.5f) / ex);
    if ( ey != 1.0f )
        t.y = (int)((pos.y - real.y * (1.0f - ey) * 0.5f) / ey);

    t = Common::Point( t.x * _resolution.x / real.x,
                       t.y * _resolution.y / real.y );

    if (t.x < 0)
        t.x = 0;
    if (t.x >= _resolution.x)
        t.x = _resolution.x - 1;

    if (t.y < 0)
        t.y = 0;
    if (t.y >= _resolution.y)
        t.y = _resolution.y - 1;

    return t;
}

TMesh::TMesh(const TMesh &b)
{
    Mat = b.Mat;
    Vertexes = b.Vertexes;
    Indixes = b.Indixes;
    CoordsCache = b.CoordsCache;
    BoundBox = b.BoundBox;
    
    glDataBuf = 0;
    glIndexBuf = 0;
}

TMesh &TMesh::operator=(const TMesh& b)
{
    Mat = b.Mat;
    Vertexes = b.Vertexes;
    Indixes = b.Indixes;
    CoordsCache = b.CoordsCache;
    BoundBox = b.BoundBox;
    
    glDataBuf = 0;
    glIndexBuf = 0;
    
    return *this;
}

TMesh::~TMesh()
{
    GFX::Engine.MeshFreeVBO(this);
    
    // Just notify about still existing buffers
    if (glDataBuf || glIndexBuf)
        printf("TMesh still has buffers!\n");
}

void GFXEngine::MeshMakeVBO(TMesh *mesh)
{
    Perf::Scope perfVbo(Perf::VBO);
    if (_vbo)
    {        
        if (!mesh->glDataBuf)
            Glext::GLGenBuffers(1, &mesh->glDataBuf);
        
        if (!mesh->glIndexBuf)
            Glext::GLGenBuffers(1, &mesh->glIndexBuf);
                
        Glext::GLBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh->glIndexBuf);
        Glext::GLBufferData(GL_ELEMENT_ARRAY_BUFFER, mesh->Indixes.size() * sizeof(IndexType), mesh->Indixes.data(), GL_STATIC_DRAW);
        
        Glext::GLBindBuffer(GL_ARRAY_BUFFER, mesh->glDataBuf);
        int32_t vtxDataSz = mesh->Vertexes.size() * sizeof(TVertex);
        int32_t coordDataSz = mesh->Vertexes.size() * sizeof(tUtV);
        Glext::GLBufferData(GL_ARRAY_BUFFER, vtxDataSz + mesh->CoordsCache.size() * coordDataSz, NULL, GL_STATIC_DRAW);
        
        int32_t off = 0;
        Glext::GLBufferSubData(GL_ARRAY_BUFFER, off, vtxDataSz, mesh->Vertexes.data());
        
        off += vtxDataSz;
        for (TCoordsCache &cch : mesh->CoordsCache)
        {
            Glext::GLBufferSubData(GL_ARRAY_BUFFER, off, coordDataSz, cch.Coords.data());
            cch.BufferPos = off;
            
            off += coordDataSz;
        }
        
        Glext::GLBindBuffer(GL_ELEMENT_ARRAY_BUFFER, _lastStates.IndexBuf);
        Glext::GLBindBuffer(GL_ARRAY_BUFFER, _lastStates.DataBuf);  
    }
}

void GFXEngine::MeshFreeVBO(TMesh *mesh)
{
    if (_vbo)
    {
        if (mesh->glDataBuf)
        {
            ForgetBuffer(mesh->glDataBuf);
            Glext::GLDeleteBuffers(1, &mesh->glDataBuf);
            mesh->glDataBuf = 0;
        }
        
        if (mesh->glIndexBuf)
        {
            ForgetBuffer(mesh->glIndexBuf);
            Glext::GLDeleteBuffers(1, &mesh->glIndexBuf);
            mesh->glIndexBuf = 0;
        }
        
//        if (mesh->glVao)
//        {
//            Glext::GLDeleteVertexArrays(1, &mesh->glVao);
//            mesh->glVao = 0;
//        }
    }
}

void GFXEngine::BindVBOParameters(TShaderProg &shader)
{
    if (_vbo)
    {
        uint32_t blockIndex = Glext::GLGetUniformBlockIndex(shader.ID, "Parameters");   
        if (blockIndex != GL_INVALID_INDEX)
            Glext::GLUniformBlockBinding(shader.ID, blockIndex, _vboParamsBlockBinding);
    }
}

namespace
{
// perf: entry points the UBO ring needs (GLES 3.0 / GL 3.2 core, plus
// GL_EXT_buffer_storage for the persistent mapping), loaded on first use.
typedef void (APIENTRY *PfnBindBufferRange)(GLenum, GLuint, GLuint, GLintptr, GLsizeiptr);
typedef void *(APIENTRY *PfnFenceSync)(GLenum, GLbitfield);
typedef GLenum (APIENTRY *PfnClientWaitSync)(void *, GLbitfield, uint64_t);
typedef void (APIENTRY *PfnDeleteSync)(void *);
typedef void (APIENTRY *PfnBufferStorage)(GLenum, GLsizeiptr, const void *, GLbitfield);
typedef GLboolean (APIENTRY *PfnUnmapBuffer)(GLenum);
struct UboRingGL
{
    PfnBindBufferRange BindBufferRange = NULL;
    PfnFenceSync FenceSync = NULL;
    PfnClientWaitSync ClientWaitSync = NULL;
    PfnDeleteSync DeleteSync = NULL;
    PfnBufferStorage BufferStorage = NULL;
    PfnUnmapBuffer UnmapBuffer = NULL;
} g_ring;

bool HasGLExtension(const char *name)
{
    typedef const GLubyte *(APIENTRY *PfnGetStringi)(GLenum, GLuint);
    PfnGetStringi getStringi = (PfnGetStringi)UA_GL_GetProcAddress("glGetStringi");
    if (!getStringi)
        return false;
    GLint n = 0;
    glGetIntegerv(0x821D /* GL_NUM_EXTENSIONS */, &n);
    for (GLint i = 0; i < n; i++)
    {
        const char *e = (const char *)getStringi(GL_EXTENSIONS, i);
        if (e && !strcmp(e, name))
            return true;
    }
    return false;
}
}

void GFXEngine::UboRingSetup()
{
    _uboRingMode = 0;
    if (!_vbo)
        return;
    // Desktop too (perf): without the ring every draw re-specifies the uniform buffer
    // (one glBufferData with the data, CommitUBOParameters), ~1,000-4,000 times a frame. On the
    // Quest that path cost ~8 ms per eye (P4 perf notes); Windows / NVIDIA players saw
    // 17-31 fps on every preset. Apple's GL handles it cheaply, so macOS keeps the old
    // path unless asked. Linux (not a shipped build) runs it as Windows does: same drivers.
    // Desktop default: the persistent map only (ARB/EXT_buffer_storage); without it the old
    // path, not the unsynchronized map (driver-dependent). UA_UBO_RING=0 off / 1 map
    // unsynchronized / 2 persistent (A/B).
    int want = 2;
    bool explicitWant = _vrMode;
    if (_vrMode)
    {
        if (const char *v = getenv("UA_VR_UBO_RING"))
            want = atoi(v);
    }
    else
    {
#ifdef __APPLE__
        want = 0;
#endif
        if (const char *v = getenv("UA_UBO_RING"))
        {
            want = atoi(v);
            explicitWant = true;
        }
    }
    if (want <= 0)
    {
        printf("gfx: %s UBO ring off: per-draw glBufferData\n", _vrMode ? "VR" : "desktop");
        return;
    }
    g_ring.BindBufferRange = (PfnBindBufferRange)UA_GL_GetProcAddress("glBindBufferRange");
    g_ring.FenceSync = (PfnFenceSync)UA_GL_GetProcAddress("glFenceSync");
    g_ring.ClientWaitSync = (PfnClientWaitSync)UA_GL_GetProcAddress("glClientWaitSync");
    g_ring.DeleteSync = (PfnDeleteSync)UA_GL_GetProcAddress("glDeleteSync");
    g_ring.UnmapBuffer = (PfnUnmapBuffer)UA_GL_GetProcAddress("glUnmapBuffer");
    if (!g_ring.BindBufferRange || !g_ring.FenceSync || !g_ring.ClientWaitSync || !g_ring.DeleteSync ||
        !g_ring.UnmapBuffer || !Glext::GLMapBufferRange)
    {
        printf("gfx: UBO ring unavailable (entry points missing)\n");
        return;
    }
    if (want >= 2)
    {
        if (HasGLExtension("GL_EXT_buffer_storage"))
            g_ring.BufferStorage = (PfnBufferStorage)UA_GL_GetProcAddress("glBufferStorageEXT");
        else if (HasGLExtension("GL_ARB_buffer_storage"))
            g_ring.BufferStorage = (PfnBufferStorage)UA_GL_GetProcAddress("glBufferStorage");
    }

    GLint align = 256;
    glGetIntegerv(0x8A34 /* GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT */, &align);
    if (align <= 0)
        align = 256;
    _uboRingStride = ((_vboParamsSize + align - 1) / align) * align;

    const GLsizeiptr total = (GLsizeiptr)kUboRingSegs * kUboRingSegSize;
    Glext::GLGenBuffers(1, &_uboRing);
    Glext::GLBindBuffer(GL_UNIFORM_BUFFER, _uboRing);
    while (glGetError() != GL_NO_ERROR) {}
    if (g_ring.BufferStorage)
    {
        const GLbitfield fl = 0x0002 /* MAP_WRITE */ | 0x0040 /* PERSISTENT */ | 0x0080 /* COHERENT */;
        g_ring.BufferStorage(GL_UNIFORM_BUFFER, total, NULL, fl);
        if (glGetError() == GL_NO_ERROR)
            _uboRingPtr = (uint8_t *)Glext::GLMapBufferRange(GL_UNIFORM_BUFFER, 0, total, fl);
        if (_uboRingPtr)
            _uboRingMode = 2;
        else
        {   // immutable storage cannot be re-specified: start over with a new buffer
            Glext::GLDeleteBuffers(1, &_uboRing);
            Glext::GLGenBuffers(1, &_uboRing);
            Glext::GLBindBuffer(GL_UNIFORM_BUFFER, _uboRing);
        }
    }
    if (_uboRingMode != 2 && !explicitWant)
    {
        // desktop default without buffer storage: the old per-draw path
        Glext::GLDeleteBuffers(1, &_uboRing);
        _uboRing = 0;
        Glext::GLBindBuffer(GL_UNIFORM_BUFFER, _vboParams);
        printf("gfx: desktop UBO ring off (no buffer storage): per-draw glBufferData\n");
        return;
    }
    if (_uboRingMode != 2)
    {
        Glext::GLBufferData(GL_UNIFORM_BUFFER, total, NULL, GL_DYNAMIC_DRAW);
        _uboRingMode = glGetError() == GL_NO_ERROR ? 1 : 0;
    }
    if (!_uboRingMode)
    {
        Glext::GLDeleteBuffers(1, &_uboRing);
        _uboRing = 0;
    }
    Glext::GLBindBuffer(GL_UNIFORM_BUFFER, _vboParams);
    printf("gfx: %s UBO ring mode %d (%s), stride %d, %d x %d KB\n", _vrMode ? "VR" : "desktop", _uboRingMode,
           _uboRingMode == 2 ? "persistent map" : (_uboRingMode == 1 ? "map unsynchronized" : "off"),
           _uboRingStride, kUboRingSegs, kUboRingSegSize >> 10);
}

void GFXEngine::VRFrameBoundary()
{
    if (_uboRingMode <= 0)
        return;
    // A segment skipped last time (fence not signalled) still holds its old fence:
    // the new fence comes later in the stream and covers that work too.
    if (_uboRingFence[_uboRingSeg])
        g_ring.DeleteSync(_uboRingFence[_uboRingSeg]);
    _uboRingFence[_uboRingSeg] = g_ring.FenceSync(0x9117 /* GL_SYNC_GPU_COMMANDS_COMPLETE */, 0);
    _uboRingSeg = (_uboRingSeg + 1) % kUboRingSegs;
    _uboRingOff = 0;
    if (void *f = _uboRingFence[_uboRingSeg])
    {
        // Normally long signalled (two frames ago); bounded wait otherwise. Reuse the
        // segment only once the GPU is done with it: on timeout / failure keep the
        // fence and send this frame's blocks down the ordinary UBO path (ring miss).
        const GLenum r = g_ring.ClientWaitSync(f, 0x1 /* SYNC_FLUSH_COMMANDS_BIT */, 100000000ull);
        if (r == 0x911A /* ALREADY_SIGNALED */ || r == 0x911C /* CONDITION_SATISFIED */)
        {
            g_ring.DeleteSync(f);
            _uboRingFence[_uboRingSeg] = NULL;
        }
        else
            _uboRingOff = kUboRingSegSize;
    }
}

void GFXEngine::CommitUBOParameters()
{
    if (_vbo && _vboStatesChanged)
    {
        _vboStatesChanged = false;
        _statUbo++;

        if (_uboRingMode < 0)
            UboRingSetup();
        if (_uboRingMode > 0 && _uboRingOff + _uboRingStride <= kUboRingSegSize)
        {
            const GLintptr off = (GLintptr)_uboRingSeg * kUboRingSegSize + _uboRingOff;
            _uboRingOff += _uboRingStride;
            bool ok = true;
            if (_uboRingMode == 2)
                memcpy(_uboRingPtr + off, &_vboStatesBlock, _vboParamsSize);
            else
            {
                Glext::GLBindBuffer(GL_UNIFORM_BUFFER, _uboRing);
                void *p = Glext::GLMapBufferRange(GL_UNIFORM_BUFFER, off, _vboParamsSize,
                                                  0x0002 /* WRITE */ | 0x0004 /* INVALIDATE_RANGE */ | 0x0020 /* UNSYNCHRONIZED */);
                if (p)
                {
                    memcpy(p, &_vboStatesBlock, _vboParamsSize);
                    g_ring.UnmapBuffer(GL_UNIFORM_BUFFER);
                }
                else
                    ok = false;
            }
            if (ok)
            {
                g_ring.BindBufferRange(GL_UNIFORM_BUFFER, _vboParamsBlockBinding, _uboRing, off, _vboParamsSize);
                _uboRingBound = true;
                return;
            }
        }
        if (_uboRingMode > 0)
            _statUboOverflow++;
        if (_uboRingBound)
        {
            Glext::GLBindBufferBase(GL_UNIFORM_BUFFER, _vboParamsBlockBinding, _vboParams);
            _uboRingBound = false;
        }
        
        Glext::GLBindBuffer(GL_UNIFORM_BUFFER, _vboParams);
        
        // One call re-specifies (orphans) the whole store and fills it. There used to be
        // a separate orphan call with NULL first; dropping it measured faster on macOS
        // (M2 Pro, level 20 Ultra median frame -5 %) and the same on an RTX 3070 with the
        // ring forced off. Other drivers were not measured.
        Glext::GLBufferData(GL_UNIFORM_BUFFER, _vboParamsSize, &_vboStatesBlock, GL_STREAM_DRAW);
    }
}

void GFXEngine::SetProjectionMatrix(const mat4x4f &mat)
{
    mat4x4f tmp = mat.Transpose();
    if (_vbo)
    {
        _vboStatesBlock.Proj = tmp;
        _vboStatesChanged = true;
    }
#ifndef UA_GLES
    else
    {
        glMatrixMode(GL_PROJECTION);
        glLoadMatrixf(&tmp.m00);
    }
#endif
}

void GFXEngine::SetModelViewMatrix(const mat4x4f &mat)
{
    mat4x4f tmp = mat.Transpose();
    if (_vbo)
    {
        _vboStatesBlock.View = tmp;
        _vboStatesChanged = true;
    }
#ifndef UA_GLES
    else
    {
        glMatrixMode(GL_MODELVIEW);
        glLoadMatrixf(&tmp.m00);
    }
#endif
}

TShaderProg::TShaderProg(uint32_t id)
: ID(id)
{
    PosLoc = Glext::GLGetAttribLocation(ID, "vPos");
    UVLoc  = Glext::GLGetAttribLocation(ID, "vUV");
    ColorLoc = Glext::GLGetAttribLocation(ID, "vColor");
    NormalLoc = Glext::GLGetAttribLocation(ID, "vNormal");
    TangentLoc = Glext::GLGetAttribLocation(ID, "vTangent");
}

TColorEffectsProg::TColorEffectsProg(uint32_t id)
: TShaderProg(id)
{
    NormLoc = Glext::GLGetUniformLocation(ID, "normclr");
    InvLoc = Glext::GLGetUniformLocation(ID, "invclr");
    RandLoc = Glext::GLGetUniformLocation(ID, "randval");
    ScrSizeLoc = Glext::GLGetUniformLocation(ID, "screenSize");
    MillisecsLoc = Glext::GLGetUniformLocation(ID, "millisecs");
}


// ---------------------------------------------------------------------------
// Reforge renderer (UA_RENDER_V2) - per-draw setup for a TPbrMaterial mesh.
// Called right after SetRenderStates() made _v2ShaderProg current and bound
// the albedo on unit 0 through the state cache. Units 1-3 are touched ONLY
// here and are not cached: they are rebound for every V2 draw, so a deleted
// texture name can never be re-bound from a stale cache entry.
// Unit 0 is re-selected before returning - the rest of the engine assumes it.
//
// Sun: direction and strength fitted to the baked per-polygon shade values of
// the original .bas meshes (least squares), in
// UA world space (x right, y DOWN, z forward).
// Fit over 6512 shaded, textured polygons of level 1: key from
// -x/-z at 44 deg elevation; display-space ambient 0.691 + sun 0.172 (full-lit
// 0.863). R^2 is only 0.06 - UA's baked shade is mostly flat per-face artistry
// with a weak directional bias, so the V2 sun is deliberately gentle.
// UA_R2_SUN="x,y,z,sunLin,ambLin" overrides for look-dev.
static vec3d kV2SunWorld = vec3d(-0.551, -0.695, -0.462);
static float kV2SunLin = 0.2809;
static float kV2AmbLin = 0.4349;
// Far-read brightness calibration, all inert unless set:
// UA_R2_EXPOSURE=k        linear scale of the lit colour before the tonemap
// UA_R2_HEMI=sky,ground   hemispheric ambient (linear): ambient = mid + half *
//                         dot(N, world up), mid = (sky+ground)/2 replaces the
//                         UA_R2_SUN ambient, half = (sky-ground)/2
// UA_R2_TONEMAP=shoulder  Khronos PBR Neutral WITHOUT its toe (default): the
//                         toe subtracts a per-pixel constant taken from the
//                         min channel (x - 6.25x^2 below 0.08), which crushes
//                         UA's dark albedos quadratically and blows up the
//                         chroma of near-greys (colour-parity notes)
//              =neutral   the full Khronos curve (pre-parity behaviour)
//              =0|clamp   no tonemap, clamp only
// UA_R2_AO=0|1            ORM.r occludes the ambient term (default 0: the
//                         reforge albedo already carries baked AO, and the
//                         Blender material never applies ORM.r)
// UA_R2_SRGBTEX=0|1       V2 albedo as GL sRGB texture (default 1)
// UA_R2_DEBUG=albedo|normal|orm|uv|base|lit|gnormal|ndv   unlit debug output (V2 meshes)
//
// Far fade v2. Everything below scales with a per-draw FAR FADE
// f = 1 - smoothstep(px0, px1, D), D = the mesh's projected bounding-sphere
// diameter in vertical pixels, so it is exactly 0 (and the shader path is the
// old one) once D >= px1 - close-ups and the default turntable are untouched.
// UA_R2_FARPX=px0,px1        fade range in D px (default 64,160; D is ~0.86x the viewer's
//                            silhouette span for VP_PANZ1: full <= ~75 px span, 0 >= ~185 px span;
//                            the default turntable is D 360-400, the 64/32 px far read D 55/27)
// UA_R2_FARSPEC=k[,g]        far matte: cut k*f of the dielectric specular + ambient-Fresnel terms and
//                            scale the diffuse terms by 1+(g-1)*f instead. DEFAULT 1,1.9: that grey
//                            additive floor was what desaturated the far read and lifted its blacks and
//                            silhouette; g = 1.9 keeps top planes at their albedo value.
//                            UA_R2_FARSPEC=0 = the pre-far-v2 far look.
// UA_R2_FAREDGE=s[,n0,n1]    silhouette darkening: lit *= 1 - s*f*(1-smoothstep(n1,n0,N.V)), geometric
//                            normal. Default OFF; proposed default 0.7,0.75,0.35 (UA_R2_FARV2=1).
// UA_R2_FARV2=0|1            0 = everything far-v2 off (pre-far-v2 V2); 1 = the proposed set (far matte +
//                            silhouette darkening 0.7,0.75,0.35). Single knobs below override it.
// UA_R2_NORMALMIP=renorm|toksvig|fade[,l0,l1]   filtered-normal handling (default renorm = as before)
// UA_R2_NORMALMAP=0          ignore the normal map (A/B only)
// UA_R2_TERMS=mask           lighting terms: 1 sun diffuse 2 sun spec 4 amb diffuse 8 amb Fresnel 16 emissive
// UA_R2_FARLOG=1             print D and f of the first V2 draws of each frame size (calibration)
static float kV2Exposure = 1.0f;
static float kV2HemiHalf = 0.0f;
static int kV2ToneMap = 2;
static int kV2UseAo = 0;
static int kV2Debug = 0;
static int kV2Terms = 31;
static float kV2FarPx0 = 64.0f, kV2FarPx1 = 160.0f;
static float kV2FarEdge = 0.0f, kV2FarEdgeN0 = 0.75f, kV2FarEdgeN1 = 0.35f;
static float kV2FarSpec = 1.0f, kV2FarGain = 1.9f;
static int kV2NormalMip = 0;
static float kV2FarNormLod0 = 4.0f, kV2FarNormLod1 = 5.5f;
static bool kV2NormalMap = true;
static int kV2FarLog = 0;
#define V2_KNOBS(X) X(kV2SunWorld) X(kV2SunLin) X(kV2AmbLin) X(kV2Exposure) X(kV2HemiHalf) X(kV2ToneMap) \
    X(kV2UseAo) X(kV2Debug) X(kV2Terms) X(kV2FarPx0) X(kV2FarPx1) X(kV2FarEdge) X(kV2FarEdgeN0) X(kV2FarEdgeN1) \
    X(kV2FarSpec) X(kV2FarGain) X(kV2NormalMip) X(kV2FarNormLod0) X(kV2FarNormLod1) X(kV2NormalMap) X(kV2FarLog)
static void V2SunOverride()
{
    // Re-read when the graphics settings changed (V2 level -> calibration and
    // far-v2 values via GfxSettings::Param; env vars still win), starting
    // from the compiled-in defaults each time.
    static uint32_t doneGen = 0;
    if (doneGen == GfxSettings::Generation())
        return;
    const bool first = doneGen == 0;
    doneGen = GfxSettings::Generation();
#define V2_SAVE(v) static decltype(v) def_##v = v;
#define V2_RESTORE(v) v = def_##v;
    V2_KNOBS(V2_SAVE)
    if (!first)
    {
        V2_KNOBS(V2_RESTORE)
    }
#undef V2_SAVE
#undef V2_RESTORE
    if (const char *v = GfxSettings::Param("UA_R2_SUN"))
    {
        double x, y, z;
        float sl, al;
        if (sscanf(v, "%lf,%lf,%lf,%f,%f", &x, &y, &z, &sl, &al) == 5)
        {
            kV2SunWorld = vec3d(x, y, z);
            kV2SunLin = sl;
            kV2AmbLin = al;
        }
    }
    if (const char *v = GfxSettings::Param("UA_R2_EXPOSURE"))
    {
        float e;
        if (sscanf(v, "%f", &e) == 1 && e > 0.0f)
            kV2Exposure = e;
    }
    if (const char *v = getenv("UA_R2_HEMI"))
    {
        float sky, ground;
        if (sscanf(v, "%f,%f", &sky, &ground) == 2)
        {
            kV2AmbLin = 0.5f * (sky + ground);
            kV2HemiHalf = 0.5f * (sky - ground);
        }
    }
    if (const char *v = getenv("UA_R2_TONEMAP"))
    {
        if (!strcmp(v, "0") || !strcmp(v, "clamp"))
            kV2ToneMap = 0;
        else if (!strcmp(v, "neutral") || !strcmp(v, "1"))
            kV2ToneMap = 1;
        else
            kV2ToneMap = 2;
    }
    if (const char *v = getenv("UA_R2_AO"))
        kV2UseAo = (v[0] == '1') ? 1 : 0;
    if (const char *v = getenv("UA_R2_DEBUG"))
    {
        static const char *modes[] = {"", "albedo", "normal", "orm", "uv", "base", "lit", "gnormal", "ndv"};
        for (int i = 1; i < 9; ++i)
            if (!strcmp(v, modes[i]))
                kV2Debug = i;
    }
    // far-v2 preset first, so the single knobs below can override parts of it.
    if (const char *v = GfxSettings::Param("UA_R2_FARV2"))
    {
        if (v[0] == '0')
        {
            kV2FarSpec = 0.0f;
            kV2FarGain = 1.0f;
            kV2FarEdge = 0.0f;
        }
        else if (v[0] == '1')
            kV2FarEdge = 0.7f;
    }
    if (const char *v = getenv("UA_R2_TERMS"))
        kV2Terms = atoi(v) & 31;
    if (const char *v = getenv("UA_R2_FARPX"))
    {
        float a, b;
        if (sscanf(v, "%f,%f", &a, &b) == 2 && b > a && a >= 0.0f)
        {
            kV2FarPx0 = a;
            kV2FarPx1 = b;
        }
    }
    if (const char *v = GfxSettings::Param("UA_R2_FAREDGE"))
    {
        float s, n0, n1;
        int n = sscanf(v, "%f,%f,%f", &s, &n0, &n1);
        if (n >= 1)
            kV2FarEdge = std::max(0.0f, std::min(1.0f, s));
        if (n == 3 && n0 > n1)
        {
            kV2FarEdgeN0 = n0;
            kV2FarEdgeN1 = n1;
        }
    }
    if (const char *v = GfxSettings::Param("UA_R2_FARSPEC"))
    {
        float k, g;
        int n = sscanf(v, "%f,%f", &k, &g);
        if (n >= 1)
        {
            kV2FarSpec = std::max(0.0f, std::min(1.0f, k));
            kV2FarGain = kV2FarSpec > 0.0f ? kV2FarGain : 1.0f;
        }
        if (n == 2 && g > 0.0f)
            kV2FarGain = g;
    }
    if (const char *v = getenv("UA_R2_NORMALMIP"))
    {
        if (!strncmp(v, "toksvig", 7))
            kV2NormalMip = 1;
        else if (!strncmp(v, "fade", 4))
        {
            kV2NormalMip = 2;
            float a, b;
            if (sscanf(v, "fade,%f,%f", &a, &b) == 2 && b > a)
            {
                kV2FarNormLod0 = a;
                kV2FarNormLod1 = b;
            }
        }
        else
            kV2NormalMip = 0;
    }
    if (const char *v = GfxSettings::Param("UA_R2_NORMALMAP"))
        kV2NormalMap = v[0] != '0';
    if (const char *v = getenv("UA_R2_FARLOG"))
        kV2FarLog = atoi(v);
    printf("UA_RENDER_V2: sun (%.3f,%.3f,%.3f) sunLin %.3f ambLin %.3f hemiHalf %.3f exposure %.3f tonemap %d ao %d debug %d\n",
           kV2SunWorld.x, kV2SunWorld.y, kV2SunWorld.z, kV2SunLin, kV2AmbLin, kV2HemiHalf, kV2Exposure, kV2ToneMap,
           kV2UseAo, kV2Debug);
    printf("UA_RENDER_V2: far-v2 px %.0f..%.0f edge %.2f (N.V %.2f..%.2f) spec cut %.2f gain %.2f normalmip %d "
           "(lod %.1f..%.1f) normalmap %d terms %d\n", kV2FarPx0, kV2FarPx1, kV2FarEdge, kV2FarEdgeN0, kV2FarEdgeN1,
           kV2FarSpec, kV2FarGain, kV2NormalMip, kV2FarNormLod0, kV2FarNormLod1, kV2NormalMap ? 1 : 0, kV2Terms);
}

void GFXEngine::V2SunParams(float sun[3], float *sunLin, float *ambLin, float *hemiHalf)
{
    V2SunOverride();
    vec3d s = kV2SunWorld;
    const Atmos::State &atmS = Atmos::Get();
    if (atmS.active) // ATMOSPHERE: the level's sky sun is THE sun (atmos.h)
        s = vec3d(atmS.sunDir[0], atmS.sunDir[1], atmS.sunDir[2]);
    s.normalise();
    sun[0] = s.x; sun[1] = s.y; sun[2] = s.z;
    *sunLin = kV2SunLin;
    *ambLin = kV2AmbLin;
    *hemiHalf = kV2HemiHalf;
}

// far-v2 fade for one draw: 1 when the mesh is small on screen, 0 at close range.
static float V2FarFade(const TRenderNode *nod)
{
    if (!nod->Mesh || !nod->Mesh->BoundBox.Inited)
        return 0.0f;
    const TBoundBox &bb = nod->Mesh->BoundBox;
    const mat4x4 &m = nod->TForm;
    vec3d c = m.Transform((bb.Min + bb.Max) * 0.5);
    if (c.z <= 1.0)
        return 0.0f;
    // View-space radius: object radius x the y row's scale (the y row carries
    // the aspect correction, UAFrustum maps y/z = +-1 to the viewport edges).
    double r = (bb.Max - bb.Min).length() * 0.5 * sqrt(m.m10 * m.m10 + m.m11 * m.m11 + m.m12 * m.m12);
    Common::Point res = System::GetResolution();
    double D = 2.0 * r / c.z * 0.5 * res.y;
    float f = 1.0f;
    if (D >= kV2FarPx1)
        f = 0.0f;
    else if (D > kV2FarPx0)
    {
        float t = (float)((D - kV2FarPx0) / (kV2FarPx1 - kV2FarPx0));
        f = 1.0f - t * t * (3.0f - 2.0f * t);
    }
    if (kV2FarLog)
    {
        static double lastD = -1.0;
        static int lines = 0;
        if (fabs(D - lastD) > 0.5 && lines < 200)
        {
            printf("UA_RENDER_V2: far-v2 D %.1f px (r %.2f z %.1f) fade %.3f\n", D, r, c.z, f);
            lastD = D;
            lines++;
        }
    }
    return f;
}

void GFXEngine::RenderingMeshV2Setup(TRenderNode *nod)
{
    const TPbrMaterial *pbr = nod->Pbr;

    V2SunOverride();

    Glext::GLVertexAttribPointer(_v2ShaderProg.NormalLoc, 3, GL_FLOAT, GL_FALSE, sizeof(TVertex), (void *)offsetof(TVertex, Normal));
    Glext::GLVertexAttribPointer(_v2ShaderProg.TangentLoc, 4, GL_FLOAT, GL_FALSE, sizeof(TVertex), (void *)offsetof(TVertex, Tangent));

    const Atmos::State &atmS = Atmos::Get();
    const vec3d sunW = atmS.active ? vec3d(atmS.sunDir[0], atmS.sunDir[1], atmS.sunDir[2]) : kV2SunWorld;
    vec3d sun = sunW;
    vec3d up(0.0, -1.0, 0.0); // UA world is y DOWN
    if ( TF::TForm3D *view = TF::Engine.GetViewPoint() )
    {
        sun = view->CalcSclRot.Transform(sunW);
        up = view->CalcSclRot.Transform(up);
    }
    sun.normalise();
    up.normalise();
    Glext::GLUniform1f(_v2Loc.Exposure, kV2Exposure);
    Glext::GLUniform3f(_v2Loc.HemiUp, up.x, up.y, up.z);
    Glext::GLUniform3f(_v2Loc.HemiDelta, kV2HemiHalf, kV2HemiHalf, kV2HemiHalf);
    Glext::GLUniform1i(_v2Loc.ToneMap, kV2ToneMap);
    Glext::GLUniform1i(_v2Loc.UseAo, kV2UseAo);
    Glext::GLUniform1i(_v2Loc.Debug, kV2Debug);
    Glext::GLUniform1f(_v2Loc.NormalScale, pbr->NormalScale);
    Glext::GLUniform1i(_v2Loc.NormalRG, (pbr->Normal && pbr->Normal->hwTexRG) ? 1 : 0);
    Glext::GLUniform1i(_v2Loc.Terms, kV2Terms);
    Glext::GLUniform1i(_v2Loc.NormalMip, kV2NormalMip);
    Glext::GLUniform2f(_v2Loc.FarNormLod, kV2FarNormLod0, kV2FarNormLod1);
    {
        const float f = (kV2FarEdge > 0.0f || kV2FarSpec > 0.0f || kV2FarLog || _shadowFrame) ? V2FarFade(nod) : 0.0f;
        ShadowV2Draw(f); // reforge shadows: no GL call at level 0
        Glext::GLUniform4f(_v2Loc.FarLod, kV2FarEdge * f, kV2FarEdgeN0, kV2FarEdgeN1, kV2FarSpec * f);
        Glext::GLUniform1f(_v2Loc.FarGain, 1.0f + (kV2FarGain - 1.0f) * f);
    }
    Perf::AddV2Draw();
    Glext::GLUniform1i(_v2Loc.AlbedoLinear, (nod->Tex && nod->Tex->hwTexSrgb) ? 1 : 0);

    Glext::GLUniform3f(_v2Loc.SunDir, sun.x, sun.y, sun.z);
    if (atmS.active)
    {
        // ATMOSPHERE: the level's sky light (tints carry the strength), emissive x hostLight on night maps
        Glext::GLUniform3f(_v2Loc.SunColor, kV2SunLin * atmS.sunTint[0], kV2SunLin * atmS.sunTint[1],
                           kV2SunLin * atmS.sunTint[2]);
        Glext::GLUniform3f(_v2Loc.Ambient, kV2AmbLin * atmS.ambTint[0], kV2AmbLin * atmS.ambTint[1],
                           kV2AmbLin * atmS.ambTint[2]);
        Glext::GLUniform3f(_v2Loc.Emission, pbr->Emission[0] * atmS.hostLight, pbr->Emission[1] * atmS.hostLight,
                           pbr->Emission[2] * atmS.hostLight);
        float sv[3] = {(float)sun.x, (float)sun.y, (float)sun.z};
        AtmosV2Setup(nod, sv);
    }
    else
    {
    Glext::GLUniform3f(_v2Loc.SunColor, kV2SunLin, kV2SunLin, kV2SunLin);
    Glext::GLUniform3f(_v2Loc.Ambient, kV2AmbLin, kV2AmbLin, kV2AmbLin);
    Glext::GLUniform3f(_v2Loc.Emission, pbr->Emission[0], pbr->Emission[1], pbr->Emission[2]);
    }
    Glext::GLUniform2f(_v2Loc.RoughMetal, pbr->Roughness, pbr->Metallic);

    const ResBitmap *maps[3] = {kV2NormalMap ? pbr->Normal : NULL, pbr->Orm, pbr->Emissive};
    const int32_t has[3] = {_v2Loc.HasNormal, _v2Loc.HasOrm, _v2Loc.HasEmissive};
    static const uint8_t kDefaultTexel[3][4] = {{128, 128, 255, 255}, {255, 255, 255, 255}, {0, 0, 0, 255}};
    for (int i = 0; i < 3; ++i)
    {
        GLuint t = (maps[i] && maps[i]->hwTex) ? maps[i]->hwTex : 0;
        Glext::GLUniform1i(has[i], t ? 1 : 0);
        Glext::GLActiveTexture(GL_TEXTURE1 + i);
        if (!t)
        {
            if (!_v2DefaultTex[i])
            {
                glGenTextures(1, &_v2DefaultTex[i]);
                glBindTexture(GL_TEXTURE_2D, _v2DefaultTex[i]);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
                glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, kDefaultTexel[i]);
            }
            t = _v2DefaultTex[i];
        }
        glBindTexture(GL_TEXTURE_2D, t);
    }
    Glext::GLActiveTexture(GL_TEXTURE0);
}

// ---------------------------------------------------------------------------
// Pre-compressed maps. DDS, DX10 header (or legacy
// DXT1/DXT5/ATI2 FourCC), full mip chain stored in the file.
// ---------------------------------------------------------------------------
#ifndef GL_COMPRESSED_RGB_S3TC_DXT1_EXT
#define GL_COMPRESSED_RGB_S3TC_DXT1_EXT 0x83F0
#endif
#ifndef GL_COMPRESSED_RGBA_S3TC_DXT5_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT5_EXT 0x83F3
#endif
#ifndef GL_COMPRESSED_SRGB_S3TC_DXT1_EXT
#define GL_COMPRESSED_SRGB_S3TC_DXT1_EXT 0x8C4C
#endif
#ifndef GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT 0x8C4F
#endif
#ifndef GL_COMPRESSED_RG_RGTC2
#define GL_COMPRESSED_RG_RGTC2 0x8DBD
#endif
#ifndef GL_COMPRESSED_RGBA_BPTC_UNORM
#define GL_COMPRESSED_RGBA_BPTC_UNORM 0x8E8C
#endif
#ifndef GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM
#define GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM 0x8E8D
#endif

namespace
{
typedef void (APIENTRY *PfnCompressedTexImage2D)(GLenum, GLint, GLenum, GLsizei, GLsizei, GLint, GLsizei, const void *);

PfnCompressedTexImage2D CompressedTexImage2D()
{
    static PfnCompressedTexImage2D fn = NULL;
    static bool tried = false;
    if (!tried)
    {
        tried = true;
        fn = (PfnCompressedTexImage2D)UA_GL_GetProcAddress("glCompressedTexImage2D");
    }
    return fn;
}

// Upload one 4x4 block of the format; true when the GL accepts it.
bool ProbeCompressed(GLenum fmt, int blockBytes)
{
    PfnCompressedTexImage2D up = CompressedTexImage2D();
    if (!up)
        return false;
    uint8_t blk[16] = {0};
    while (glGetError() != GL_NO_ERROR) {}
    up(GL_TEXTURE_2D, 0, fmt, 4, 4, 0, blockBytes, blk);
    GLint comp = 0;
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_COMPRESSED, &comp);
    return glGetError() == GL_NO_ERROR && comp;
}
}

const GFXEngine::TexCompCaps &GFXEngine::GetTexCompCaps()
{
    static TexCompCaps caps;
    static bool done = false;
    if (done)
        return caps;
    done = true;

    GLuint t = 0;
    glGenTextures(1, &t);
    _states.Tex = t;
    _states.TexMip = false;
    SetRenderStates(0);
    caps.s3tc = ProbeCompressed(GL_COMPRESSED_RGB_S3TC_DXT1_EXT, 8) && ProbeCompressed(GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 16);
    caps.s3tcSrgb = caps.s3tc && ProbeCompressed(GL_COMPRESSED_SRGB_S3TC_DXT1_EXT, 8);
    caps.rgtc = ProbeCompressed(GL_COMPRESSED_RG_RGTC2, 16);
    caps.bptc = ProbeCompressed(GL_COMPRESSED_RGBA_BPTC_UNORM, 16);
    ForgetTexture(t);
    glDeleteTextures(1, &t);

    printf("texcomp: GL '%s' / '%s': s3tc(BC1/BC3)=%d s3tc_srgb=%d rgtc(BC5)=%d bptc(BC7)=%d\n",
           (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION),
           caps.s3tc, caps.s3tcSrgb, caps.rgtc, caps.bptc);
    return caps;
}

ResBitmap *GFXEngine::LoadDdsTexture(const std::string &path, bool srgb)
{
    std::vector<uint8_t> buf;
    {
        Perf::Scope perfDec(Perf::DEC);
        FILE *f = fopen(path.c_str(), "rb");
        if (!f)
            return NULL;
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz > 148)
        {
            buf.resize(sz);
            if (fread(buf.data(), 1, sz, f) != (size_t)sz)
                buf.clear();
        }
        fclose(f);
    }
    auto rd32 = [&buf](size_t o) -> uint32_t
    { return buf[o] | (buf[o + 1] << 8) | (buf[o + 2] << 16) | ((uint32_t)buf[o + 3] << 24); };

    if (buf.size() < 128 || memcmp(buf.data(), "DDS ", 4) != 0 || rd32(4) != 124)
    {
        printf("texcomp: '%s' is not a DDS file\n", path.c_str());
        return NULL;
    }
    const int h = rd32(4 + 8), w = rd32(4 + 12);
    int levels = std::max(1, (int)rd32(4 + 24));
    const uint32_t fourcc = rd32(4 + 80);
    size_t off = 4 + 124;

    enum { F_NONE, F_BC1, F_BC3, F_BC5, F_BC7 } kind = F_NONE;
    bool fileSrgb = false;
    if (fourcc == 0x30315844) // 'DX10'
    {
        if (buf.size() < off + 20)
            return NULL;
        switch (rd32(off))
        {
        case 71: kind = F_BC1; break;
        case 72: kind = F_BC1; fileSrgb = true; break;
        case 77: kind = F_BC3; break;
        case 78: kind = F_BC3; fileSrgb = true; break;
        case 83: kind = F_BC5; break;
        case 98: kind = F_BC7; break;
        case 99: kind = F_BC7; fileSrgb = true; break;
        default: break;
        }
        off += 20;
    }
    else if (fourcc == 0x31545844) kind = F_BC1;               // 'DXT1'
    else if (fourcc == 0x35545844) kind = F_BC3;               // 'DXT5'
    else if (fourcc == 0x32495441 || fourcc == 0x55354342) kind = F_BC5; // 'ATI2' / 'BC5U'
    (void)fileSrgb; // the material decides sRGB (same bits either way)

    const TexCompCaps &caps = GetTexCompCaps();
    GLenum fmt = 0;
    int blockBytes = 16;
    switch (kind)
    {
    case F_BC1:
        if (!caps.s3tc || (srgb && !caps.s3tcSrgb)) break;
        fmt = srgb ? GL_COMPRESSED_SRGB_S3TC_DXT1_EXT : GL_COMPRESSED_RGB_S3TC_DXT1_EXT;
        blockBytes = 8;
        break;
    case F_BC3:
        if (!caps.s3tc || (srgb && !caps.s3tcSrgb)) break;
        fmt = srgb ? GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT : GL_COMPRESSED_RGBA_S3TC_DXT5_EXT;
        break;
    case F_BC5:
        if (!caps.rgtc) break;
        fmt = GL_COMPRESSED_RG_RGTC2;
        break;
    case F_BC7:
        if (!caps.bptc) break;
        fmt = srgb ? GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM : GL_COMPRESSED_RGBA_BPTC_UNORM;
        break;
    default:
        break;
    }
    if (!fmt || w <= 0 || h <= 0 || w > 16384 || h > 16384)
    {
        printf("texcomp: '%s' format not supported here (fourcc %08x) - falling back\n", path.c_str(), fourcc);
        return NULL;
    }

    // Validate the chain fits in the file before touching GL.
    size_t need = off;
    for (int i = 0, lw = w, lh = h; i < levels; ++i, lw = std::max(1, lw / 2), lh = std::max(1, lh / 2))
        need += (size_t)((lw + 3) / 4) * ((lh + 3) / 4) * blockBytes;
    if (need > buf.size())
    {
        printf("texcomp: '%s' truncated (%zu < %zu bytes) - falling back\n", path.c_str(), buf.size(), need);
        return NULL;
    }

    PfnCompressedTexImage2D up = CompressedTexImage2D();
    ResBitmap *bm = new ResBitmap();
    bm->width = w;
    bm->height = h;

    Perf::Scope perfTex(Perf::TEX);
    glGenTextures(1, &bm->hwTex);
    _states.Tex = bm->hwTex;
    _states.TexMip = false;
    SetRenderStates(0);

    const bool mips = levels > 1;
    bm->hwTexMips = mips;
    bm->hwTexSrgb = srgb && (kind != F_BC5);
    bm->hwTexRG = (kind == F_BC5);
    bm->hwHd = true;

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mips ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, levels - 1);
    if (mips && _maxAniso > 1.0f)
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, _maxAniso);

    while (glGetError() != GL_NO_ERROR) {}
    uint32_t bytes = 0;
    for (int i = 0, lw = w, lh = h; i < levels; ++i, lw = std::max(1, lw / 2), lh = std::max(1, lh / 2))
    {
        GLsizei n = ((lw + 3) / 4) * ((lh + 3) / 4) * blockBytes;
        up(GL_TEXTURE_2D, i, fmt, lw, lh, 0, n, buf.data() + off);
        off += n;
        bytes += n;
    }
    if (glGetError() != GL_NO_ERROR)
    {
        printf("texcomp: '%s' upload failed - falling back\n", path.c_str());
        ForgetTexture(bm->hwTex);
        glDeleteTextures(1, &bm->hwTex);
        delete bm;
        return NULL;
    }
    bm->hwBytes = bytes;
    Perf::TexAlloc(true, bytes);
    return bm;
}

// ---------------------------------------------------------------------------
// KTX 1.1 + ASTC (Quest). Only taken when a <stem>.ktx sits beside a map, which
// the desktop data never has.
// ---------------------------------------------------------------------------
ResBitmap *GFXEngine::LoadKtxTexture(const std::string &path, bool srgb)
{
    static int astc = -1;
    if (astc < 0)
    {
        const char *e = (const char *)glGetString(GL_EXTENSIONS);
        astc = (e && strstr(e, "GL_KHR_texture_compression_astc_ldr")) ? 1 : 0;
        printf("texcomp: ASTC LDR %s\n", astc ? "available" : "not available");
    }
    if (!astc)
        return NULL;

    std::vector<uint8_t> buf;
    {
        Perf::Scope perfDec(Perf::DEC);
        FILE *f = fopen(path.c_str(), "rb");
        if (!f)
            return NULL;
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz > 64)
        {
            buf.resize(sz);
            if (fread(buf.data(), 1, sz, f) != (size_t)sz)
                buf.clear();
        }
        fclose(f);
    }
    static const uint8_t kId[12] = {0xAB, 'K', 'T', 'X', ' ', '1', '1', 0xBB, '\r', '\n', 0x1A, '\n'};
    if (buf.size() < 64 || memcmp(buf.data(), kId, 12) != 0)
    {
        printf("texcomp: '%s' is not a KTX 1.1 file\n", path.c_str());
        return NULL;
    }
    auto rd32 = [&buf](size_t o) -> uint32_t
    { return buf[o] | (buf[o + 1] << 8) | (buf[o + 2] << 16) | ((uint32_t)buf[o + 3] << 24); };
    if (rd32(12) != 0x04030201)
        return NULL;
    uint32_t ifmt = rd32(28);
    const int w = rd32(36), h = rd32(40);
    const int levels = std::max(1u, rd32(56));
    size_t off = 64 + rd32(60);

    // GL_COMPRESSED_RGBA_ASTC_4x4..12x12 = 0x93B0..0x93BD, sRGB = 0x93D0..0x93DD.
    uint32_t base = ifmt;
    if (base >= 0x93D0 && base <= 0x93DD)
        base -= 0x20;
    if (base < 0x93B0 || base > 0x93BD || w <= 0 || h <= 0)
    {
        printf("texcomp: '%s' format 0x%x not ASTC LDR - falling back\n", path.c_str(), ifmt);
        return NULL;
    }
    const GLenum fmt = srgb ? base + 0x20 : base;

    PfnCompressedTexImage2D up = CompressedTexImage2D();
    if (!up)
        return NULL;
    ResBitmap *bm = new ResBitmap();
    bm->width = w;
    bm->height = h;

    Perf::Scope perfTex(Perf::TEX);
    glGenTextures(1, &bm->hwTex);
    _states.Tex = bm->hwTex;
    _states.TexMip = false;
    SetRenderStates(0);

    const bool mips = levels > 1;
    bm->hwTexMips = mips;
    bm->hwTexSrgb = srgb;
    bm->hwTexRG = false;
    bm->hwHd = true;

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mips ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, levels - 1);
    if (mips && _maxAniso > 1.0f)
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, _maxAniso);

    while (glGetError() != GL_NO_ERROR) {}
    uint32_t bytes = 0;
    bool ok = true;
    for (int i = 0, lw = w, lh = h; i < levels; ++i, lw = std::max(1, lw / 2), lh = std::max(1, lh / 2))
    {
        if (off + 4 > buf.size()) { ok = false; break; }
        uint32_t n = rd32(off);
        off += 4;
        if (off + n > buf.size()) { ok = false; break; }
        up(GL_TEXTURE_2D, i, fmt, lw, lh, 0, n, buf.data() + off);
        off += (n + 3) & ~3u;
        bytes += n;
    }
    if (!ok || glGetError() != GL_NO_ERROR)
    {
        printf("texcomp: '%s' %s - falling back\n", path.c_str(), ok ? "upload failed" : "truncated");
        ForgetTexture(bm->hwTex);
        glDeleteTextures(1, &bm->hwTex);
        delete bm;
        return NULL;
    }
    bm->hwBytes = bytes;
    Perf::TexAlloc(true, bytes);
    return bm;
}

bool GFXEngine::V2AlbedoSrgb() const
{
    if (!_renderV2)
        return false;
    const char *v = getenv("UA_R2_SRGBTEX");
    return !(v && v[0] == '0');
}

ResBitmap *GFXEngine::LoadRawTexture(SDL_Surface *src, const std::vector<SDL_Surface *> *customMips, bool srgb)
{
    if (!src)
        return NULL;

    SDL_Surface *conv = SDL_ConvertSurfaceFormat(src, SDL_PIXELFORMAT_ABGR8888, 0); // bytes R,G,B,A
    if (!conv)
        return NULL;

    ResBitmap *bm = new ResBitmap();
    bm->width = src->w;
    bm->height = src->h;

    Perf::Scope perfTex(Perf::TEX);
    glGenTextures(1, &bm->hwTex);

    // Through the state cache so unit 0's cached binding stays truthful.
    _states.Tex = bm->hwTex;
    _states.TexMip = false;
    SetRenderStates(0);

    // Authored levels 1..nCustom (reforge far-read mips). Without
    // glGenerateMipmap the chain is capped at the last authored level.
    const int nCustom = customMips ? (int)customMips->size() : 0;
    bool mips = Glext::GLGenerateMipmap != NULL || nCustom > 0;
    bm->hwTexMips = mips;
    bm->hwTexSrgb = srgb;
    bm->hwBytes = (uint32_t)Perf::RgbaBytes(src->w, src->h, mips);
    bm->hwHd = true;
    Perf::TexAlloc(true, bm->hwBytes);
    const GLint ifmt = srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8;

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mips ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    if (mips && _maxAniso > 1.0f)
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, _maxAniso);

    SDL_LockSurface(conv);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, conv->pitch / 4);
    glTexImage2D(GL_TEXTURE_2D, 0, ifmt, conv->w, conv->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, conv->pixels);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    SDL_UnlockSurface(conv);
    SDL_FreeSurface(conv);

    if (nCustom == 0)
    {
        if (mips)
            Glext::GLGenerateMipmap(GL_TEXTURE_2D);
        return bm;
    }

    for (int i = 0; i < nCustom; ++i)
    {
        SDL_Surface *lv = SDL_ConvertSurfaceFormat((*customMips)[i], SDL_PIXELFORMAT_ABGR8888, 0);
        if (!lv)
            continue;
        SDL_LockSurface(lv);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, lv->pitch / 4);
        glTexImage2D(GL_TEXTURE_2D, i + 1, ifmt, lv->w, lv->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, lv->pixels);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        SDL_UnlockSurface(lv);
        SDL_FreeSurface(lv);
    }

    if (Glext::GLGenerateMipmap)
    {
        // Generate only the levels below the last authored one, from it.
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, nCustom);
        Glext::GLGenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
    }
    else
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, nCustom);

    return bm;
}

// UA_FRAMETIME_LOG=<file>: appends "<ms since first frame> <frame ms>" per
// finished 3D frame. Inert (one cached getenv) when unset.
void GFXEngine::LogFrameTime()
{
    static int enabled = -1;
    if (enabled < 0)
    {
        const char *p = getenv("UA_FRAMETIME_LOG");
        enabled = (p && p[0]) ? 1 : 0;
        if (enabled)
        {
            _frameLog = fopen(p, "w");
            if (!_frameLog)
                enabled = 0;
            else
                fprintf(_frameLog, "# t_ms frame_ms tex_ms vbo_ms shd_ms dec_ms polys v2draws proc_ms rnd_ms swap_ms v2=%d\n", _renderV2 ? 1 : 0);
        }
    }

    if (!enabled)
        return;

    static uint64_t first = 0;
    uint64_t now = SDL_GetPerformanceCounter();
    double f = 1000.0 / (double)SDL_GetPerformanceFrequency();
    if (!first)
        first = now;
    Perf::FrameCounters fc;
    Perf::TakeFrame(&fc);
    if (_frameLogLast)
    {
        static uint32_t n = 0;
        static double nextMem = 0.0;
        double t = (now - first) * f;
        fprintf(_frameLog, "%.3f %.3f %.2f %.2f %.2f %.2f %d %d %.2f %.2f %.2f\n", t, (now - _frameLogLast) * f,
                fc.ms[Perf::TEX], fc.ms[Perf::VBO], fc.ms[Perf::SHD], fc.ms[Perf::DEC], fc.polys, fc.v2draws,
                fc.ms[Perf::PROC], fc.ms[Perf::RND], fc.ms[Perf::SWAP]);
        if (t >= nextMem)
        {
            double rss, fp;
            Perf::MemoryMB(&rss, &fp);
            fprintf(_frameLog, "# mem t=%.0f rss_mb=%.0f footprint_mb=%.0f tex_orig_mb=%.1f tex_hd_mb=%.1f\n", t, rss, fp,
                    Perf::TexBytes(false) / 1048576.0, Perf::TexBytes(true) / 1048576.0);
            nextMem = t + 5000.0;
        }
        if ((++n % 120) == 0)
            fflush(_frameLog);
    }
    _frameLogLast = now;
}

}
