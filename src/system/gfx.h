#ifndef ENGINE_GFX_H_INCLUDED
#define ENGINE_GFX_H_INCLUDED

#include <array>
#include <vector>
#include <functional>
#include <deque>
#include <string>
#include <unordered_map>
#include <map>
#include <tuple>
#include <math.h>
#include <inttypes.h>
#include "ui_region.h"
#include "text_cover.h"

#include "system.h"
#include "../ini.h"
#include "../vectors.h"
#include "../matrix.h"
#include "../IFFile.h"
#include "../nucleas.h"
#include "../backdrop.h"
#include "common/common.h"
#include "common/cachestor.h"
#include "common/line.h"


#define GFX_MAX_VERTEX 12

class NC_STACK_bitmap;

typedef std::array<SDL_Color, 256> UA_PALETTE;

struct ResBitmap
{
    int16_t width = 0;
    int16_t height = 0;
    UA_PALETTE *palette = NULL;
    SDL_Surface *swTex = NULL;
    // Optional high-resolution replacement (hd-textures/ override). Only the
    // GL texture upload uses it; game logic and software blits keep swTex and
    // the original width/height.
    SDL_Surface *hdTex = NULL;
    GLuint hwTex = 0;
    // True when AllocTexture generated a mipmap chain for hwTex. The render
    // state machine needs this to pick a mipmapped MIN filter: sampling a
    // mip filter from a texture without a chain is "incomplete" in GL and
    // reads as black.
    bool hwTexMips = false;
    // True when hwTex is a GL sRGB texture (V2 albedo): sampling returns
    // linear values, filtering and mip generation happen in linear light.
    bool hwTexSrgb = false;
    // Perf accounting (perf.h): bytes charged for hwTex incl. mips, and the
    // source (reforge disk map vs original game texture).
    uint32_t hwBytes = 0;
    bool hwHd = false;
    // hwTex is a two-channel (BC5/RGTC2) normal map: the V2 shader rebuilds z.
    bool hwTexRG = false;
    // Reforge ground (UA_R2_GROUND, ground.cpp): 1..5 when this is a set's
    // ground atlas boden<k>.ilbm, with the set it was loaded for. Tag only -
    // nothing reads it unless UA_RENDER_V2=1 and UA_R2_GROUND=1.
    int8_t groundAtlas = 0;
    int8_t groundSet = 0;
    // UI graphics (UI level >= 2): hi-density twin of a 2D background picture
    // (shell, briefing, debrief, loading art) from hd-textures/ui-art/, exactly
    // uiArtScale times swTex, converted to the screen format. Looked up once, on
    // first draw; NULL = none (classic resample). Nothing reads it below UI 2.
    SDL_Surface *uiArt = NULL;
    int8_t uiArtScale = 0;
    bool uiArtTried = false;
    bool uiTitle1xTried = false;   // a 1x UI surface: whether this is a title painting to compose at 1x (gfx.cpp uiArtFor)
    // uiArt is the composed Reforged title picture (src/title_picture.h), with the CONTINUE slots or the eight
    bool uiTitle = false;
    bool uiTitleRows = false;
    // UI graphics: a region MASK (8-bit, campaign map) replicated uiMaskScale times
    // (nearest), so BlitScaleMasked can cut a k x picture twin by the same ids.
    SDL_Surface *uiMaskK = NULL;
    int8_t uiMaskScale = 0;
    // Reforge ATMOSPHERE (atmos_gl.cpp): a set's building facade atlas (city1/hype/macht and their f-variants):
    // lit windows on night maps at ATMOS 2+. Tag only - nothing reads it at ATMOS 0/1.
    bool facadeAtlas = false;
};

// Reforge ground: the set whose resources are loading now (tags boden atlases).
void GroundSetCurrentSet(int setId);
void GroundTagBitmap(ResBitmap *bitm, const std::string &rsrcName);
// Reforge ATMOSPHERE: facade atlas file names (night windows); n = lower case, no path (atmos_gl.cpp).
bool AtmosFacadeAtlasName(const std::string &n);
// Live facade atlases (atmos_gl.cpp): tagged at texture prepare (GroundTagBitmap), forgotten when the bitmap is
// freed (bitmap.cpp); the night window masks are built from this set only.
void AtmosFacadeAtlasTagged(const ResBitmap *bm);
void AtmosFacadeAtlasFreed(const ResBitmap *bm);
// obj3d.cpp: every disk map in the shared map cache with the file it was uploaded from (<stem>.dds when the
// compressed sidecar was used, else the map's own path; atmos night windows enumerate the HD trims at level load).
void Obj3DForEachCachedMap(void (*fn)(ResBitmap *b, const std::string &path, void *ctx), void *ctx);


typedef std::vector<uint8_t> CmdStream;
typedef std::vector< CmdStream* > CmdIncludes;

struct TileMap
{
    NC_STACK_bitmap *img = NULL;
    std::array<Common::PointRect, 256> map;
    int h = 0;

    // Hi-density twin of img->GetSwTex(), exactly hiScale times bigger in both
    // axes, colour-keyed the same way. Built by GFXEngine::AttachUiSheet() from
    // hd-textures/ui/ when a pack is installed, else by exact pixel
    // replication. `map` stays in ORIGINAL sheet pixels - the blit multiplies.
    SDL_Surface *hiTex = NULL;
    int hiScale = 1;

    TileMap();
    ~TileMap();

    void Draw(SDL_Surface *surface, const Common::Point &pos, uint8_t c);
    void Draw(SDL_Surface *surface, const Common::PointRect &posRect, uint8_t c);
    void Draw(SDL_Surface *surface, const Common::Rect &posRect, uint8_t c);
    
    void Fill(SDL_Surface *surface, const Common::Rect &rect, uint8_t c);
    void Fill(SDL_Surface *surface, const Common::PointRect &rect, uint8_t c);
    
    //Special fill use 1pix column
    void FillColumn(SDL_Surface *surface, const Common::Rect &rect, uint8_t c);
    void FillColumn(SDL_Surface *surface, const Common::PointRect &rect, uint8_t c);
    
    int GetWidth(uint8_t c) const;
    int GetWidth(const std::string &str) const;
    Common::Point GetSize(uint8_t c) const;
};

struct w3d_a209
{
    char *cmdbuf = NULL;
    char **includ = NULL;
};

struct tUtV
{
    float tu = -1.0;
    float tv = -1.0;
    
    tUtV() = default;
    tUtV(float u, float v): tu(u), tv(v) {};
};


struct windd_arg256
{
    int sort_id;
    int width;
    int height;
    char name[32];
};



namespace GFX
{
// The display mode file (env/vid.def) is not written while this is on: a co-op guest's mission and a practice replay
// change the mode as any mission does, but the file stays this computer's own (src/coop_page.h)
void KeepModeFile(bool keep);
bool ModeFileKept();

#ifndef GFXSHORTINDEX    
    
typedef uint32_t IndexType;
#define GLINDEXTYPE GL_UNSIGNED_INT

#else

typedef uint16_t IndexType;
#define GLINDEXTYPE GL_UNSIGNED_SHORT

#endif

#ifndef __EMSCRIPTEN__
#define FBOTEXTYPE GL_RGBA32F
#else
#define FBOTEXTYPE GL_RGBA
#endif

enum RFLAGS
{
    RFLAGS_TEXTURED  =      (1 << 0),
    RFLAGS_DYNAMIC_TEXTURE = (1 << 1),
    RFLAGS_SHADED    =      (1 << 2),
    RFLAGS_FOG       =      (1 << 3),
    RFLAGS_ZEROTRACY =      (1 << 4),
    RFLAGS_LUMTRACY  =      (1 << 5),
    RFLAGS_SKY       =      (1 << 6),
    RFLAGS_FALLOFF   =      (1 << 7),
    RFLAGS_IGNORE_FALLOFF = (1 << 8),
    RFLAGS_COMPUTED_COLOR = (1 << 9),
    RFLAGS_DISABLE_ZWRITE = (1 << 10),
    RFLAGS_VR_NOCLIP = (1 << 15), // VR: not cut by the diorama slab clip (a unit in the hand)
    RFLAGS_FX_ALPHA  =      (1 << 11), // reforge fx (UA_FX pack): alpha-blended sprite, only set by reforge_fx
    RFLAGS_SHADOW_HOST =    (1 << 12), // reforge shadows: host station / its guns = lighter caster; only set when shadows are on
    RFLAGS_NO_GLOW   =      (1 << 13), // reforge GLOW: never a bloom source (HD rotor / prop blur cards, obj3d / rotor_disc.h)
};    

struct __attribute__((packed)) TGLColor
{
    float r = 1.0;
    float g = 1.0;
    float b = 1.0;
    float a = 1.0;
    
    TGLColor() = default;
    TGLColor(float _r, float _g, float _b, float _a = 1.0)
        : r(_r), g(_g), b(_b), a(_a) {};
};

struct TBoundBox
{
    vec3d Min;
    vec3d Max;
    
    bool Inited = false;
    
    void Add(const vec3d &pt) 
    {
        if (Inited)
        {
            if (pt.x < Min.x) Min.x = pt.x;
            if (pt.y < Min.y) Min.y = pt.y;
            if (pt.z < Min.z) Min.z = pt.z;
            if (pt.x > Max.x) Max.x = pt.x;
            if (pt.y > Max.y) Max.y = pt.y;
            if (pt.z > Max.z) Max.z = pt.z;
        }
        else
        {
            Inited = true;
            Min = pt;
            Max = pt;
        }
    }
    
    void Add(const TBoundBox &box) 
    {
        Add(box.Min);
        Add(box.Max);
    }
};

// Reforge (UA_RENDER_V2) material maps for modern assets. Owned by whoever
// loaded them (NC_STACK_Obj3D::Mtl); meshes/render nodes only borrow the
// pointer. NULL on every original .bas mesh, so the legacy path never sees it.
// Convention: _albedo / _normal / _orm maps next to the OBJ.
struct TPbrMaterial
{
    ResBitmap *Normal = NULL;   // tangent-space, OpenGL +Y (green up), linear
    ResBitmap *Orm = NULL;      // R=AO G=roughness B=metallic, linear
    ResBitmap *Emissive = NULL; // sRGB
    float Roughness = 1.0;      // multiplies ORM.g (or used alone)
    float Metallic = 0.0;       // multiplies ORM.b (or used alone)
    float Emission[3] = {0.0, 0.0, 0.0}; // Ke, multiplies map_Ke
    float NormalScale = 1.0;    // `norm -bm s` (Blender Normal Map strength)
};

struct TRenderParams
{
    NC_STACK_bitmap *TexSource = NULL;
    ResBitmap *Tex = NULL;
    const TPbrMaterial *Pbr = NULL;
    
    uint32_t Flags = 0;
    TGLColor Color;
    
    TRenderParams() = default;
    TRenderParams(const TRenderParams &) = default;
    TRenderParams(TRenderParams &&) = default;
    
    TRenderParams(uint32_t flags)
        : Flags(flags){};
    
    TRenderParams(NC_STACK_bitmap *tex, uint32_t flags)
        : TexSource(tex), Flags(flags){};
        
    TRenderParams(ResBitmap *tex, uint32_t flags)
        : Tex(tex), Flags(flags){};
    
    TRenderParams& operator=(const TRenderParams &) = default;
    TRenderParams& operator=(TRenderParams &&) = default;
    
    bool operator==(const TRenderParams &b);
};

struct TCoordsCache
{
    ResBitmap *Tex = NULL;
    std::vector<tUtV> Coords;
    
    // OpenGL
    int32_t BufferPos = 0;
};

struct TVertex
{
    vec3f Pos;
    //vec3f Normal;
    tUtV  TexCoord;
    TGLColor Color;
    TGLColor ComputedColor;
    uint32_t TexCoordId = 0;
    // Reforge (UA_RENDER_V2) shading frame. Only filled by loaders of modern
    // assets (obj3d); original .bas meshes leave them zero and the legacy
    // shader never binds them.
    vec3f Normal;
    float Tangent[4] = {0.0, 0.0, 0.0, 0.0}; // xyz + handedness (w = +-1)
    
    TVertex() = default;
    TVertex(const vec3f &p): Pos(p) {};
    TVertex(const vec3f &p, const tUtV &uv): Pos(p), TexCoord(uv) {};
    TVertex(const vec3f &p, const tUtV &uv, const TGLColor &clr): Pos(p), TexCoord(uv), Color(clr) {};
};

class TMesh
{
public:
    TRenderParams Mat;
    std::vector<TVertex> Vertexes;
    std::vector<IndexType> Indixes;
    
    std::vector<TCoordsCache> CoordsCache;
    
    TBoundBox BoundBox;
    
    TMesh() = default;
    ~TMesh();
    TMesh(const TMesh&);
    TMesh(TMesh&&) = default;
    
    TMesh &operator=(const TMesh&);
    TMesh &operator=(TMesh&&) = default;
    
    void RecalcBoundBox()
    {
        BoundBox = TBoundBox();
        for (const TVertex &v : Vertexes)
            BoundBox.Add(v.Pos);
    }
    
    // OpenGL
    // Do not copy it!
    GLuint glDataBuf = 0;
    GLuint glIndexBuf = 0;
    //GLuint glVao = 0;
};

struct TRenderNode
{
    enum
    {
        TYPE_MESH,
        TYPE_PARTICLE
    };
    
    uint8_t Type = TYPE_MESH;
    
    TMesh *Mesh = NULL;
    TMesh LocalMesh;
    
    int32_t coordsID = -1;
    
    ResBitmap *Tex = NULL;
    const TPbrMaterial *Pbr = NULL;
    
    uint32_t Flags = 0;
    TGLColor Color;
    
    mat4x4 TForm;
    int32_t TimeStamp = 0; 
    int32_t FrameTime = 0;
    
    float FogStart = 0.0;
    float FogLength = 0.0;
    
    float Distance = 0.0;
    
    float ParticleSize = 0.0;
    
    TRenderNode() = default;
    TRenderNode(TRenderNode &&) = default;
    TRenderNode(const TRenderNode &) = default;
    
    TRenderNode& operator=(const TRenderNode &) = default;
    TRenderNode& operator=(TRenderNode &&) = default;
    
    TRenderNode(uint8_t tp): Type(tp) {};
    
    static bool CompareSolid(TRenderNode *a, TRenderNode *b);
    static bool CompareTransparent(TRenderNode *a, TRenderNode *b);
    static bool CompareDistance(TRenderNode *a, TRenderNode *b);
};
    
enum
{
    DEFAULT_WIDTH = 640,
    DEFAULT_HEIGHT = 480,
};

struct TShaderProg
{
    uint32_t ID = 0;
    int32_t PosLoc = -1;
    int32_t ColorLoc = -1;
    int32_t UVLoc = -1;
    int32_t NormalLoc = -1;  // V2 program only
    int32_t TangentLoc = -1; // V2 program only

    TShaderProg() = default;
    TShaderProg(uint32_t id);
};

struct TColorEffectsProg : TShaderProg
{
    int32_t NormLoc = -1;
    int32_t InvLoc = -1;
    int32_t RandLoc = -1;
    int32_t ScrSizeLoc = -1;
    int32_t MillisecsLoc = -1;
    
    TColorEffectsProg() = default;
    TColorEffectsProg(uint32_t id);
};


struct GfxStates
{
    uint32_t Tex = 0;
    // Whether Tex carries a mipmap chain (ResBitmap::hwTexMips). Must be set
    // at EVERY site that assigns Tex — raw GL textures (screen/text/FBO
    // quads) have no chain and must stay on plain GL_LINEAR.
    bool TexMip = false;
    bool Shaded = true;
    bool Stipple = false;
    uint32_t SrcBlend = GL_ONE;
    uint32_t DstBlend = GL_ZERO;
    int8_t TexBlend = 2;
    bool AlphaBlend = false;
    bool Zwrite = true;
    bool LinearFilter = true;
    bool AlphaTest = false;
    bool Fog = false;
    float FogStart = 3496.0;
    float FogLength = 600.0;
    bool AFog = false;
    float AFogStart = 3496.0;
    float AFogLength = 600.0;
    
    bool DepthTest = true;
    
    uint32_t DataBuf = 0;
    uint32_t IndexBuf = 0;
    TShaderProg Prog;
};

struct rstr_arg204
{
    ResBitmap *pbitm = NULL;
    Common::FRect float4;
    Common::FRect float14;
};

struct rstr_218_arg
{
    ResBitmap *bitm_intern;
    ResBitmap *bitm_intern2;
    int flg;
    Common::FRect rect1;
    Common::FRect rect2;
};

struct ColorFx
{
    int Id = 0;
    float Pwr = 1.0;
    
    ColorFx() {};
    ColorFx(int id, float pwr) : Id(id), Pwr(pwr) {};
};

struct displ_arg263
{
    ResBitmap *bitm = NULL;
    int pointer_id = 0;
};

struct windd_dlgBox
{
    const char *title;
    const char *ok;
    const char *cancel;
    const char *startText;
    int time;
    void (*timer_func)(int, int, int);
    void *timer_context;
    int replace;
    int maxLen;
    char *result;
};


struct TGFXDeviceInfo
{
    std::string name;
    std::string guid;
    bool isCurrent = false;
    
    TGFXDeviceInfo(const std::string &__name, const std::string &__guid)
    : name(__name), guid(__guid) {}
};

struct ScreenText
{
    std::string string;
    int p1;
    int p2;
    int p3;
    int p4;
    int flag;
};

struct ScreenFont
{
    TTF_Font *ttfFont = NULL;
    int height = 0;
    uint8_t r = 0, g = 0, b = 0;

    // Hi-res twin of ttfFont, opened at height * (drawable / logical). Only the
    // GLYPH RASTER lives at that size: every layout decision (widths, clip box,
    // alignment, vertical centering) is still made with ttfFont in logical
    // pixels, so the authored layout boxes are bit-identical to the classic
    // path. Lazily (re)opened by EnsureHiFont() when the drawable changes.
    TTF_Font *ttfFontHi = NULL;
    std::string face;       // face name as parsed from the font descriptor
    int hiHeight = 0;       // pt size ttfFontHi was opened at (0 = not open)

    std::list<ScreenText *> entries;
    std::vector<ScreenText *> spare;   // drawn records kept for the next texts (no allocation per text in a steady frame)
};
    
struct GfxMode
{
    int w = 0;
    int h = 0;
    int bpp = 0;
    bool windowed = false;
    bool native = false;        // the screen's real pixel size (the list marks it, display_modes.h)
    SDL_DisplayMode mode = {0};
    std::string name;
    
    GfxMode() {};
    GfxMode(GfxMode &&g);
    GfxMode(const GfxMode &g);
    GfxMode(const Common::Point &sz);

    GfxMode& operator=(const GfxMode &g);    
    operator bool() const;
    
    bool operator==(const GfxMode &g) const;
    bool operator==(const Common::Point &g) const;
    bool operator!=(const GfxMode &g) const;
    bool operator!=(const Common::Point &g) const;
        
    GfxMode WithWindowed(bool state) const
    {
        GfxMode t = *this;
        t.windowed = state;
        return t;
    }
    
    operator Common::Point() const { return Common::Point(w, h); };
    
    static bool SortCompare(const GfxMode &a, const GfxMode &b);
    
    static std::string GenName(int w, int h);
    
};

enum WDD_ATT
{
    WDD_ATT_CURSOR = 0x80002000,
    WDD_ATT_TEXFILT = 0x80002001,
    WDD_ATT_DIS_LOWRES = 0x80002002,
    WDD_ATT_16BIT_TEX = 0x80002003,
    WDD_ATT_DRAW_PRIM = 0x80002004
};

enum DISP_ATT
{
    ATT_FGPEN       = 0x80001000,
    ATT_BGPEN       = 0x80001001,
    ATT_SHADE_RMP   = 0x80001002,
    ATT_TRACY_RMP   = 0x80001003,
    ATT_FGAPEN      = 0x80001004,
    ATT_WIDTH       = 0x80001005,
    ATT_HEIGHT      = 0x80001006,
    ATT_PALETTE     = 0x80001007,
    ATT_DISPLAY_ID  = 0x80001008,
    ATT_DISPLAY_INF = 0x80001009,
    ATT_DISPLAY_WIN = 0x8000100A,
};

enum RASTER
{
    RASTER_SOLID   = (1 << 0),
    RASTER_SKY     = (1 << 1),
    RASTER_ZEROTR  = (1 << 2),
    RASTER_LUMATR  = (1 << 3),
    RASTER_PARTICL = (1 << 4),
    
    RASTER_ALL = (RASTER_SOLID | RASTER_SKY | RASTER_ZEROTR | RASTER_LUMATR | RASTER_PARTICL)
};
    
class GFXEngine
{
public:
    static const std::array<vec3d, 8> _clrEff;
    
    static int can_srcblend;
    static int can_destblend;
    static int can_stippling;
    static uint32_t FpsMaxTicks;
    static uint32_t FpsMaxHz;          // desktop: the cap in frames per second (0 = uncapped)
    static bool FpsCapFollowsDisplay;  // desktop: the cap is the display's refresh rate
    static uint32_t FpsScreenHz;       // desktop: the window's display refresh rate (0 = unknown)
    uint32_t PacedHz() const;          // the rate the cap or the synced screen holds frames to (0 = none)
    void DisplayChanged();             // desktop: the window moved to another display

protected:
    static SDL_PixelFormat *_pixfmt;
    static GLint _glPixfmt, _glPixtype;
    static bool _staticInited;
    
    static void StaticInit();
    
public:
    void Init();
    void Deinit();
    
    bool RecreateScreenSurface(); // false: the requested layout could not be allocated (a fallback is in use)
    void DrawScreenSurface();
    // the menus' side fill (src/backdrop.h): the shell's full-screen background picture of this frame, drawn
    // blurred / mirrored behind a boxed menu frame instead of black bars
    void NoteBackdrop(ResBitmap *bm);
    void ForgetBackdrop(ResBitmap *bm);   // before a picture is freed (bitmap.cpp)
    void DrawBackdrop();
    int BackdropMode();
    Backdrop::Source<ResBitmap> _bdSrc;   // the first full-screen picture of the latest shell frame (not owned)
    uint32_t _bdTex = 0;               // the built fill texture
    const void *_bdKeyBm = NULL, *_bdKeyArt = NULL;
    int _bdKeyMode = -1, _bdTexW = 0, _bdTexH = 0;
    int _bdPicW = 0, _bdPicH = 0;      // the size of the picture the fill was built from
    bool _bdTexOfGone = false;         // the fill was built from a picture freed since
    int _bdKeyW = 0, _bdKeyH = 0, _bdKeyBox = 0;   // the screen size and box the fill was shaded for
    bool _bdLogged = false;
    bool _bdDrawn = false;             // drawn in this frame already (BeginFrame clears it): never over what came after

    // Hi-res UI text layer (see gfx.cpp for the full rationale).
    void RecreateTextSurface();
    void DrawTextLayer();
    bool TextLayerActive() const { return TextSurface != NULL; }

    // Retained 2D panel (desktop; the mission-start look hint). A small 1998-style box drawn every
    // frame cost ~4 ms at 1440p: its TTF lines were rasterised again each frame at the display's
    // resolution, and its tiles filled into the hi-density layer, cleared and uploaded again. Here the
    // draw sequence is rasterised ONCE into the panel's own surfaces (the bitmap layer's density and
    // the text layer's), kept as two textures, and drawn as blended quads after the text layer while
    // shown; it is drawn again only when its content or the screen changes.
    //   seq: laid out for a lw x lh logical area whose top-left is (0, 0) (centre offsets relative to
    //        lw / 2, lh / 2), drawn at logical lx, ly this frame.
    //   false = not here (VR, the legacy GL path, a tiny window, no memory): draw it the old way.
    // UA_UI_PANEL=0 turns it off (A/B measurements).
    bool PanelShow(const CmdStream &seq, int lw, int lh, int lx, int ly);
    void PanelDrop();
    // At quit, while the GL context is still current (before System::Deinit / SDL_Quit): the panel's textures and
    // vertex buffer deleted and their handles cleared, so the static engine's destructor has nothing GL left to do.
    void PanelRelease();
    void DrawPanel();

    // Hi-density UI bitmap layer: ScreenSurface is UiScale() times the logical
    // 2D mode, every 2D primitive multiplies its DESTINATION by that factor at
    // the final SDL call, and tile sheets supply a matching hi-density source.
    // Layout, mouse mapping and game logic stay in logical pixels throughout.
    int  UiScale();
    void AttachUiSheet(TileMap *tileset, const std::string &sheetName);
    SDL_Surface *UiSheetFor(TileMap *tileset);

    // Aspect-correct 2D (off by default) - see gfx.cpp.
    bool UiLetterbox();
    void UiQuadExtent(float *ex, float *ey);
    void UiQuadRect(float *l, float *r, float *t, float *b);   // NDC rect of the 2D quads

    // Screen-fit settings (src/display_layout.h): Aspect (Stretch / Keep 4:3 /
    // Fill) and Interface size (Auto / 1x / 1.5x / 2x / 3x). Defaults = the old
    // behaviour. Set from the profile and the Options page; a mission picks up
    // a change at its next SetResolution (LayoutStale tells the callers).
    void SetDisplayLayout(int aspect, int uiSize);
    int  AspectMode();
    int  UiSizeSetting();
    bool LayoutStale(bool mission);
    int  PlayerAspect() const { return _aspectPlayer; }   // the saved choice (no env override)
    int  PlayerUiSize() const { return _uiSizePlayer; }
    // TV mode (src/display_layout.h): the frame inside a safe area, a larger AUTO interface.
    // Off by default; never in VR or on Android (TvMode() is the effective value).
    void SetTvMode(bool on);
    bool TvMode();
    bool PlayerTvMode() const { return _tvPlayer; }
    // The frame does not simply cover the drawable (an Aspect box or TV mode's safe area).
    bool FrameBoxed();
    // The part of the drawable the frame is drawn into (whole drawable unless an
    // aspect mode or TV mode boxes it).
    void FrameBox(int *x, int *y, int *w, int *h);

    uint32_t LoadShader(int32_t type, const std::string &fl);
    uint32_t CompileShader(int32_t type, const std::string &string);
    
    void SetFBOBlending(int mode);
    void DrawFBO();
    void UpdateFBOSizes();
    // The native entry on a drawable larger than it (a scaled Mac desktop's backing): the frame is
    // drawn into an offscreen target at the native size and shown scaled before the swap
    // (DisplayModes::RenderSize). Re-checked on every resolution change and window resize.
    void UpdateRenderTarget(const GfxMode &mode);
    bool RenderTargetOn() const { return _rtFbo != 0; }
    // Render scale (src/render_scale.h): RenderGame's world pass into a smaller target, scaled up into the frame
    // at WorldPassEnd, before the HUD and the 2D layer. WorldPassBegin returns false (nothing done) at 100 %.
    bool WorldPassBegin();
    void WorldPassEnd();
    bool WorldPassScaled() const { return _wsActive; }
    // the render scale can be drawn on this context (framebuffer objects present, desktop flat): false = always 100 %
    bool RenderScaleAvailable();
    // the size of the framebuffer drawn into now (the world target during a scaled world pass, else the frame)
    Common::Point FrameTargetSize();
    // the 3D viewport in that framebuffer (GL: x, y from the bottom-left): the whole frame or the Aspect box;
    // true = the box (Keep 4:3, Fill, TV mode)
    bool FrameViewport(int vp[4]);
    void BindFrameForRead();       // the current frame readable with glReadPixels (resolved)
    void UnbindFrameForRead();
    
    
    SDL_Surface *Screen();
    

    uint8_t *MakeScreenCopy(int *ow, int *oh);
    uint8_t *MakeDepthScreenCopy(int *ow, int *oh);

    
    GfxMode windd_func0__sub0(const std::string &file);
    GfxMode sub_41F68C();
    
    int  GetGfxModeIndex(const Common::Point &res);

    // mission = true for a level's resolution (Interface size and Aspect shape
    // its logical size), false for the menus.
    // false: the requested size could not be used (SDL refused the window change, the UI surface could not be
    // allocated, or it is not offered); nothing is recorded (GfxSelectedMode, env/vid.def) and the caller falls
    // back to a size that worked.
    bool SetResolution(const Common::Point &res, bool windowed, bool mission = false);
    void SetTracyRmp(ResBitmap *rmp);
    void SetShadeRmp(ResBitmap *rmp);

    void SetCursor(int curID, int force);
    GfxMode GetGfxMode();
    void RebuildModeList();            // for the window's current display
    bool ModeListStale();              // the window's display / pixel scale changed since the build
    void SetLayoutPhase(bool mission); // shell (false) / mission (true), on every transition
    bool LayoutMission() const { return _layoutMission; }
    uint32_t ModeListGeneration() const { return _modeListGen; }
    // Choosing the native entry needs the screen's real pixels from the next start
    // (DisplayModes::NativeNeedsPixels for the list's last build).
    bool NativeNeedsPixels() const { return _modeListNativeNeedsPixels; }
    // A profile's saved size (gfxmode / gfxmode2): always remembered, so every list rebuild (Options,
    // the window on another display) offers it again; added now when this display does not list it.
    void KeepMode(int w, int h);
    void ClearKeptModes() { _keptModes.clear(); }   // another profile loads
    const std::vector<GfxMode> &GetAvailableModes();

    void SetTileset(TileMap *tileset, int id);
    TileMap * GetTileset(int id);

    bool LoadPalette(const std::string &palette_ilbm);
    SDL_Cursor *LoadCursor(const std::string &name);

    // VR (src/vr): the decoded cursor images are kept so the VR laser pointer can
    // draw the current cursor into the 2D panel (no OS cursor in a headset).
    struct CursorImage { SDL_Surface *surf = NULL; int hotX = 0, hotY = 0; };
    const CursorImage *CurrentCursorImage() const
    {
        return (CurrentCursorID >= 1 && CurrentCursorID <= 11 && cursorImages[CurrentCursorID - 1].surf) ? &cursorImages[CurrentCursorID - 1] : NULL;
    }
    
    
    static SDL_PixelFormat *GetPixelFormat() { return _pixfmt; };
    static uint32_t GetPixelFormatU32() { return _pixfmt->format; };
    static void GetGlPixTypeFmt(GLint *format, GLint *type);
    static GLint GetGlPixFormat() { return _glPixfmt; };
    static GLint GetGlPixType() { return _glPixtype; };
    
    
    static void DrawLine(SDL_Surface *surface, const Common::Line &line, uint8_t cr, uint8_t cg, uint8_t cb);
    static void BlitScaleMasked(SDL_Surface *src, Common::Rect sRect, SDL_Surface *mask, uint8_t index, SDL_Surface *dst, Common::Rect dRect);
    static void DrawFill(SDL_Surface *src, const Common::Rect &sRect, SDL_Surface *dst, const Common::Rect &dRect);
    
    static void Draw(SDL_Surface *src, const Common::Rect &sRect, SDL_Surface *dst, Common::Point dPoint);
    static void Draw(SDL_Surface *src, const Common::Rect &sRect, SDL_Surface *dst, Common::PointRect dRect);
    
    static SDL_Color Color(uint8_t r = 255, uint8_t g = 255, uint8_t b = 255, uint8_t a = 255);
    static bool ColorCmp(const SDL_Color &a, const SDL_Color &b);
    
protected:
    template <typename T> 
    static void DrawFillIntCKey(SDL_Surface *src, const Common::Rect &sRect, SDL_Surface *dst, const Common::Rect &dRect);
    template <typename T> 
    static void DrawFillIntACpy(SDL_Surface *src, const Common::Rect &sRect, SDL_Surface *dst, const Common::Rect &dRect);
    static void DrawFillIntCpy(SDL_Surface *src, const Common::Rect &sRect, SDL_Surface *dst, const Common::Rect &dRect);
    
private:
    GFXEngine();
    ~GFXEngine();

    int _syncInEffect = 1;     // the screen-sync value really in effect (SetScreenSync)
    
    void AddGfxMode(const GfxMode &md);
    uint32_t CursPix(uint8_t *data, int ofs, int bpp);
    
    static int EventsWatcher(void *, SDL_Event *event);

public:
    virtual size_t func0(IDVList &stak);
    virtual size_t raster_func198(const Common::FLine &arg);
    virtual size_t raster_func199(const Common::Line &arg);
    virtual size_t raster_func200(const Common::FLine &arg);
    virtual size_t raster_func201(const Common::Line &r);
    virtual size_t raster_func202(rstr_arg204 *arg);
    virtual size_t raster_func204(rstr_arg204 *arg);
    virtual void raster_func207(int id, TileMap *tiles);
    virtual TileMap *raster_func208(int id);
    virtual int raster_func208(TileMap *tiles);
    
    virtual void ProcessDrawSeq(const CmdStream &cmdline, const CmdIncludes *arr = NULL);
    
    virtual void raster_func210(const Common::FRect &arg);
    virtual void raster_func211(const Common::Rect &arg);
    virtual void BeginScene();
    virtual void EndScene();
    virtual size_t raster_func217(SDL_Color color);
    virtual void raster_func218(rstr_218_arg *arg);
    virtual void raster_func221(const Common::Rect &arg);
    virtual void BeginFrame();
    virtual void EndFrame();
    virtual void SetColorEffectsPowers(const std::vector<ColorFx> &arg);

    virtual bool AllocTexture(ResBitmap *arg);
    virtual void FreeTexture(ResBitmap *arg);

    // SetRenderStates only issues a glBindTexture / GLBindBuffer when the name
    // DIFFERS from the cached one. So the moment a GL name is deleted, the
    // cache has to forget it: GL hands freed names straight back to the next
    // glGenTextures / glGenBuffers, and a recycled name that still matches the
    // cache would be "bound" without ever being bound - its upload and its
    // filter/wrap parameters would land on whatever is really bound instead,
    // leaving the new object with no storage at all. Call these BEFORE the
    // delete, from every site that deletes a texture or a buffer.
    void ForgetTexture(uint32_t tex);
    void ForgetBuffer(uint32_t buf);
    virtual void display_func271(IDVPair *stak);
    virtual void SaveScreenshot(const std::string & screenName);
    virtual void windd_func320(IDVPair *);
    virtual void windd_func321(IDVPair *);
    virtual void windd_func322(windd_dlgBox *dlgBox);
    
    virtual const std::vector<TGFXDeviceInfo>& GetDevices();
    virtual void SetDeviceByGUID(const std::string &guid, bool writefile = true);

    
    void MeshMakeVBO(TMesh *);
    void MeshFreeVBO(TMesh *);
    

    virtual void setWDD_cursor(int arg);
    virtual void setWDD_disLowRes(int arg);
    virtual void setWDD_16bitTex(int arg);
    virtual void setWDD_drawPrim(int arg);

    virtual int getWDD_16bitTex();
    virtual int getWDD_drawPrim();
    
    
    
    virtual void SetPalette(UA_PALETTE &pal);
    virtual void SetPen(SDL_Color pen);
    virtual void setRSTR_BGpen(uint32_t pen) {};
    virtual void setRSTR_shdRmp(ResBitmap *rmp) {};
    virtual void setRSTR_trcRmp(ResBitmap *rmp) {};
    virtual void setRSTR_FGApen(uint32_t pen) {};

    virtual UA_PALETTE *GetPalette();

    virtual int16_t GetScreenW() const { return _resolution.x; }
    virtual int16_t GetScreenH() const { return _resolution.y; }
    virtual Common::Point GetScreenSize() const { return _resolution; };
    
    
    
    
    // windd methods
    size_t windd_func0(IDVList &stak);

    virtual void setW3D_texFilt(int arg);

    void draw2DandFlush();
    void TimedEndFrame2D();
    
    void DrawVtxQuad(const std::array<GFX::TVertex, 4> &vtx);

    int LoadFontByDescr(const std::string &fontname);
    void matrixAspectCorrection(mat3x3 &inout, bool invert);
    void getAspectCorrection(float &cW, float &cH, bool invert);

    void setFrustumClip(float near, float far);

    virtual void ConvAlphaPalette(UA_PALETTE *dst, const UA_PALETTE &src, bool transp);

    virtual SDL_Surface *CreateSurfaceScreenFormat(int width, int height);
    virtual SDL_Surface *ConvertToScreenFormat(SDL_Surface *src);
    
    static SDL_Surface *ConvertSDLSurface(SDL_Surface *src, const SDL_PixelFormat * fmt);
        
    void fpsLimitter(int value, bool exact = false);   // exact: 60 is a real 60 (else gfx.maxfps 60 = the screen)
    void BenchUncap(bool on);
    void ApplyFramePacing();   // swap interval (screen sync) + the frame cap that follows it
    int SetScreenSync(int value); // checked swap-interval change; returns the value in effect (src/screen_sync.h)
    void ApplyFrameCap();      // the frame cap for the interval in effect
    int SyncInEffect() const { return _syncInEffect; }
    
    float GetColorEffectPower(int id);
    
    Common::Point ConvertPosTo2DStuff(const Common::Point &pos);
    bool PointerInBar(const Common::Point &drawable);   // in a black bar of a boxed frame (Aspect AUTO / KEEP 4:3 / FILL)
    
    void RenderingMeshOld(TRenderNode *mesh);
    void RenderingMesh(TRenderNode *mesh);
    void RenderNode(TRenderNode *node);
    void Rasterize(uint32_t RasterEtapes = RASTER_ALL);
    void DrainQueue(std::vector<TRenderNode *> &queue, bool glow);
    // VR: draw the queued render lists `passes` times (once per eye) without
    // re-queueing; before(i)/after(i) bind targets and set the per-pass
    // projection. Lists are sorted once and cleared at the end.
    void RasterizePasses(int passes, const std::function<void(int)> &before, const std::function<void(int)> &after);

    // VR (src/vr): when on, "the screen" is the backend's offscreen panel
    // (defaultFbo()), the colour-effects FBO path is disabled, and blending
    // writes destination alpha as premultiplied coverage (blendSep) so the
    // panel can be composited over the eyes. Off = every path unchanged.
    void SetVRMode(bool on, uint32_t (*defaultFbo)(), void (*blendSep)(GLenum, GLenum, GLenum, GLenum));
#ifdef UA_VR_ENABLED
    // VR diorama: four view-space clip planes (a, b, c, d: keep a x + b y + c z + d >= 0)
    // for the world shaders; NULL = off (all zero).
    void SetVRClipPlanes(const float *planes16);
private:
    void VRClipUniforms(uint32_t prog, const float *planes16);
    float _vrClip[16] = {0};
    bool _vrClipOn = false;
public:
    // VR diorama static batching (yw_game.cpp): while a capture list is set,
    // QueueRenderMesh copies each node there instead of queueing it; while
    // drop is on, it discards the node (an emit-only pass). Both off = unchanged.
    void VRSetCapture(std::vector<TRenderNode> *list) { _vrCapture = list; }
    void VRSetDropQueue(bool drop) { _vrDropQueue = drop; }
    bool VBOEnabled() const { return _vbo; }
    uint32_t VRQueuedCount() const { return _vrQueued; } // nodes queued so far (window budget)
private:
    uint32_t _vrQueued = 0;
    std::vector<TRenderNode> *_vrCapture = NULL;
    bool _vrDropQueue = false;
public:
#endif
    // perf (VR only): end of an XR frame. Fences the UBO ring segment this
    // frame wrote and moves to the next one (see CommitUBOParameters).
    void VRFrameBoundary();
    bool VRMode() const { return _vrMode; }
    // the frame's framebuffer: VR's target, the offscreen render target (UpdateRenderTarget), else the window's
    // (during a scaled world pass: the render scale's world target)
    uint32_t DefaultFBO() const { return _vrDefaultFbo ? _vrDefaultFbo() : (_wsActive ? _wsFbo : _rtFbo); }
    
    void QueueRenderMesh(TRenderNode *mesh);
    TRenderNode &AllocRenderNode() { return _renderNodesCache.GetNext(); };
    
    float GetAlpha() const { return _alpha / 255.0; };
    
    GfxStates& States() { return _states; };
    const GfxStates& GetLastStates() { return _lastStates; };
    
    const TShaderProg &GetStdShaderProg() { return _stdShaderProg; }; 
    bool RenderV2() const { return _renderV2; };
    void SetRenderV2(bool on);   // gfx settings: V2 level at level load
    void SetGround(bool on);     // gfx settings: FLOOR level at level load (needs V2)
    void InitV2Program();
    // Uploads an RGBA image as-is (no palette/pixfmt conversion), mipmapped,
    // GL_REPEAT. For modern asset maps (albedo/normal/ORM/emissive).
    // customMips (optional): authored mip levels 1..N (level i must be
    // max(1,w>>i) x max(1,h>>i)); they are uploaded as-is and only the levels
    // below N are generated (from level N). Empty/NULL = today's path.
    // srgb: upload as GL_SRGB8_ALPHA8 (V2 albedo; see V2AlbedoSrgb()).
    ResBitmap *LoadRawTexture(SDL_Surface *src, const std::vector<SDL_Surface *> *customMips = NULL, bool srgb = false);
    // V2 albedo maps are uploaded as sRGB textures (linear-light filtering and
    // mips) unless UA_R2_SRGBTEX=0.
    bool V2AlbedoSrgb() const;
    // Pre-compressed map (DDS with DX10 header: BC1 / BC3 / BC5 / BC7, full
    // mip chain in the file) uploaded with glCompressedTexImage2D. srgb picks
    // the sRGB GL variant for BC1/BC3/BC7 (same bits). Returns NULL when the
    // file is malformed or the GL lacks the format - the caller falls back to
    // the PNG.
    ResBitmap *LoadDdsTexture(const std::string &path, bool srgb);
    // KTX 1.1 with a pre-built mip chain of ASTC LDR blocks (Quest data set,
    // tools/vr/quest_texconv.py). NULL when the GL has no ASTC.
    ResBitmap *LoadKtxTexture(const std::string &path, bool srgb);
    // Compressed-format support detected at GL init (log line "texcomp: ...").
    struct TexCompCaps { bool s3tc = false, s3tcSrgb = false, rgtc = false, bptc = false; };
    const TexCompCaps &GetTexCompCaps();
    
    void SetRenderStates(int arg);
    
    void BindVBOParameters(TShaderProg &shader);
    
    void CommitUBOParameters();
    
    void SetProjectionMatrix(const mat4x4f &mat);
    void SetModelViewMatrix(const mat4x4f &mat);
    
    const mat4x4f &GetProjectionMatrix() const { return _frustum; }; 
    float GetProjectionNear() const { return _frustumNear; }; 
    float GetProjectionFar() const { return _frustumFar; }; 
    // width in logical pixels of a button / menu caption as it is drawn (the TTF menu font); -1 = no TTF font
    int TextWidth(const std::string &text);   // (glyph fallback aware)
    // Glyph fallback for a text the UI font cannot draw (a player's callsign in Cyrillic or Japanese while the
    // interface font is Latin-only): such a text, and only such a text, is measured and drawn with the first bundled
    // face that has all its characters: Liberation Sans (the engine's alias for Arial: Latin, Cyrillic, Greek), else
    // Textar (its alias for the Japanese 1998 font). A text the UI font can draw takes the unchanged path.
    bool TextNeedsFallback(const std::string &text);
    
protected:
    void initPolyEngine();

    void MaybeSaveShot();
    void DrawScreenText();
    void AddScreenText(const std::string &string, int p1, int p2, int p3, int p4, int flag);
    void DrawTextEntry(const ScreenText *txt);
    void DrawTextEntryFont(const ScreenText *txt);
    int FallbackFor(const std::string &text);   // the fallback face for a text (-1: the UI font draws it)
    bool EnsureFallbackFont(int i);
    void ReleaseFallbackFont();

    
    void win3d_func274__sub0(FSMgr::FileHandle *fil);

    static SDL_Cursor *wrapLoadCursor(const char *name);

    void _setFrustumClip(float near, float far);
    
    void sub_420EDC(Common::Line line, uint8_t r, uint8_t g, uint8_t b);
    char * windd_func322__sub0(const char *box_title, const char *box_ok, const char *box_cancel, const char *box_startText, uint32_t timer_time, void (*timer_func)(int, int, int), void *timer_context, int replace, int maxLen);
    
    void ApplyResolution();
    void UpdateAspectCorrection();

    bool SetResVariables(Common::Point res);
    

public:
    //Data
    //static constexpr const char * __ClassName = ;
    
    
public:
    static GFXEngine Instance;
    
private:
    std::vector<GfxMode> graphicsModes;
    int _modeListDisplay = 0;
    float _modeListRatio = 1.0f;
    bool _modeListStale = false;
    bool _modeListNativeNeedsPixels = false;
    std::vector<Common::Point> _keptModes;
    uint32_t _modeListGen = 0;
    std::array<SDL_Cursor *, 11> cursors;
    std::array<CursorImage, 11> cursorImages;
    int CurrentCursorID = -1;
    GfxMode GfxSelectedMode;
    uint32_t _rtFbo = 0, _rtColor = 0, _rtDepth = 0, _rtResolveFbo = 0, _rtResolveTex = 0;
    int _rtSamples = 0;
    Common::Point _rtSize;
    void FreeRenderTarget();
    void PresentRenderTarget(bool afterSwap);
    static void PresentRenderTargetCb(bool afterSwap);
    GLint _rtPresentVp[4] = {0, 0, 0, 0};   // the frame's viewport and scissor, put back after the swap
    bool _rtPresentScissor = false;
#ifdef UA_TEST_HOOKS
    static void TestWindowProbeCb(bool presented, bool afterSwap);   // UA_WIN_PROBE (gfx.cpp)
#endif
    void DrawTextureQuad(uint32_t tex);
    uint32_t _wsFbo = 0, _wsColor = 0, _wsDepth = 0, _wsResolveFbo = 0, _wsResolveTex = 0, _wsPrevFbo = 0;
    int _wsSamples = 0, _wsWantSamples = 0;
    int _wsPrevVp[4] = {0, 0, 0, 0};
    bool _wsActive = false, _wsBroken = false;
    Common::Point _wsSize;
    void FreeWorldTarget();
    void DropWorldTarget();
    uint32_t _wsFormat = 0;
    static int RenderScaleLevel();
    
    SDL_Surface *ScreenSurface = NULL;
    GLuint screenTex = 0;

    // Tiled screen-surface upload (only when UiScale() > 1).
    // At UI 3x the 2D surface is 1920x1440 (11 MB) and was cleared + uploaded
    // whole every frame although in-game the HUD covers ~130 of 1350 64x32 tiles
    // (Apple M-series 4K L7575: +1.3 ms per frame, the main cost of Low/Medium). Every
    // writer into Screen() marks its destination tiles (MarkScreen); only marked
    // tiles are cleared, and only tiles marked now or non-empty on the GPU are
    // uploaded; an all-empty frame skips the quad. Pixel output is identical
    // (an unmarked tile is all zero = cleared). UA_UI_TILED=0 = the old full
    // path, =2 = also scan the surface and report/repair any unmarked tile.
    bool _scrTiled = false;
    int _scrTilesX = 0, _scrTilesY = 0;
    std::vector<uint8_t> _scrTileNow;      // written since the last clear (cleared next)
    std::vector<uint8_t> _scrTileGpu;      // non-zero in the GPU texture
    bool _scrGpuAny = true;
    int _scrVerify = 0;                    // UA_UI_TILED=2: also scan, report + repair unmarked tiles
    // Classic 1x layer (Sharpening Off): each frame the non-zero tiles are found by a scan
    // (no writer has to mark anything), and only those plus the tiles that just went empty
    // are uploaded, as row runs; nothing on screen or on the GPU = no quad. UA_UI_1XSCAN=0 =
    // the old whole-layer upload.
    bool _scr1x = false;
    std::vector<uint8_t> _scr1xNow;
    void ScanScreenTiles(std::vector<uint8_t> &out);
    // UI graphics: bounding boxes (in tiles) of the 4-connected groups of set tiles
    // in mask, merged while they overlap - one upload / one scissored draw per HUD
    // element instead of one per tile run (100+ GL calls per frame at 4K).
    void TileBoxes(const std::vector<uint8_t> &mask, std::vector<SDL_Rect> &out);
    std::vector<SDL_Rect> _scrBoxes;
    std::vector<uint8_t> _scrMask;
    std::vector<int> _scrStack;
    void ClearScreenSurface();
public:
    // Every software write into Screen() at UiScale() > 1 reports its destination
    // rect (surface pixels; clipped here). No-op on the classic path.
    void MarkScreen(int x, int y, int w, int h);
    void MarkScreen(const SDL_Rect &r) { MarkScreen(r.x, r.y, r.w, r.h); }

    // Retained UI region (the host station map) on the tiled path. A big map window
    // re-rasterised its whole area into the hi-density layer every frame and every
    // tile of it was cleared and uploaded again (1/4 of a 1080p screen at 3x = ~19 MB
    // per frame). Now the map is drawn when anything the player can see about it
    // changes (key: window, zoom, scroll, buttons, mouse markers, selection) and
    // otherwise at most UA_MAP_HZ times a second (default 30, 0 = every frame);
    // between draws its tiles stay on the CPU surface and on the GPU untouched, and
    // only tiles something else drew into are copied back from the last drawing.
    // RegionSlot(): at the map's draw slot, logical rect, key = everything visible,
    // keyA = the window/sector layer alone. Returns 0 = the last drawing is in place
    // (draw nothing), 1 = draw it all (RegionLayerDone() after the window/sector layer,
    // RegionDrawn() after the unit layer), 2 = the window/sector layer is back in place:
    // draw the unit layer only, then RegionDrawn().
    int RegionSlot(int lx, int ly, int lw, int lh, uint64_t key, uint64_t keyA);
    // The region can be used at all (tiled sharp layer, rate > 0): callers skip their key
    // hashing when it can't.
    // With the separate hi-res text layer (every Interface size above 1x, TV mode) the map's own
    // text is kept as well and put back on reuse, as the in-mission windows do (WinSlot); that
    // part follows the window switch (UA_WIN_CACHE=0: drawn every frame there, as before).
    bool RegionEligible() const { return _scrTiled && _rg.On() && (!TextSurface || _winCacheOn); }
    bool ShaderRenderer() const { return _vbo; }   // false = the legacy GL path (gfx.vbo=0): no shader fade
    // View shape (GfxSettings): fade by true distance (round, the 1998 look) or by view depth.
    void SetFadeRound(bool round);
    float _fogFlag = 1.0f;     // the Fog.x / AlphaFog.x "on" value: 1 depth, 2 true distance (desktop)
    void RegionLayerDone();
    void RegionDrawn();
private:
    UiRegion::Tracker _rg;
    std::vector<uint32_t> _rgSnap;         // the region's pixels right after its last drawing
    std::vector<uint32_t> _rgA;            // ... right after its window/sector layer
    void RegionFrameEnd();
    int _rgIdleFrames = 0;                 // frames without the region (buffers freed after a while)
    static const size_t kRegionBudget;     // snapshot + layer copy bytes, above it: drawn every frame
    double _rgDrawT0 = 0, _rgDrawMs = 0;   // UA_MAP_STATS: time spent drawing the map
    long _rgWhy[8] = {0};                  // UA_MAP_STATS: slots by reason to draw (ui_region.h Tracker::LastWhy)
    UiRegion::Rect _rgUnderBox;            // UA_MAP_STATS: the last box drawn under the map (surface px)
    void RegionClearTiles();               // zero the tiles the tracker lists (held drawing dropped)
    // the map's text in the hi-res text layer (as a window's, _rgWinText*): its rect (text px), the
    // exact text rects of its last drawing and of its window/sector layer alone, and the pixels of
    // those rects right after the drawing / after that layer (only the rects' pixels are valid)
    UiRegion::Rect _rgTextR;
    std::vector<SDL_Rect> _rgTextRects, _rgTextRectsA;
    std::vector<uint32_t> _rgTextSnap, _rgTextA;
    int _rgTextDrawing = 0;                // 1 = the map's window/sector layer is being drawn, 2 = its unit layer
    bool RgTextPutBack(const std::vector<SDL_Rect> &rects, const std::vector<uint32_t> &px);
    bool RgTextKeep(const std::vector<SDL_Rect> &rects, std::vector<uint32_t> &px);
    // UA_WIN_VERIFY=1 (test builds): a hash of everything the map's drawing draws (its draw streams, lines,
    // colours, clips), so a fresh drawing can be told to show exactly the same picture (MapVerifyEnd)
    bool _vHashOn = false;
    uint64_t _vHash = 0, _rgHashA = 0, _rgHashFull = 0;
#ifdef UA_TEST_HOOKS
    void VHash(const void *p, size_t n) { if ( _vHashOn ) _vHash = UiRegion::HashBytes(_vHash, p, n); }
#else
    void VHash(const void *, size_t) {}   // (release builds: no map verifier)
#endif
    std::vector<uint32_t> _mapVerifyBuf, _mapVerifyTextBuf;
    UiRegion::Rect _mapVerifyT;
    long long _mapVerifyChecked = 0, _mapVerifyBad = 0, _mapVerifySkipped = 0, _mapVerifyMoved = 0;
public:
    // UA_WIN_VERIFY=1 (test builds): on a frame that reuses the map (all of it, or its window/sector layer),
    // the caller draws it again between these two; the fresh drawing (both layers) is compared with the
    // reused picture when it draws exactly what the kept one drew (else: units moved since, not compared),
    // and the reused picture is put back.
    bool MapVerifyBegin();
    void MapVerifyEnd();
    const UiRegion::Tracker &RegionTracker() const { return _rg; }

    // Retained in-mission windows (Squadron manager, Messages, Paused menu, build list, ...)
    // on the same tiled path. Each window's whole picture is described by its draw streams,
    // so the caller's key is a hash of those streams: an unchanged key means an unchanged
    // picture, and the window's last drawing is reused (its tiles stay on the CPU surface
    // and on the GPU); any change (selection, scrolling, hover, a number, a new line) changes
    // the key and the window is drawn again in that same frame. No timed redraw.
    // WinSlot(): at the window's draw slot, id 0..kWinRegions-1, logical rect. true = draw
    // it now and then call WinDrawn(id); false = its last drawing is in place.
    // A window that overlaps a region (map or window) already placed this frame is drawn
    // as before (no reuse) for that frame. UA_WIN_CACHE=0 turns it off (A/B).
    static const int kWinRegions = 8;
    static const int kMapProbe = kWinRegions;   // the map's slot in the probe arrays (WinProbeBegin)
    // Also with the hi-res text layer (larger Interface sizes, the default Auto size): the
    // window's own text is kept as well and put back on reuse, and later tiles still clear the
    // glyphs under them (system/text_cover.h).
    bool WinEligible() const { return _scrTiled && _winCacheOn; }
    bool WinSlot(int id, int lx, int ly, int lw, int lh, uint64_t key);
    void WinDrawn(int id);
    // After WinDrawn: while WinProbeBegin(id) is true the caller draws the window again, then WinProbeEnd(id).
    bool WinProbeBegin(int id);
    // the map's drawing starting now may be followed by probe drawings (the caller keeps what they need)
    // the map's drawing may be followed by probe drawings (its caller then keeps a copy of the unit layer's stream):
    // only when the probe gate allows them, so that a map drawn every frame copies nothing
    bool MapProbeMayFollow() const { return _rgWinUnderRecent[kMapProbe] > 0 && _winCacheOn && _winOverOn == 1 && !_blendTiles.empty() && RgMayProbe(kMapProbe, _rgMapTimerOnly); }
    void WinProbeEnd(int id);
    // UA_WIN_VERIFY=1 (debug): on a reuse frame the caller draws the window anyway between
    // these two; the fresh drawing is compared with the reused pixels (counted, reported) and
    // the reused pixels are put back, so the picture shown is still the reused one.
    bool WinVerifyOn() const { return _winVerify; }
    void WinVerifyBegin(int id);
    void WinVerifyEnd(int id);
    // Bumped whenever a tile sheet or the UI font changes (part of every window key).
    uint64_t UiArtGen() const { return _uiArtGen; }
private:
    UiRegion::Tracker _rgWin[kWinRegions];
    std::vector<uint32_t> _rgWinSnap[kWinRegions];
    int _rgWinIdle[kWinRegions] = {0};
    std::vector<UiRegion::Rect> _rgPlaced;   // rects of the regions placed this frame (map + windows)
    bool _winCacheOn = true;
    bool _winTrackersOn = false;             // window trackers set up (tiled layer and not UA_WIN_CACHE=0 at setup)
    bool _winVerify = false;
    bool _rgVerifyMute = false;              // verify redraw: MarkScreen leaves the trackers alone
    std::vector<uint32_t> _winVerifyBuf, _winVerifyTextBuf;
    TextCover::Drawn _verifyDrawnSave;       // the text cover list before a verify redraw (put back after it)
    // the window's text in the hi-res text layer: its rect (text px), the exact text rects it
    // drew (put back on reuse, for the upload, the next frame's clear and the text cover) and
    // the pixels of that rect right after its drawing
    UiRegion::Rect _rgWinTextR[kWinRegions];
    std::vector<SDL_Rect> _rgWinTextRects[kWinRegions];
    std::vector<uint32_t> _rgWinTextSnap[kWinRegions];
    bool _rgWinTextSpill[kWinRegions] = {false};
    std::vector<SDL_Rect> _textRectsFrame;   // exact text rects drawn this frame (text under a window?)
    uint64_t _rgWinLastKey[kWinRegions] = {0};
    int _rgWinFreshRun[kWinRegions] = {0};   // consecutive slots with a new key
    long _rgWinWhy[kWinRegions][6] = {{0}};  // UA_WIN_STATS: redraws by new key, text under, text outside, drawn under, drawn outside, other
    UiRegion::Rect _rgWinUnderBox[kWinRegions];   // UA_WIN_STATS: the last box drawn under it (surface px)
    int _winDrawing = -1;                    // the window being drawn in its slot (its text is recorded)
    // Something drawn under a window (a unit's marker or life bar under the mouse, beside a big window; units'
    // markers behind the map):
    // the window is drawn twice more for its copy (over an empty rect, over a probe colour), which tells
    // per pixel whether it sets it or lets what is under it through (UiRegion::ProbeClassify); its copy is
    // then reused over such things too, composed exactly (UiRegion::ComposeOver). UA_WIN_OVER=0: not done.
    // (index kMapProbe = the map: its REPLAY frames are composed the same way)
    std::vector<uint8_t> _rgWinPass[kWinRegions + 1];     // per pixel of the saved drawing: 1 = lets the underlay through
    std::vector<uint8_t> _rgWinTileOk[kWinRegions + 1];   // per surface tile: composable with anything drawn under it
    bool _rgWinComp[kWinRegions + 1] = {false};           // the two above describe the saved drawing
    int _rgWinUnderRecent[kWinRegions + 1] = {0};         // frames left in which a new drawing is probed
    long _rgWinOver[kWinRegions + 1] = {0};               // UA_WIN_STATS: reused over something drawn under it
    int _winProbePending[kWinRegions + 1] = {0};          // after WinDrawn: bit 0 = drawing over an empty rect, bit 1 = over the probe colour
    bool _winProbeDefer[kWinRegions + 1] = {false};       // the tracker's Drawn waits for the probes
    bool _winProbeOk[kWinRegions + 1] = {false};
    bool _winProbeUnder[kWinRegions + 1] = {false};
    bool _winTextUnder[kWinRegions + 1] = {false};        // text was drawn under it at this frame's slot
    bool _winVerifyOver = false;                      // this reuse was composed over an underlay (_winVerifyUnder)
    bool WinOverWanted();   // UA_WIN_OVER=1 (off by default)
    bool WinOverOn();       // wanted, and the blend mask exists
    bool WinUnderComposable(int id, const UiRegion::Rect &r) const;
    int RgBlendTiles(int id) const;

    int _winProbeBit = 0;
    // a window whose probed copy was refused because what is drawn under it blends with it is probed again only
    // after a while, not on every drawing
    long long _rgFrame = 0;                           // frames counted at RegionFrameEnd
    long long _rgWinProbeAt[kWinRegions + 1] = {0};       // frame of the window's last probe drawings
    // probes only for a drawing that holds still and has paid off: the key unchanged since the last slot, key
    // changes seldom (gap estimate), never for a timed redraw alone, and backed off after copies that were not
    // reused at least twice (or refused over a blending underlay)
    UiRegion::ProbeGate _rgGate[kWinRegions + 1];
    int8_t _rgFrameKind[kWinRegions + 1] = {-1, -1, -1, -1, -1, -1, -1, -1, -1};   // this frame: drawn / reused / probed (ProbeGate::FrameTime at the frame end)
    uint64_t _rgMapLastKey = 0;
    long _rgWinProbeDraws[kWinRegions + 1] = {0};     // UA_*_STATS: probe drawings made
    double _frameMsAvg = 16.0, _frameEndLast = 0;     // running frame time (the map's probes need >= 6 frames a map period)
    int _rgHz = 30;
    bool RgMayProbe(int id, bool timerOnly) const;    // probe drawings allowed for this drawing (UiRegion::ProbeGate)
    // tiles a destination-dependent (blended) blit touched during the current region drawing (never composed)
    std::vector<uint8_t> _blendTiles;
    bool _blendTrack = false;
    bool _rgMapTimerOnly = false;                     // the map's slot was due for its timed redraw alone
    void BlendTrackStart() { if ( !_blendTiles.empty() ) { std::fill(_blendTiles.begin(), _blendTiles.end(), 0); _blendTrack = true; } }
    // text-layer pixels a fresh drawing of surface rect r would cover (TextCover::CoveredText) together with the
    // region's own text rect T: text already drawn there makes a reuse wrong
    UiRegion::Rect UnderTextRect(const UiRegion::Rect &r, const UiRegion::Rect &T) const;
    // room to put n kept text rects back this frame (frame list, upload list, cover list), taken before a reuse so
    // that putting them back cannot fail half way; false = no memory (the region is drawn instead)
    bool TextPutReserve(size_t n);
    size_t RgWindowsResident() const;                 // bytes of the windows' saved copies and the probe working copies
public:
    void NoteBlit(SDL_Surface *src, SDL_Surface *dst, const SDL_Rect *dr);   // every SDL blit in gfx.cpp
    void WinProbeAbort(int id);                       // a caller could not set up the probe drawings: no composing
private:

    UiRegion::Rect _winProbeT;                        // the text layer's rect kept across the probe drawings
    bool _winProbeDirty = false;                      // the probed rect still holds probe pixels (put back at the finish)
    // the 2D drawing state a drawing starts from (clip, pen colour): taken at the slot, given back before each
    // probe drawing (the map's window layer draws with the clip something earlier in the frame left; its unit
    // layer leaves its own clip behind)
    Common::Rect _probeClip[kWinRegions + 1];
    SDL_Color _probePen[kWinRegions + 1];
    Common::Rect _winProbeClipAfter;
    SDL_Color _winProbePenAfter = {0, 0, 0, 0};
    int _winOverOn = -1;
    std::vector<uint32_t> _winProbeSave, _winProbeTextSave, _winVerifyUnder, _mapVerifyUnder;
    long long _winProbeLast = 0;                      // frame of the last probe drawing (working copies freed after ~10 s)
    bool _mapVerifyOver = false;                      // this map reuse was composed over an underlay (_mapVerifyUnder)
    UiRegion::Tracker &PTr(int id) { return id == kMapProbe ? _rg : _rgWin[id]; }
    const UiRegion::Tracker &PTr(int id) const { return id == kMapProbe ? _rg : _rgWin[id]; }
    std::vector<uint32_t> &PSnap(int id) { return id == kMapProbe ? _rgSnap : _rgWinSnap[id]; }
    const UiRegion::Rect &PTextR(int id) const { return id == kMapProbe ? _rgTextR : _rgWinTextR[id]; }
    static const uint32_t kWinProbe = 0x7F3B5D29u;   // the probe colour (any value: see ProbeClassify)
    UiRegion::Rect WinTextRect(int lx, int ly, int lw, int lh) const;
    long long _winVerifyChecked = 0, _winVerifyBad = 0, _winVerifySkipped = 0;
    uint64_t _uiArtGen = 1;
    bool RgHeld(size_t t) const;             // held by any region (kept over the frame-start clear)
    bool RgSkipUpload(size_t t);             // kept by any region (already on the GPU)
    bool RgAnyHeld() const;
    bool RgPlacedOverlap(const UiRegion::Rect &r) const;
    void WinClearTiles(int id);
    void ClearRetainedTile(int x, int y, int w, int h);
    // a draw step failed during the current retained drawing (glyph render, blit, hi-density sheet, hi-res
    // font): WinDrawn / RegionDrawn then keep nothing of it
    bool _drawFail = false;
    long long _rgWinDrawFails = 0;
    enum { DRAWFAIL_GLYPH = 0, DRAWFAIL_SHEET = 1 };
    bool DrawFailAid(int kind);
    int _drawFailLeft[2] = {0, 0};
public:
    void ArmDrawFail(int glyphs, int sheets) { _drawFailLeft[0] += glyphs; _drawFailLeft[1] += sheets; }   // (test aid)
private:
    void WinStatsLine(double now);
    void WinAbFrame();
    bool _winAbMission = false;
    double _winAbPeriod = -1.0;
    uint64_t _winAb2D[3] = {0, 0, 0};
    uint64_t _winAbBytes = 0;
public:
    void WinAbMissionFrame() { _winAbMission = true; }   // UA_WIN_AB: this frame is a mission frame
    // UA_WIN_AB: CPU time of the 2D work (in-mission drawing, upload, layer clears) of this frame
    bool WinAbOn() const { return _winAbPeriod > 0.0; }
    void WinAbAdd2D(uint64_t ticks, int kind = 0) { _winAb2D[kind] += ticks; }   // 0 drawing, 1 upload, 2 clear
    void WinAbAddBytes(uint64_t n) { _winAbBytes += n; }
private:

    // Hi-res UI text layer: an RGBA surface the size of the real drawable that
    // only ever holds classic ScreenText glyphs, composited as a second
    // fullscreen quad right after the (logical-resolution) screen quad.
    SDL_Surface *TextSurface = NULL;
    GLuint textTex = 0;

    // retained panel (PanelShow)
    uint64_t _panelKey = 0;
    uint64_t _panelFailKey = 0;      // a panel that could not be made (too big, upload failed): old path
    GLuint _panelTex[2] = {0, 0};      // bitmap layer density, text layer density (0 = none)
    int _panelLw = 0, _panelLh = 0;
    bool _panelReady = false;
    bool _panelShowNow = false;        // PanelShow called this frame
    int _panelX = 0, _panelY = 0;
    GLuint _panelVbo = 0;              // the panel's own quad (the shared quad buffer is rewritten per draw: a GPU sync)
    float _panelVtxKey[4] = {0, 0, 0, 0};
    float _uiFootLastX = 0.0f, _uiFootLastY = 0.0f; // the screen layer's minify filter footprint (last frame)
    int _uiLodLast = 0;
    Common::Point _textForDrawable;        // drawable TextSurface was sized for
    std::vector<SDL_Rect> _textDirtyCur;   // regions touched this frame
    std::vector<SDL_Rect> _textDirtyPrev;  // regions to clear at BeginFrame
    TextCover::Drawn _textDrawn;           // exact text rects drawn this frame (system/text_cover.h)
    int _textCoverOn = -1;                 // UA_TEXT_COVER=0: off (A/B)
    int _textCoverStats = 0;               // UA_TEXT_COVER_STATS=1: time per frame on stdout
    uint64_t _textCoverTicks = 0;
    uint32_t _textCoverFrames = 0;
    bool TextCoverOn();
    void TextCoverStatsFrame();

    bool EnsureHiFont(int targetH);
    void TextLayerDirty(const SDL_Rect &r);
    // A tile drawn into the bitmap layer after text: clear the glyphs under its opaque pixels,
    // as the single 1998 surface did (system/text_cover.h).
    void TextLayerCover(SDL_Surface *src, const Common::Rect &sRect, const Common::Rect &dRect);
    void ClearTextLayer();

    // Hi-density UI bitmap layer
    int  _uiScale = 1;          // backing scale in use (may be below the wanted one, see RecreateScreenSurface)
    int  _uiScaleWant = 1;      // the UI pack's / setting's scale
    int  _maxTexSize = 0;
    Common::Point _surfaceRes;  // the logical size ScreenSurface was made for
    static const long long kUiBackingBudget;
    int  MaxTextureSize();
    bool _uiScaleResolved = false;
    bool _uiLetterbox = false;
    bool _uiLetterboxResolved = false;
    // Screen-fit settings
#ifdef __ANDROID__
    int  _aspectMode = 0;     // the Quest / phone: STRETCH (no AUTO there)
    int  _aspectApplied = 0;
    int  _aspectPlayer = 0;
#else
    int  _aspectMode = 3;     // DisplayLayout::ASPECT_AUTO until a profile says otherwise
    int  _aspectApplied = 3;
    int  _aspectPlayer = 3;
#endif
    int  _uiSizePlayer = 0;
    int  _uiSizeSel = 0;
    bool _tvSel = false;        // TV mode in use (the player's choice or UA_TV_MODE)
    bool _tvPlayer = false;     // what the profile saves
    bool _layoutMission = false;
    void ResolveDisplayLayoutEnv();
    Common::Point LayoutLogical(const GfxMode &picked, bool mission);
    void ResolveUiScale();
    void DrawLineUI(const Common::Line &line, uint8_t r, uint8_t g, uint8_t b);

    static const std::string _stdPShaderText;
    static const std::string _stdVShaderText;
    static const std::string _v2PShaderText;
    static const std::string _v2VShaderText;

public:
    int _forcesoftcursor;
    int _field_38;
    int _txt16bit;
    int _use_simple_d3d;
    int _disable_lowres;
    int _export_window_mode;
    int _flags;

    // From bigdata
    // \From bigdata

    int _dither;
    int _filter;
    int _antialias;
    bool _mipMaps = false;
    float _maxAniso = 0.0f;
    int _alpha;
    int _zbuf_when_tracy;
    int _colorkey;

    
    
    std::vector<TRenderNode *> _renderSolidList;
    std::vector<TRenderNode *> _renderSkyBoxList;
    std::vector<TRenderNode *> _renderZeroTracyList;
    std::vector<TRenderNode *> _renderLumaTracyList;
    
    Common::CacheStorage<TRenderNode> _renderNodesCache;

    int _sceneBeginned;

    ScreenFont _font;
    std::list<ScreenText *> _fontNodes;   // list nodes of drawn texts, taken again by the next texts (DrawScreenText)
    std::string _textRecord;              // a text command's bytes as it is read (kept between commands)
    // the glyph fallback faces (TextNeedsFallback): [0] Liberation Sans, [1] Textar
    TTF_Font *_fbFont[2] = {NULL, NULL}, *_fbFontHi[2] = {NULL, NULL};
    int _fbHeight[2] = {0, 0}, _fbHiHeight[2] = {0, 0};
    bool _fbMissing[2] = {false, false};   // that face could not be opened at that height

    float _corrW, _corrIW;
    float _corrH, _corrIH;
    bool _solidFont;
    
    bool _glext = false;
    bool _vbo = false;
    bool _texEnv = true;       // the context has a texture environment (not a core or forward-compatible profile)
    
    // Display class
    SDL_Color _field_4 = {0}; // Color?
    Common::Rect _clip;
    Common::Rect _inverseClip;
    std::array<TileMap *, 256> _tiles;
    int _field_54c   = 0;
    int _field_550   = 0;
    float _field_554 = 0;
    float _field_558 = 0;
    
    UA_PALETTE _palette;
    
protected:
    // Display class
    Common::Point _resolution;

    // Win3d
    mat4x4f _frustum;
    float _frustumNear;
    float _frustumFar;
    
    uint32_t _stdPsShader = 0;
    uint32_t _stdVsShader = 0;
    TShaderProg _stdShaderProg;
    // 2D layer shown smaller than its pixels (sharp UI at the game's own resolution:
    // a 3x layer on a 1x screen): an area filter instead of one bilinear tap, which
    // skipped texels and made thin icon lines crooked and soft. Compiled on first use.
    static const std::string _uiDownPShaderText;
    TShaderProg _uiDownProg;
    int32_t _uiDownFootLoc = -1;
    int32_t _uiDownLodLoc = -1;
    int _uiDownState = 0;      // 0 not tried, 1 ready, -1 off / failed

    // Reforge renderer (UA_RENDER_V2=1). A second program used ONLY for
    // meshes that carry a TPbrMaterial; every original mesh stays on
    // _stdShaderProg, so V2 cannot change a legacy pixel.
    bool _renderV2 = false;
    uint32_t _v2PsShader = 0;
    uint32_t _v2VsShader = 0;
    TShaderProg _v2ShaderProg;
    struct
    {
        int32_t SunDir = -1, SunColor = -1, Ambient = -1;
        int32_t HasNormal = -1, HasOrm = -1, HasEmissive = -1;
        int32_t RoughMetal = -1, Emission = -1;
        int32_t NormalTex = -1, OrmTex = -1, EmissiveTex = -1, AlbedoTex = -1;
        int32_t Exposure = -1, HemiUp = -1, HemiDelta = -1, ToneMap = -1;
        int32_t UseAo = -1, AlbedoLinear = -1, NormalScale = -1, Debug = -1;
        int32_t NormalRG = -1;
        int32_t Terms = -1, FarLod = -1, NormalMip = -1, FarNormLod = -1, FarGain = -1;
    } _v2Loc;
    void RenderingMeshV2Setup(TRenderNode *nod);
    // Reforge GLOW (UA_GFX_GLOW, gfx_glow.cpp): replays LUMATR draws into its mask.
    friend class GlowPass;
    // 1x1 stand-ins bound to units 1-3 when a V2 material has no
    // normal/ORM/emissive map (flat normal, white ORM, black emissive). The
    // shader never samples them (Has* = 0), but every active sampler must
    // see a complete texture or macOS GL logs "unit N ... is unloadable ...
    // using zero texture" (backlog #50). Created on first need, never cached
    // in the state machine, deleted with the V2 program.
    uint32_t _v2DefaultTex[3] = {0, 0, 0};

    // Reforge ground (UA_RENDER_V2=1 + UA_R2_GROUND=1, ground.cpp). A third
    // program, used ONLY for draws whose texture is a tagged ground atlas;
    // off = never compiled, no texture loaded, draw path unchanged.
    bool _groundOn = false;
    TShaderProg _gndShaderProg;
    uint32_t _gndVs = 0, _gndPs = 0;
    void GroundInit();
    bool GroundBuildProgram();
    void GroundDeinit();
    bool GroundUse(const TRenderNode *nod) const;
    void RenderingMeshGroundSetup(TRenderNode *nod);
    int _gndAtmos = 0;          // the ground program was compiled from the ATMOS variant text

public:
    // Reforge ATMOSPHERE (atmos.h / atmos_gl.cpp). Nothing here runs at ATMOS 0.
    void AtmosRefresh();                         // level load, after Atmos::OnLevelLoad
    void AtmosDrawWeather(float dtSec);          // level 3, after the world frame (depth test, no z write)
    static std::string AtmosVariant(const std::string &src, int kind); // 1 V2 VS, 2 V2 PS, 3 ground VS, 4 ground PS
    void AtmosGroundUniforms(uint32_t prog);     // ground program: per-level atmos uniforms
protected:
    bool AtmosLegacyUse(const TRenderNode *nod, uint32_t flags) const;
    void AtmosStdSetup(const TRenderNode *nod);
    void AtmosV2Setup(const TRenderNode *nod, float sunView[3]);
    TShaderProg _atmStdProg;
    uint32_t _atmStdVs = 0, _atmStdPs = 0;
    struct { int32_t CamRot = -1, Haze0 = -1, Fog = -1, Grade = -1, Win = -1; } _atmLoc;
    uint32_t _atmLevelGen = 0;                   // bumps at every AtmosRefresh (per-level uniforms re-sent)
    int _v2Atmos = 0;                            // the V2 program was compiled from the ATMOS variant text
    int32_t _v2AtmHaze = -1, _v2AtmFog = -1;
    int32_t _v2AtmWin = -1, _v2AtmWinS = -1;      // V2 ATMOS variant: lit-window strength + mask sampler (unit 6)
    void AtmosV2Locations();                     // (re)read the V2 ATMOS variant's uniform locations
    TShaderProg _wxProg;
    uint32_t _wxVs = 0, _wxPs = 0, _wxVbo = 0, _wxVao = 0;
    int _wxCount = 0, _wxKind = 0;
    struct { int32_t ViewRot = -1, CamPos = -1, Box = -1, Vel = -1, Time = -1, Color = -1, Streak = -1,
             PtSize = -1, RScale = -1; } _wxLoc;
    double _wxTime = 0.0;
    static const std::string _gndVShaderText;
    static const std::string _gndPShaderText;
    // Reforge sun shadows (shadows.cpp, UA_GFX_SHADOWS / gfxLevel("SHADOWS")).
    // Level 0: none of this allocates or runs; _shadowFrame stays false.
    TShaderProg _shdStdProg;     // legacy receiver program (level > 0 only)
    bool _shadowWorld = false;   // the next Rasterize is the world frame
    bool _shadowFrame = false;   // shadow map valid for the draws in progress
    static int ShadowLevel();
    std::string ShadowV2PS(const std::string &src);
    void ShadowsInit();
    void ShadowsDeinit();
    void RebuildV2Program();     // delete + InitV2Program from the current texts (keeps _renderV2)
    void RebuildGroundProgram(); // delete + GroundBuildProgram (floor on only)
    void AtmosFreeLegacyProgram();
    void ShadowPass();
    void ShadowV2Draw(float farFade);
    bool ShadowLegacyReceiver(const TRenderNode *nod) const;
    // Floor program receives shadows; programs linked after ShadowsInit
    std::string ShadowGroundVS(const std::string &src);
    std::string ShadowGroundPS(const std::string &src);
    void ShadowGroundDraw();
    std::string ShadowAtmStdPS(const std::string &src); // its VS: ShadowGroundVS (same anchor)
    void ShadowAtmDraw();
    void ShadowProgramLinked(uint32_t prog);
public:
    void ShadowWorldScene();
    void ShadowsApply();         // level load (GfxSettings::OnLevelLoad): follow a SHADOWS change
    static bool ShadowHostTag() { return ShadowLevel() > 0; } // tag host-station draws (level > 0 only)
    // V2 sun as configured (UA_R2_SUN/HEMI), world space, towards the sun. THE shared sun: when ATMOSPHERE is
    // active (atmos.h) the direction is the level's sky sun; shadows/ground/glow read it from here.
    void V2SunParams(float sun[3], float *sunLin, float *ambLin, float *hemiHalf);
protected:

    // UA_FRAMETIME_LOG=<file>: one line per finished frame, inert unless set.
    FILE *_frameLog = NULL;
    uint64_t _frameLogLast = 0;
    void LogFrameTime();
    
    uint32_t _vboParams = 0;
    
    static constexpr int32_t _vboMProjOff = 0;   // 4 * 4 * 4 = 64
    static constexpr int32_t _vboMViewOff = 64;  // 4 * 4 * 4 = 64
    static constexpr int32_t _vboFogOff   = 128; // 3 * 4 = 12  ... + 4(because next vec3)
    static constexpr int32_t _vboAFogOff  = 144; // 3 * 4 = 12
    static constexpr int32_t _vboTextured = 156; // 4
    static constexpr int32_t _vboFlat     = 160; // 4
    static constexpr int32_t _vboATest    = 164; // 4
    static constexpr int32_t _vboParamsSize = 168; 
    static constexpr int32_t _vboParamsBlockBinding = 0;
    
    struct
    {
        mat4x4f Proj;
        mat4x4f View;
        float   Fog = 0.0;
        float   FogStart = 0.0;
        float   FogLength = 0.0;
        float   _pad1 = 0.0;
        float   AFog = 0.0;
        float   AFogStart = 0.0;
        float   AFogLength = 0.0;
        int32_t Textured = 0;
        int32_t Flat = 0;
        int32_t ATest = 0;
    } _vboStatesBlock;
    
    bool _vboStatesChanged = true;
    
    uint32_t _globalVao = 0;
    
    GfxStates _states;
    GfxStates _lastStates;
    
    uint32_t _stdQuadDataBuf = 0;
    uint32_t _stdQuadIndexBuf = 0;

    vec3d _normClr;
    vec3d _invClr;
    
    int32_t _colorEffects = 0;

    bool _vrMode = false;
    std::vector<uint64_t> _screenRowHash;   // VR dirty-row upload of ScreenSurface
    bool _screenHashValid = false;          // _screenRowHash describes the uploaded texture
    // perf: rows [_screenNzFirst, _screenNzLast] held the only non-zero pixels at
    // the last scan (nothing writes the surface between that scan and BeginFrame),
    // so BeginFrame clears just that band. _screenNzValid=false -> full clear.
    bool _screenNzValid = false;
    int _screenNzFirst = 0, _screenNzLast = -1;
    // perf: per row, one bit per 64-byte block that held a non-zero pixel at the
    // last scan (kScreenMaskWords x 64 blocks = up to 4096 px wide). BeginFrame /
    // the async clear zero only those blocks.
public:
    static constexpr int kScreenMaskWords = 4;
protected:
    std::vector<uint64_t> _screenRowMask;
    void ScreenClearMasked(int y0, int y1);
    // perf (VR only): colour-keyed tile fills from the draw-sequence
    // interpreter are queued and executed at the next Screen() access (or the
    // 2D upload) in parallel row bands. Every pixel still sees the same writes in
    // the same order, so the result is identical. UA_VR_2D_DEFER=0 turns it off.
public:
    struct QueuedFill { SDL_Surface *src; Common::Rect s, d; uint32_t key; };
    // perf: per source tile, one class per source row (0 mixed, 1 no key pixel,
    // 2 all key pixels), so FillRows can memcpy / skip whole rows. Built lazily,
    // dropped in FreeTexture. UA_VR_2D_FILL_ROWCLASS=0: off.
    const uint8_t *FillRowClass(const QueuedFill &f);
    std::map<std::tuple<const void *, const void *, int, int, int, int, uint32_t>, std::vector<uint8_t>> _fillRowClass;
    int _fillRowClassOn = -1;
protected:
    std::vector<QueuedFill> _fills;
    int _fillDefer = -1;
    // perf (VR only): hi-res text strips, already scaled to their footprint, so a
    // repeated string costs one fast alpha blit instead of TTF render + SDL_Blit_Slow.
    struct HiTextStrip { SDL_Surface *surf; uint32_t lastUse; };
    std::unordered_map<std::string, HiTextStrip> _hiTextCache;
    uint32_t _hiTextFrame = 0;
    int _hiTextCacheOn = -1;
    SDL_Surface *HiTextStripFor(const std::string &text, const SDL_Color &clr, int w, int h, uint32_t fmt);
    void ClearHiTextCache();
    void QueueFill(SDL_Surface *src, const Common::Rect &sRect, const Common::Rect &dRect);
public:
    void FlushFills();
    uint32_t _statFills = 0;
    uint32_t _statFlushes = 0; // perf: FlushFills runs
protected:
    void ScreenAsyncWait();
public:
    uint64_t _screenRowsUploaded = 0, _screenUploads = 0; // for the UAVR log
    // perf counters (VR only, reset by the UAVR log): draws, UBO uploads,
    // program switches and texture binds issued by the 3D pass.
    uint32_t _statDraws = 0, _statUbo = 0, _statProg = 0, _statTex = 0;
    uint32_t _statUboOverflow = 0;
    double _statClearMs = 0, _statScanMs = 0, _statUploadMs = 0; // VR 2D surface phases (summed)
protected:
    // perf: per-draw uniform block through a ring buffer instead of two
    // glBufferData calls per draw (orphan + upload). VR only; flat untouched.
    int _uboRingMode = -1;          // -1 not set up, 0 off, 1 map unsynchronized, 2 persistent map
    uint32_t _uboRing = 0;
    uint8_t *_uboRingPtr = NULL;    // persistent mapping (mode 2)
    int32_t _uboRingStride = 256;   // block size rounded to GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT
    static constexpr int kUboRingSegs = 3;
    static constexpr int32_t kUboRingSegSize = 2 << 20;
    int _uboRingSeg = 0;
    int32_t _uboRingOff = 0;
    void *_uboRingFence[kUboRingSegs] = {NULL, NULL, NULL};
    bool _uboRingBound = false;     // indexed binding 0 currently points into the ring
    void UboRingSetup();
public:
protected:
    void UploadScreenSurfaceDirty();
    uint32_t (*_vrDefaultFbo)() = NULL;
    void (*_vrBlendSep)(GLenum, GLenum, GLenum, GLenum) = NULL;
    
    uint32_t _fbo = 0;
    uint32_t _fbod = 0;
    uint32_t _fboTex = 0;
    int32_t _fboBlend = 0;
    
    uint32_t _psShader = 0;
    uint32_t _vsShader = 0;
    TColorEffectsProg _colorEffectsShaderProg;
    
    static std::vector<TGFXDeviceInfo> _devices;
};
    
static constexpr GFXEngine &Engine = GFXEngine::Instance;






    
}

#endif // ENGINE_GFX_H_INCLUDED
