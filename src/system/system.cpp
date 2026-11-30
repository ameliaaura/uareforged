#include <string>
#include <list>
#include <vector>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <SDL2/SDL_image.h>
#include <SDL2/SDL_net.h>
#include "../fmtlib/printf.h"

#include "system.h"
#include "fsmgr.h"
#include "inivals.h"
#include "gfx.h"
#include "../utils.h"
#include "../version.h"
#include "../display_layout.h"
#include "../usage_stats.h"
#include "../profile_patch.h"
#include "../folder_pick.h"
#include "../display_modes.h"
#include "../screen_sync.h"
#include "../frame_limit.h"
#include "../background_mode.h"
#include "../monitor_choice.h"


namespace System
{
bool PlatformNativeSize(int display, int *w, int *h);                 // system/display_native.cpp
bool PlatformNativeSizeEarly(int display, int *w, int *h, int *count); // Windows, before SDL starts
bool PlatformDisplayName(int display, std::string *name);               // the system's name for the display (macOS)
const char *PlatformDpiAwareness();                                   // Windows, the awareness in effect
bool PlatformDisplayScaled(int display);                              // Windows: above 96 dpi

static std::vector<std::string> CommandLine;

    
struct FontNode
{
    std::string Path;
    std::string Name;
    std::string Style;
    
    FontNode() {};
    FontNode(const std::string &p, const std::string &n, const std::string &s)
    : Path(p)
    , Name(n)
    , Style(s)
    {};
    
    FontNode(const FontNode &&fnt)
    {
        Path = std::move(fnt.Path);
        Name = std::move(fnt.Name);
        Style = std::move(fnt.Style);
    };
};

struct TFontLookup
{
    const std::string Name; // Font name or part
    const std::string Alt1;
    const std::string Alt2;
};


ResRatio::ResRatio()
{}

ResRatio::ResRatio(const Common::Point &p)
: W(p.x), H(p.y)
{
    R = (float)W / (float)H;
}

ResRatio::ResRatio(int32_t w, int32_t h)
: W(w), H(h)
{
    R = (float)W / (float)H;
}

bool ResRatio::operator==(const ResRatio &b) const
{
    if (W != b.W || H != b.H)
        return false;
    return true;
}

bool ResRatio::operator!=(const ResRatio &b) const
{
    if (W == b.W || H == b.H)
        return false;
    return true;
}

ResRatio::operator Common::Point() const
{
    return Common::Point(W, H);
}

void ResRatio::Set(int32_t w, int32_t h)
{
    W = w;
    H = h;
    R = (float)W / (float)H;
}


static std::list< SDL_EventFilter > EventHandlers;
static std::list< FontNode > FontsList;

static TFontLookup FontsLookup[]
{
    {"arial", "liberation sans", ""},
    {"dungeon", "xolonium bold", "xolonium regular"},
    {"ms sans serif", "microsoft sans serif", "liberation serif"},
    {"courier", "liberation mono", ""},
    {"small font", "press start 2p", ""},
    {"ＭＳ Ｐゴシック", "MS PGothic", "Textar"},
    {"MS PGothic", "Textar", ""}
};
    
    
static SDL_Window *window = NULL;
static SDL_GLContext cont = NULL;
static ResRatio winRes(640, 480);      // drawable PIXELS (GL)
static Common::Point winPts(640, 480);  // window size in window UNITS (SDL sizes, pointer events)
static bool curRelMouse = false;

// High-DPI drawable (Retina / Wayland scaling): off by default, so a high-DPI Mac renders
// exactly as before (window-unit resolution, scaled up by the OS). On: the drawable gets
// the panel's real pixels (sharper, up to 4x the pixels to draw). Chosen before the window
// exists, so it is stored in the app's settings folder (display.txt) and applies at the
// next start; UA_HIGHDPI=0/1 overrides (tests).
static int sHighDpiSaved = -1;     // the stored choice
static bool sHighDpiActive = false; // what this window was created with

static std::string DisplayFile()
{
    const char *d = getenv("UA_SETTINGS_DIR");
    std::string dir = (d && d[0]) ? std::string(d) : UsageStats::DefaultSettingsDir();
    return dir.empty() ? std::string() : dir + "/display.txt";
}

// display.txt: "key = value" lines (highdpi).
static std::vector<std::pair<std::string, std::string>> ReadDisplayFile()
{
    std::vector<std::pair<std::string, std::string>> kv;
    const std::string f = DisplayFile();
    if ( FILE *fp = f.empty() ? NULL : fopen(f.c_str(), "r") )
    {
        char line[512];
        while ( fgets(line, sizeof(line), fp) )
        {
            std::string l = line;
            if ( l.empty() || l[0] == ';' )
                continue;
            size_t eq = l.find('=');
            if ( eq == std::string::npos )
                continue;
            auto trim = [](std::string s) {
                size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
                return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
            };
            kv.push_back({trim(l.substr(0, eq)), trim(l.substr(eq + 1))});
        }
        fclose(fp);
    }
    return kv;
}

std::string DisplayValue(const std::string &key)
{
    for (const auto &p : ReadDisplayFile())
        if ( p.first == key )
            return p.second;
    return std::string();
}

static bool WriteDisplayFile(const std::vector<std::pair<std::string, std::string>> &kv)
{
    const std::string f = DisplayFile();
    if ( f.empty() )
        return false;
    std::string data = "; UA Reforged display settings (Options > Display and compatibility).\n";
    for (const auto &p : kv)
        data += p.first + " = " + p.second + "\n";
    return ProfilePatch::WriteFileAtomic(f, data); // checked replace (rename over an existing file fails on Windows)
}

bool SetDisplayValue(const std::string &key, const std::string &value)
{
    auto kv = ReadDisplayFile();
    bool found = false;
    for (auto &p : kv)
        if ( p.first == key )
        {
            if ( p.second == value )
                return true;
            p.second = value;
            found = true;
        }
    if ( !found )
        kv.push_back({key, value});
    return WriteDisplayFile(kv);
}

// several keys in one checked replace of display.txt; an empty value removes its key
static bool UpdateDisplayValues(const std::vector<std::pair<std::string, std::string>> &changes)
{
    auto kv = ReadDisplayFile();
    for (const auto &c : changes)
    {
        bool found = false;
        for (auto it = kv.begin(); it != kv.end(); )
        {
            if ( it->first != c.first )
            {
                ++it;
                continue;
            }
            if ( c.second.empty() || found )
                it = kv.erase(it);
            else
            {
                it->second = c.second;
                found = true;
                ++it;
            }
        }
        if ( !found && !c.second.empty() )
            kv.push_back(c);
    }
    return WriteDisplayFile(kv);
}

bool HighDpiSetting()
{
    if ( sHighDpiSaved < 0 )
        sHighDpiSaved = atoi(DisplayValue("highdpi").c_str()) ? 1 : 0;
    return sHighDpiSaved == 1;
}

void SetHighDpiSetting(bool on)
{
    if ( SetDisplayValue("highdpi", on ? "1" : "0") )
    {
        sHighDpiSaved = on ? 1 : 0;
        printf("display: high-DPI %s from the next start (%s)\n", on ? "on" : "off", DisplayFile().c_str());
    }
    else
        printf("display: could not save the high-DPI choice (%s)\n", DisplayFile().c_str());
}

bool HighDpiActive()
{
    return sHighDpiActive;
}

// Screen sync: display.txt "vsync" = the row's choice, "vsync_ini" = the gfx.vsync value it was made
// against (both absent = nothing stored), read from one snapshot of the file and written in one replace.
// Resolved again on every call (start-up, Options, Options OK, the benchmark's end), so a gfx.vsync that
// changed since the choice was made (a hand edit, the INI read again) wins and drops the choice.
#if UA_SYNC_ROW
static bool sSyncUnsaved = false;            // the last choice could not be written: kept here instead
static int sSyncMem = -1, sSyncMemIni = -1;
static int sSyncLogged = -2, sSyncLoggedIni = -2, sSyncLoggedSrc = -1;

static void StoredSync(int *stored, int *storedIni)
{
    if ( sSyncUnsaved )
    {
        *stored = sSyncMem;
        *storedIni = sSyncMemIni;
        return;
    }
    *stored = *storedIni = -1;
    for (const auto &p : ReadDisplayFile())
    {
        if ( p.first == "vsync" )
            *stored = ScreenSync::ParseStored(p.second);
        else if ( p.first == "vsync_ini" )
            *storedIni = ScreenSync::ParseStored(p.second);
    }
}

// write the pair (or clear it: -1, -1); kept in memory when the file cannot be written
static bool StoreSync(int value, int ini)
{
    const bool ok = value < 0 ? UpdateDisplayValues({{"vsync", ""}, {"vsync_ini", ""}})
                              : UpdateDisplayValues({{"vsync", std::to_string(value)}, {"vsync_ini", std::to_string(ini)}});
    sSyncUnsaved = !ok;
    sSyncMem = value;
    sSyncMemIni = ini;
    return ok;
}
#endif

int VsyncSetting()
{
    const int ini = IniConf::GfxVsync.Get<int>();
#if UA_SYNC_ROW
    int stored, storedIni;
    StoredSync(&stored, &storedIni);
    const bool applies = ScreenSync::StoredApplies(ini, stored, storedIni);
    const int v = ScreenSync::Effective(ini, stored, storedIni);
    if ( !applies && (stored >= 0 || storedIni >= 0) )
    {
        // gfx.vsync changed after the choice was made: the INI wins, the old choice goes
        if ( StoreSync(-1, -1) )
            printf("display: NUCLEUS.INI gfx.vsync (%d) changed since the Options choice: the choice is dropped\n", ini);
        else
            printf("display: NUCLEUS.INI gfx.vsync (%d) changed since the Options choice: the choice is dropped for this run "
                   "(display.txt could not be written)\n", ini);
    }
    if ( v != sSyncLogged || ini != sSyncLoggedIni || (applies ? 1 : 0) != sSyncLoggedSrc )
    {
        sSyncLogged = v;
        sSyncLoggedIni = ini;
        sSyncLoggedSrc = applies ? 1 : 0;
        if ( applies )
            printf("display: screen sync %s (Options choice; NUCLEUS.INI gfx.vsync = %d)\n", ScreenSync::Key(v), ini);
        else
            printf("display: screen sync %s (NUCLEUS.INI gfx.vsync = %d)\n", ScreenSync::Key(v), ini);
    }
    return v;
#else
    return ScreenSync::Normalize(ini);
#endif
}

void SetVsyncSetting(int value, const char *who)
{
#if UA_SYNC_ROW
    const int ini = ScreenSync::Normalize(IniConf::GfxVsync.Get<int>());
    const int v = ScreenSync::Normalize(value);
    int stored, storedIni;
    StoredSync(&stored, &storedIni);
    bool ok = true;
    if ( ScreenSync::NeedsStore(ini, v) )
        ok = StoreSync(v, ini);
    else if ( stored >= 0 || storedIni >= 0 )
        ok = StoreSync(-1, -1);
    sSyncLogged = v;                 // logged here; the next resolve stays quiet unless something changes
    sSyncLoggedIni = IniConf::GfxVsync.Get<int>();
    sSyncLoggedSrc = ScreenSync::NeedsStore(ini, v) ? 1 : 0;
    printf("display: screen sync %s (gfx.vsync %d; NUCLEUS.INI says %d) (%s)%s\n", ScreenSync::Key(v), v,
           ini, who, ok ? "" : ": could not be saved, applies until the game closes");
#else
    (void)value; (void)who;
#endif
}

#ifdef UA_TEST_HOOKS
static int sTestRound = 0;                 // test builds: event rounds so far (one per frame)
#endif

// In background (src/background_mode.h): the window's state, the game's hook, the setting (used from the window's
// creation on; see BackgroundSetting below)
static BackgroundMode::Window sBgWindow;
static void (*sBgHook)(bool background) = NULL;
static int sBgSetting = -1;

// Frame rate limit (src/frame_limit.h): display.txt "maxfps" = the FRAME RATE LIMIT row's choice, "maxfps_ini" =
// the gfx.maxfps value it was made against (both absent = nothing stored); resolved again on every call, so a
// gfx.maxfps edited by hand since the choice wins and drops it (as screen sync does).
#if UA_FPSLIMIT_ROW
static bool sFpsUnsaved = false;             // the last choice could not be written: kept here instead
static int sFpsMem = FrameLimit::NONE, sFpsMemIni = FrameLimit::NONE;
static int sFpsLogged = -100, sFpsLoggedIni = -100, sFpsLoggedSrc = -1;

static void StoredFps(int *stored, int *storedIni)
{
    if ( sFpsUnsaved )
    {
        *stored = sFpsMem;
        *storedIni = sFpsMemIni;
        return;
    }
    *stored = *storedIni = FrameLimit::NONE;
    for (const auto &p : ReadDisplayFile())
    {
        if ( p.first == "maxfps" )
            *stored = FrameLimit::ParseStored(p.second);
        else if ( p.first == "maxfps_ini" )
            *storedIni = FrameLimit::ParseStored(p.second);
    }
}

// write the pair (or clear it: NONE); kept in memory when the file cannot be written
static bool StoreFps(int value, int ini)
{
    const bool clear = value == FrameLimit::NONE;
    const bool ok = clear ? UpdateDisplayValues({{"maxfps", ""}, {"maxfps_ini", ""}})
                          : UpdateDisplayValues({{"maxfps", std::to_string(value)}, {"maxfps_ini", std::to_string(ini)}});
    sFpsUnsaved = !ok;
    sFpsMem = value;
    sFpsMemIni = clear ? FrameLimit::NONE : ini;
    return ok;
}
#endif

int FrameLimitSetting()
{
    const int ini = IniConf::GfxMaxFps.Get<int>();
#if UA_FPSLIMIT_ROW
    int stored, storedIni;
    StoredFps(&stored, &storedIni);
    const bool applies = FrameLimit::StoredApplies(ini, stored, storedIni);
    const int v = FrameLimit::Effective(ini, stored, storedIni);
    if ( !applies && (stored != FrameLimit::NONE || storedIni != FrameLimit::NONE) )
    {
        // gfx.maxfps changed after the choice was made: the INI wins, the old choice goes
        if ( StoreFps(FrameLimit::NONE, 0) )
            printf("display: NUCLEUS.INI gfx.maxfps (%d) changed since the Options choice: the choice is dropped\n", ini);
        else
            printf("display: NUCLEUS.INI gfx.maxfps (%d) changed since the Options choice: the choice is dropped for this run "
                   "(display.txt could not be written)\n", ini);
    }
    if ( v != sFpsLogged || ini != sFpsLoggedIni || (applies ? 1 : 0) != sFpsLoggedSrc )
    {
        sFpsLogged = v;
        sFpsLoggedIni = ini;
        sFpsLoggedSrc = applies ? 1 : 0;
        printf("display: frame rate limit %s (%sNUCLEUS.INI gfx.maxfps = %d)\n", FrameLimit::Key(v).c_str(),
               applies ? "Options choice; " : "", ini);
    }
    return v;
#else
    return FrameLimit::FromIni(ini);
#endif
}

void SetFrameLimitSetting(int value, const char *who)
{
#if UA_FPSLIMIT_ROW
    const int ini = IniConf::GfxMaxFps.Get<int>();
    const int v = FrameLimit::Normalize(value);
    int stored, storedIni;
    StoredFps(&stored, &storedIni);
    bool ok = true;
    if ( FrameLimit::NeedsStore(ini, v) )
        ok = StoreFps(v, ini);
    else if ( stored != FrameLimit::NONE || storedIni != FrameLimit::NONE )
        ok = StoreFps(FrameLimit::NONE, 0);
    sFpsLogged = v;                  // logged here; the next resolve stays quiet unless something changes
    sFpsLoggedIni = ini;
    sFpsLoggedSrc = FrameLimit::NeedsStore(ini, v) ? 1 : 0;
    printf("display: frame rate limit %s (NUCLEUS.INI gfx.maxfps = %d%s) (%s)%s\n", FrameLimit::Key(v).c_str(), ini,
           FrameLimit::NeedsStore(ini, v) ? "; stored in display.txt" : "; nothing stored", who,
           ok ? "" : ": could not be saved, applies until the game closes");
#else
    (void)value; (void)who;
#endif
}

// The native choice (display.txt "nativepixels = WxH@D": the native entry of display D, WxH,
// was chosen; "0" or absent = not chosen). See display_modes.h for the rules.
static int sNativeLoaded = 0;
static bool sNativeStored = false;
static DisplayModes::Size sNativeSize;
static int sNativeDisplay = -1;
static bool sNativeApplied = false;       // it gave this start its pixels
static bool sNativeSetThisSession = false;
static std::string sNativeName;            // "nativepixels_name": the display's name (absent in older records)
static bool sNativeDormant = false;        // not applied only because MONITOR opened the game on another display
static int sStartMonitor = -1;             // the MONITOR choice this start resolved to (-1 = none in effect)

static void LoadNativeChoice()
{
    if ( sNativeLoaded )
        return;
    sNativeLoaded = 1;
    const std::string v = DisplayValue("nativepixels");
    sNativeStored = DisplayModes::ParseNativeChoice(v.c_str(), &sNativeSize, &sNativeDisplay);
    sNativeName = sNativeStored ? DisplayValue("nativepixels_name") : std::string();
}

// The display the native record means now, by the MONITOR row's rule (monitor_choice.h Resolve): its number while
// that display still has its name, else the display of that name. namesKnown false (Windows, before SDL starts):
// the number only, as for MONITOR there.
static int NativeDisplayNow(const std::vector<std::string> &names, bool namesKnown)
{
    LoadNativeChoice();
    if ( !sNativeStored )
        return -1;
    return MonitorChoice::Resolve(sNativeDisplay, namesKnown ? sNativeName : std::string(), names);
}

// The MONITOR choice for this start (-1 = none in effect), logged. names: the connected displays (namesKnown false:
// their count only, Windows before SDL starts); realCount: the displays SDL (or Windows) has.
static int ResolveStartMonitor(const std::vector<std::string> &names, bool namesKnown, int realCount)
{
#if UA_MONITOR_ROW
    const int stored = MonitorChoice::ParseStored(DisplayValue("monitor"));
    if ( stored == MonitorChoice::NONE )
        return -1;
    const std::string storedName = DisplayValue("monitor_name");
    int m = MonitorChoice::Resolve(stored, namesKnown ? storedName : std::string(), names);
    const std::string cap = m >= 0 ? MonitorChoice::Caption(m, namesKnown ? names[m] : storedName) : std::string();
    if ( m >= realCount )
    {
        // the list says more displays than there are (test builds' stand-in list)
        printf("display: monitor %s listed, but there are %d display(s): opening as without a choice; the choice is kept\n",
               cap.c_str(), realCount);
        m = -1;
    }
    else if ( m >= 0 )
        printf("display: monitor %s (Options choice%s)\n", cap.c_str(), namesKnown ? "" : "; by number, before the display names are known");
    else
        printf("display: the monitor chosen (%d, %s) is not connected: opening as without a choice (the first display, or the "
               "native resolution's display); the choice is kept\n", stored + 1, storedName.c_str());
    return m;
#else
    (void)names; (void)namesKnown; (void)realCount;
    return -1;
#endif
}

bool NativeDormant()
{
    return sNativeDormant;
}

bool NativeChoice(Common::Point *size, int *display)
{
    LoadNativeChoice();
    if ( sNativeStored )
    {
        if ( size )
            *size = Common::Point(sNativeSize.w, sNativeSize.h);
        if ( display )
            *display = sNativeDisplay;
    }
    return sNativeStored;
}

void SetNativeChoice(const Common::Point &size, int display)
{
    LoadNativeChoice();
    const bool on = size.x > 0 && size.y > 0 && display >= 0;
    if ( on == sNativeStored && (!on || (sNativeSize == DisplayModes::Size(size.x, size.y) && sNativeDisplay == display)) )
        return;
    const std::string v = on ? fmt::sprintf("%dx%d@%d", size.x, size.y, display) : std::string("0");
    // the display's name too, so the record follows its display as MONITOR does (monitor_choice.h)
    std::string name;
    if ( on )
    {
        const std::vector<std::string> names = DisplayNames();
        if ( display < (int)names.size() )
            name = names[display];
    }
    if ( UpdateDisplayValues({{"nativepixels", v}, {"nativepixels_name", name}}) )
    {
        sNativeStored = on;
        sNativeSize = DisplayModes::Size(size.x, size.y);
        sNativeDisplay = display;
        sNativeName = name;
        sNativeDormant = false;
        sNativeSetThisSession = on;
        if ( on )
            printf("display: native resolution %dx%d of display %d chosen, its pixels from the next start (%s)\n",
                   size.x, size.y, display, DisplayFile().c_str());
        else
            printf("display: native resolution no longer chosen (%s)\n", DisplayFile().c_str());
    }
    else
        printf("display: could not save the native resolution choice (%s)\n", DisplayFile().c_str());
}

bool NativeApplied()
{
    return sNativeApplied;
}

bool NativeSetThisSession()
{
    return sNativeSetThisSession;
}

void NativeProfileChanged()
{
    if ( sNativeSetThisSession )
        printf("display: another profile: the native choice made this session is no longer kept by its saves\n");
    sNativeSetThisSession = false;
}

bool DisplayScaled(int display)
{
#ifdef _WIN32
    return PlatformDisplayScaled(display);
#else
    (void)display;
    return false;
#endif
}

// what the next start's drawable will be asked for (a high-DPI drawable on macOS / Linux,
// DPI awareness on Windows), assuming the same display. A stored choice that did not apply at
// this start (another screen) does not count: it applies on this screen next time neither, and
// the next profile save clears it.
bool PixelsNextStart()
{
    const bool native = NativeChoice(NULL, NULL) && (sNativeApplied || sNativeSetThisSession);
#ifdef _WIN32
    return native;
#else
    return HighDpiSetting() || native;
#endif
}

// a change of the HIGH-DPI row or the native choice that only a new start shows
bool DisplayRestartDue()
{
    if ( getenv("UA_HIGHDPI") )
        return false;   // tests decide the drawable themselves
#ifdef _WIN32
    return PixelsNextStart() != sNativeApplied;
#else
    return PixelsNextStart() != sHighDpiActive;
#endif
}

static void RefreshWindowSizes();
void RefreshWindowSize()
{
    RefreshWindowSizes();
}

// Both sizes from SDL: window units and drawable pixels, never one assumed from the other.
static void RefreshWindowSizes()
{
#ifndef __ANDROID__
    if ( !window )
        return;
    int ww = 0, wh = 0, dw = 0, dh = 0;
    SDL_GetWindowSize(window, &ww, &wh);
    SDL_GL_GetDrawableSize(window, &dw, &dh);
    if ( ww > 0 && wh > 0 )
        winPts = Common::Point(ww, wh);
    if ( dw > 0 && dh > 0 )
        winRes = ResRatio(dw, dh);
#endif
}

void ScanFonts()
{
    FontsList.clear();

    FSMgr::DirIter dir = FSMgr::iDir::readDir("fonts/");
    if (dir)
    {
        FSMgr::iNode *nod = NULL;
        while(dir.getNext(&nod))
        {
            if (nod && nod->getType() == FSMgr::iNode::NTYPE_FILE)
            {
                std::string tmp = nod->getName();
                for (size_t i = 0; i < tmp.length(); i++)
                    tmp[i] = std::tolower(tmp[i]);

                if( tmp.find(".ttf") != std::string::npos || tmp.find(".otf") != std::string::npos || tmp.find(".fon") != std::string::npos )
                {
                    TTF_Font *fnt = TTF_OpenFont(nod->getPath().c_str(), 12);
                    if (fnt)
                    {
                        FontsList.push_back( FontNode(nod->getPath(), TTF_FontFaceFamilyName(fnt), TTF_FontFaceStyleName(fnt)) );

                        TTF_CloseFont(fnt);
                    }
                }
            }
        }
    }
}

void AddFontDir(const std::string &dir)
{
    static std::list<std::string> done;
    for (const std::string &d : done)
        if (d == dir)
            return;
    done.push_back(dir);
    DIR *dp = opendir(dir.c_str());
    if (!dp)
        return;
    std::string base = dir;
    if (!base.empty() && base.back() != '/')
        base += "/";
    while (struct dirent *e = readdir(dp))
    {
        std::string tmp = e->d_name;
        for (size_t i = 0; i < tmp.length(); i++)
            tmp[i] = std::tolower(tmp[i]);
        if (tmp.find(".ttf") == std::string::npos && tmp.find(".otf") == std::string::npos)
            continue;
        const std::string path = base + e->d_name;
        TTF_Font *fnt = TTF_OpenFont(path.c_str(), 12);
        if (fnt)
        {
            FontsList.push_back( FontNode(path, TTF_FontFaceFamilyName(fnt), TTF_FontFaceStyleName(fnt)) );
            TTF_CloseFont(fnt);
        }
    }
    closedir(dp);
}

std::string FindFont(const std::string &fontName)
{
    for(const FontNode &fnt : FontsList )
    {
        if (StriCmp(fontName, fnt.Name) == 0)
            return fnt.Path;
        else
        {
            std::string ttmp = fnt.Name;
            ttmp += " ";
            ttmp += fnt.Style;

            if (StriCmp(fontName, ttmp) == 0)
                return fnt.Path;
        }
    }

    return std::string();
}


TTF_Font *LoadFont(const std::string &fontname, int height)
{
    std::string tmp2 = fontname;
    for (size_t i = 0; i < tmp2.length(); i++)
        tmp2[i] = std::tolower(tmp2[i]);

    TTF_Font *fnt = NULL;

    std::string filename = FindFont(tmp2);

    if (filename.empty())
    {
        for( const TFontLookup &lookup : FontsLookup )
        {
            if ( !StriCmp(tmp2, lookup.Name) )
            {
                filename = FindFont(lookup.Alt1);

                if (!filename.empty())
                    break;

                filename = FindFont(lookup.Alt2);

                if (!filename.empty())
                    break;
            }
        }
    }

    if (filename.empty())
    {
        for( const TFontLookup &lookup : FontsLookup )
        {
            if ( tmp2.find(lookup.Name) != std::string::npos )
            {
                filename = FindFont(lookup.Alt1);

                if (!filename.empty())
                    break;

                filename = FindFont(lookup.Alt2);

                if (!filename.empty())
                    break;
            }
        }
    }

    if (!filename.empty())
        fnt = TTF_OpenFont(filename.c_str(), height);

    if (!fnt)
        fmt::printf("Can't load font %s %d\n", fontname, height);

    return fnt;
}


// Dev aid: UA_WINDOW_HIDDEN=1 creates the window with SDL_WINDOW_HIDDEN and
// pins it to windowed mode, so automated passes (texture dumps, screenshot
// verification) never steal the screen on a machine somebody is using. The GL
// context, rendering and the framebuffer read-back all keep working — only the
// on-screen presentation is gone.
bool WindowHidden()
{
    static int hidden = -1;

    if ( hidden < 0 )
    {
        const char *v = getenv("UA_WINDOW_HIDDEN");
        hidden = ( v && v[0] && strcmp(v, "0") != 0 ) ? 1 : 0;
    }

    return hidden != 0;
}

// Dev aid, hidden mode only: UA_WINDOW_SIZE=WxH pins the off-screen window to a
// chosen size.
//
// WHY: WindowHidden() forces windowed mode just above, so a fullscreen-desktop
// request collapses to SDL_SetWindowSize() with the *logical* mode size — 640x480
// out of ENV/vid.def. A real fullscreen run instead ends up with a desktop-sized
// drawable, because SDL_WINDOW_FULLSCREEN_DESKTOP resizes the window to the
// display. So an automated pass measures anything drawable-relative (movie
// geometry, 3D aspect correction) against a window no real run ever has. Pinning
// the size restores that fidelity without putting a window on somebody's screen.
//
// Opt-in only: unset, hidden runs behave exactly as before.
static bool HiddenWindowSize(Common::Point *out)
{
    static int parsed = -1;
    static Common::Point size;

    if ( parsed < 0 )
    {
        parsed = 0;

        const char *v = getenv("UA_WINDOW_SIZE");
        int w = 0, h = 0;

        if ( v && sscanf(v, "%dx%d", &w, &h) == 2 && w > 0 && h > 0 )
        {
            size = Common::Point(w, h);
            parsed = 1;
        }
    }

    if ( parsed > 0 && out )
        *out = size;

    return parsed > 0;
}

#ifdef __ANDROID__
// Quest (NativeActivity + OpenXR): the shell owns the activity, EGL and the
// frame loop (platform/quest). SDL is only used for its non-window services
// (surfaces, events queue, timers, threads, RWops, SDL_image/ttf/net); its
// video, joystick and haptic subsystems would need SDLActivity's JNI side and
// are never initialised. The shell's EGL context is already current here.
void Init(bool oldGL)
{
    (void)oldGL;
    EventHandlers.clear();

    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_EVENTS | SDL_INIT_TIMER) < 0)
    {
        printf("Couldn't initialize SDL: %s\n", SDL_GetError());
        return;
    }

    winRes = ResRatio(1280, 720); // replaced by the VR panel size (SetVirtualResolution)
    printf("GL context (shell EGL): version '%s', renderer '%s', GLSL '%s'\n",
           (const char *)glGetString(GL_VERSION), (const char *)glGetString(GL_RENDERER),
           (const char *)glGetString(GL_SHADING_LANGUAGE_VERSION));

    TTF_Init();
    ScanFonts();
    IMG_Init(IMG_INIT_JPG | IMG_INIT_PNG);
    SDLNet_Init();
}

void Deinit()
{
    IMG_Quit();
    FontsList.clear();
    SDL_Quit();
}
#else
void Init(bool oldGL)
{
    EventHandlers.clear();

#ifdef _WIN32
    // The native entry of the resolution list was chosen: the game is DPI aware from this
    // start, so a scaled desktop (a 4K screen at 150 %) gives the window its real pixels
    // instead of Windows stretching a 2560x1440 picture. Only when that display is still
    // there with that native size (checked before SDL starts: the awareness has to be set
    // first). Without it the game stays as it always was (not DPI aware, no manifest setting).
    // MONITOR and the native record are resolved here, by number (names come with SDL), and the window opens on
    // that same display later (sStartMonitor), so the DPI setting and the window never disagree
    {
        int w0 = 0, h0 = 0, count = 0;
        PlatformNativeSizeEarly(0, &w0, &h0, &count);
        sStartMonitor = ResolveStartMonitor(std::vector<std::string>(count > 0 ? count : 0), false, count);
        Common::Point want;
        int disp = -1;
        if ( NativeChoice(&want, &disp) )
            disp = NativeDisplayNow(std::vector<std::string>(count > 0 ? count : 0), false);
        if ( NativeChoice(&want, NULL) && MonitorChoice::NativeDormant(disp, sStartMonitor) )
        {
            sNativeDormant = true;
            printf("display: the native resolution was chosen on display %d; the game opens on display %d (MONITOR): no effect "
                   "now, kept for that display\n", disp + 1, sStartMonitor + 1);
        }
        else if ( NativeChoice(&want, NULL) )
        {
            int w = 0, h = 0, n = 0;
            const bool known = PlatformNativeSizeEarly(disp, &w, &h, &n);
            if ( DisplayModes::NativeStartApplies(DisplayModes::Size(want.x, want.y), disp, n, DisplayModes::Size(w, h)) )
            {
                SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
                sNativeApplied = true;
                printf("display: DPI awareness requested (the native resolution %dx%d of display %d was chosen)\n", want.x, want.y, disp);
            }
            else
                printf("display: the native resolution chosen (%dx%d, display %d) is not this screen's (%s%dx%d): no effect, "
                       "cleared at the next save\n", want.x, want.y, disp, known ? "" : "unknown, ", w, h);
        }
    }
#endif
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER | SDL_INIT_HAPTIC) < 0)
    {
        printf("Couldn't initialize SDL: %s", SDL_GetError());
        return;
    }
#ifdef _WIN32
    {
        // what Windows actually gave (a compatibility setting can hold the process at another awareness)
        const char *aw = PlatformDpiAwareness();
        printf("display: DPI awareness in effect: %s\n", aw);
        if ( sNativeApplied && strcmp(aw, "per-monitor") && strcmp(aw, "per-monitor v2") )
            printf("display: the native resolution needs DPI awareness, Windows keeps the game %s: the screen stays scaled\n", aw);
    }
#endif
    
#ifdef UA_GLES
    // Mac ANGLE test build of the Quest renderer path: an OpenGL ES 3.0 context
    // through EGL (SDL's Cocoa backend switches to EGL for the ES profile; the
    // libraries come from UA_ANGLE_DIR, see tools/vr/build_angle.sh).
    (void)oldGL;
    SDL_SetHint(SDL_HINT_OPENGL_ES_DRIVER, "1");
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
#else
    if (oldGL)
    {
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    }
    else
    {
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
#endif

    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);

    // MSAA on the default framebuffer (smooths 3D geometry edges).
    // Note: has no effect on the offscreen color-effects FBO path.
    int msaa = IniConf::GfxMSAA.Get<int32_t>();
    if (msaa > 1)
    {
        SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 1);
        SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, msaa);
    }

    // Window title carries the port identity so a screenshot always says
    // which build produced it (same string as the title-screen label).
    const std::string winTitle = "Urban Assault - " + Common::PortIdentity();

    uint32_t winFlags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_OPENGL;

    // the MONITOR row's display (src/monitor_choice.h), when one was chosen and is connected; Windows resolved it
    // before SDL started (with the DPI setting), the others resolve it here with the displays' names
    const std::vector<std::string> startNames = DisplayNames();
#ifndef _WIN32
    sStartMonitor = ResolveStartMonitor(startNames, true, SDL_GetNumVideoDisplays());
#endif
    const int monitor = sStartMonitor;
    int nativeDisp = -1;   // the native record's display now (same rule as MONITOR)

    {
        const char *hd = getenv("UA_HIGHDPI");
        // the HIGH-DPI row, or the native entry of the resolution list (macOS, Linux: the
        // screen's real pixels need a high-DPI drawable; Windows uses DPI awareness above).
        // The native choice counts only on the display it was made for, with that native size.
        bool forNative = false;
#ifndef _WIN32
        {
            Common::Point want;
            int disp = NativeDisplayNow(startNames, true);
            nativeDisp = disp;
            if ( NativeChoice(&want, NULL) && MonitorChoice::NativeDormant(disp, monitor) )
            {
                sNativeDormant = true;
                printf("display: the native resolution was chosen on display %d; the game opens on display %d (MONITOR): no effect "
                       "now, kept for that display\n", disp + 1, monitor + 1);
            }
            else if ( NativeChoice(&want, NULL) )
            {
                Common::Point n;
                const int count = SDL_GetNumVideoDisplays();
                const bool known = disp >= 0 && disp < count && NativeSize(disp, &n);
                if ( DisplayModes::NativeStartApplies(DisplayModes::Size(want.x, want.y), disp, count,
                                                      known ? DisplayModes::Size(n.x, n.y) : DisplayModes::Size()) )
                {
                    forNative = true;
                    sNativeApplied = true;
                }
                else if ( disp < 0 )
                    printf("display: the native resolution chosen (%dx%d, display %d %s) is not connected: no effect, cleared at "
                           "the next save\n", want.x, want.y, sNativeDisplay + 1, sNativeName.c_str());
                else
                    printf("display: the native resolution chosen (%dx%d, display %d) is not this screen's (%dx%d): no effect, "
                           "cleared at the next save\n", want.x, want.y, disp + 1, known ? n.x : 0, known ? n.y : 0);
            }
        }
#endif
        sHighDpiActive = hd ? (hd[0] && hd[0] != '0') : (HighDpiSetting() || forNative);
        if ( sHighDpiActive )
        {
            winFlags |= SDL_WINDOW_ALLOW_HIGHDPI;
            printf("display: high-DPI drawable requested%s\n", (forNative && !HighDpiSetting()) ? " (the native resolution was chosen)" : "");
        }
    }

    if (WindowHidden())
    {
        winFlags |= SDL_WINDOW_HIDDEN;
        printf("UA_WINDOW_HIDDEN: window created hidden, fullscreen disabled\n");

        Common::Point forced;

        if (HiddenWindowSize(&forced))
        {
            winRes = ResRatio(forced.x, forced.y);
            printf("UA_WINDOW_SIZE: off-screen window pinned to %dx%d\n", forced.x, forced.y);
        }
    }

    // the MONITOR row's display, else the display the native choice was made on (a second 4K monitor), else the
    // first one
    int winPos = SDL_WINDOWPOS_CENTERED;
#ifdef _WIN32
    nativeDisp = NativeDisplayNow(std::vector<std::string>(SDL_GetNumVideoDisplays()), false);
#endif
    if ( monitor > 0 )
        winPos = SDL_WINDOWPOS_CENTERED_DISPLAY(monitor);
    else if ( monitor < 0 && sNativeApplied && nativeDisp > 0 )
    {
        winPos = SDL_WINDOWPOS_CENTERED_DISPLAY(nativeDisp);
        printf("display: the window opens on display %d (the native resolution's)\n", nativeDisp + 1);
    }
    window = SDL_CreateWindow(winTitle.c_str(), winPos, winPos, winRes.W, winRes.H, winFlags);

    if (!window && msaa > 1)
    {
        printf("Window creation with %dx MSAA failed (%s), retrying without\n", msaa, SDL_GetError());
        SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 0);
        SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 0);
        window = SDL_CreateWindow(winTitle.c_str(), winPos, winPos, winRes.W, winRes.H, winFlags);
    }

    if (!window)
    {
        printf("Couldn't create window and renderer: %s", SDL_GetError());
        return;
    }

    RefreshWindowSizes();
    printf("display: window %dx%d units, drawable %dx%d pixels\n", winPts.x, winPts.y, winRes.W, winRes.H);
#if UA_BACKGROUND_ROW
    if ( !WindowHidden() )
    {
        // a window can open without the focus (started behind another one): no FOCUS_LOST event comes then
        const uint32_t fl = SDL_GetWindowFlags(window);
        sBgWindow.focus = (fl & SDL_WINDOW_INPUT_FOCUS) != 0;
        sBgWindow.minimized = (fl & SDL_WINDOW_MINIMIZED) != 0;
        if ( sBgWindow.Background() )
            printf("display: the window opened in the background (focus %s, %s)\n", sBgWindow.focus ? "yes" : "no",
                   sBgWindow.minimized ? "minimised" : "not minimised");
    }
#endif
#ifndef __ANDROID__
    {
        // what the display says about itself (a log for TV mode reports: SDL's DPI comes from the
        // monitor's EDID size on some systems and from the desktop scaling on others, so it is not
        // used to guess a TV)
        const int d = SDL_GetWindowDisplayIndex(window);
        float ddpi = 0, hdpi = 0, vdpi = 0;
        const char *nm = d >= 0 ? SDL_GetDisplayName(d) : NULL;
        if ( d >= 0 && SDL_GetDisplayDPI(d, &ddpi, &hdpi, &vdpi) == 0 )
            printf("display: %d \"%s\", reported %.0f x %.0f dpi\n", d, nm ? nm : "?", hdpi, vdpi);
        else
            printf("display: %d \"%s\", no dpi reported\n", d, nm ? nm : "?");
    }
#endif

    cont = SDL_GL_CreateContext(window);

    if (!cont)
    {
        printf("SDL_GL_CreateContext failed: %s\n", SDL_GetError());
    }
    else
    {
        int maj = 0, min = 0, prof = 0;
        SDL_GL_GetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, &maj);
        SDL_GL_GetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, &min);
        SDL_GL_GetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, &prof);
        printf("GL context obtained: %d.%d (profile mask %d), version '%s', renderer '%s'\n",
               maj, min, prof,
               (const char *)glGetString(GL_VERSION),
               (const char *)glGetString(GL_RENDERER));
    }

    TTF_Init();

    ScanFonts();

    IMG_Init(IMG_INIT_JPG | IMG_INIT_PNG | IMG_INIT_TIF | IMG_INIT_WEBP);

    SDLNet_Init();
}

void Deinit()
{
    IMG_Quit();

    FontsList.clear();

    if (!cont)
        SDL_GL_DeleteContext(cont);

    if (!window)
        SDL_DestroyWindow(window);

    SDL_Quit();
}
#endif // __ANDROID__


// The MONITOR row (src/monitor_choice.h): the connected displays' names, and the choice in display.txt ("monitor" =
// the display's number, "monitor_name" = its name), applied when the window is created.
std::vector<std::string> DisplayNames()
{
    std::vector<std::string> names;
#if UA_MONITOR_ROW
#ifdef UA_TEST_HOOKS
    // test builds: UA_TEST_DISPLAYS=<name>|<name>|... stands in for the connected displays (a hidden run has one);
    // UA_TEST_DISPLAYS_SWAP=<round>:<name>|... replaces that list from that event round on (a display unplugged)
    const char *e = getenv("UA_TEST_DISPLAYS");
    if ( const char *sw = getenv("UA_TEST_DISPLAYS_SWAP") )
    {
        const char *colon = strchr(sw, ':');
        if ( colon && sTestRound >= atoi(sw) )
            e = colon + 1;
    }
    if ( e )
    {
        std::string s = e;
        size_t a = 0;
        while ( a <= s.size() )
        {
            const size_t b = s.find('|', a);
            names.push_back(s.substr(a, b == std::string::npos ? std::string::npos : b - a));
            if ( b == std::string::npos )
                break;
            a = b + 1;
        }
        return names;
    }
#endif
    // the name the system shows (macOS: NSScreen; SDL 2 has only the display's number there on Apple silicon), else
    // SDL's; the same source for the row's caption, the stored choice and the native record
    const int n = SDL_GetNumVideoDisplays();
    std::string log;
    for (int i = 0; i < n; i++)
    {
        std::string nm;
        const bool sys = PlatformDisplayName(i, &nm);
        const char *sn = SDL_GetDisplayName(i);
        const std::string sdlName = sn ? sn : "";
        if ( !sys )
            nm = sdlName;
        names.push_back(nm);
        log += fmt::sprintf("%s%d \"%s\" (%s)", i ? ", " : "", i + 1, nm.c_str(),
                            sys ? fmt::sprintf("system name; SDL's: \"%s\"", sdlName.c_str()).c_str() : "SDL's name");
    }
    static std::string logged;
    if ( log != logged )
    {
        logged = log;
        printf("display: displays: %s\n", log.c_str());
    }
#endif
    return names;
}

int MonitorSetting()
{
#if UA_MONITOR_ROW
    return MonitorChoice::Resolve(MonitorChoice::ParseStored(DisplayValue("monitor")), DisplayValue("monitor_name"), DisplayNames());
#else
    return MonitorChoice::NONE;
#endif
}

void SetMonitorSetting(int index, const std::string &name)
{
#if UA_MONITOR_ROW
    const bool ok = index < 0 ? UpdateDisplayValues({{"monitor", ""}, {"monitor_name", ""}})
                              : UpdateDisplayValues({{"monitor", std::to_string(index)}, {"monitor_name", name}});
    printf("display: monitor %s from the next start (Options)%s\n", index < 0 ? "not chosen" : MonitorChoice::Caption(index, name).c_str(),
           ok ? "" : ": could not be saved");
#else
    (void)index; (void)name;
#endif
}

bool MonitorRestartDue()
{
#if UA_MONITOR_ROW
    return MonitorChoice::RestartDue(MonitorSetting(), WindowDisplay());
#else
    return false;
#endif
}

// In background (src/background_mode.h): the window's focus and minimised state from SDL's window events,
// the IN BACKGROUND row's setting (display.txt "background", read once, set by Options OK) and the hook the
// game sets to mute / pause (yw_game.cpp). Desktop flat builds only.

void SetBackgroundHook(void (*hook)(bool background))
{
    sBgHook = hook;
    if ( sBgHook )
        sBgHook(sBgWindow.Background());   // a window that opened in the background is muted from the start
}

bool InBackground()
{
    return sBgWindow.Background();
}

int BackgroundSetting()
{
#if UA_BACKGROUND_ROW
    if ( sBgSetting < 0 )
    {
        sBgSetting = BackgroundMode::ParseStored(DisplayValue("background"));
        printf("display: in background: %s%s\n", BackgroundMode::Key(sBgSetting), sBgSetting ? " (display.txt)" : "");
    }
    return sBgSetting;
#else
    return BackgroundMode::KEEP;
#endif
}

void SetBackgroundSetting(int mode, const char *who)
{
#if UA_BACKGROUND_ROW
    sBgSetting = BackgroundMode::Normalize(mode);
    // KEEP RUNNING is the default: no key then
    const bool ok = UpdateDisplayValues({{"background", sBgSetting ? std::to_string(sBgSetting) : std::string()}});
    printf("display: in background: %s (%s)%s\n", BackgroundMode::Key(sBgSetting), who,
           ok ? "" : ": could not be saved, applies until the game closes");
    if ( sBgHook )
        sBgHook(sBgWindow.Background());   // the sound follows the new setting now, wherever the window is
#else
    (void)mode; (void)who;
#endif
}

#if UA_BACKGROUND_ROW && defined(UA_TEST_HOOKS)
// test builds: UA_FOCUS_AT=<n>:lost|gained|min|restore,... sends that window event before the n-th event
// round (one per frame), as the system would (a hidden window never has the focus to lose)
static void TestFocusEvents()
{
    static std::vector<std::pair<int, int>> plan;
    static int round = 0, init = 0;
    if ( !init )
    {
        init = 1;
        if ( const char *e = getenv("UA_FOCUS_AT") )
            for (const char *c = e; c && *c; )
            {
                int n = 0;
                char what[16] = {0};
                if ( sscanf(c, "%d:%15[a-z]", &n, what) == 2 )
                {
                    const std::string w = what;
                    const int ev = w == "lost" ? SDL_WINDOWEVENT_FOCUS_LOST : w == "gained" ? SDL_WINDOWEVENT_FOCUS_GAINED
                                 : w == "min" ? SDL_WINDOWEVENT_MINIMIZED : w == "restore" ? SDL_WINDOWEVENT_RESTORED : -1;
                    if ( ev >= 0 )
                        plan.push_back({n, ev});
                }
                c = strchr(c, ',');
                if ( c ) c++;
            }
    }
    if ( plan.empty() )
        return;
    round++;
    for (const auto &p : plan)
        if ( p.first == round && window )
        {
            SDL_Event e;
            memset(&e, 0, sizeof(e));
            e.type = SDL_WINDOWEVENT;
            e.window.windowID = SDL_GetWindowID(window);
            e.window.event = (Uint8)p.second;
            SDL_PushEvent(&e);
            printf("[FOCUS] round %d: window event %d sent\n", round, p.second);
        }
}
#endif

bool ProcessEvents()
{
#ifdef UA_TEST_HOOKS
    sTestRound++;
#endif
#if UA_BACKGROUND_ROW && defined(UA_TEST_HOOKS)
    TestFocusEvents();
#endif
    SDL_Event event;
    while (SDL_PollEvent(&event))
    {
        switch(event.type)
        {
        case SDL_WINDOWEVENT:
        {
#if UA_BACKGROUND_ROW
            {
                const bool wasBg = sBgWindow.Background();
                switch ( event.window.event )
                {
                case SDL_WINDOWEVENT_FOCUS_LOST:   sBgWindow.focus = false; break;
                case SDL_WINDOWEVENT_FOCUS_GAINED: sBgWindow.focus = true; break;
                case SDL_WINDOWEVENT_MINIMIZED:    sBgWindow.minimized = true; break;
                case SDL_WINDOWEVENT_RESTORED:
                case SDL_WINDOWEVENT_MAXIMIZED:    sBgWindow.minimized = false; break;
                default: break;
                }
                if ( sBgWindow.Background() != wasBg )
                {
                    printf("display: window %s (focus %s, %s)\n", wasBg ? "back in front" : "in the background",
                           sBgWindow.focus ? "yes" : "no", sBgWindow.minimized ? "minimised" : "not minimised");
                    if ( sBgHook )
                        sBgHook(!wasBg);
                }
            }
#endif
            switch(event.window.event)
            {
            case SDL_WINDOWEVENT_RESIZED:
            case SDL_WINDOWEVENT_SIZE_CHANGED:

                RefreshWindowSizes();
                break;

            case SDL_WINDOWEVENT_CLOSE:
                return true;

#if SDL_VERSION_ATLEAST(2, 0, 18) && !defined(__ANDROID__)
            case SDL_WINDOWEVENT_DISPLAY_CHANGED:
                GFX::Engine.DisplayChanged();
                break;
#endif

            default:
                break;
            }

        }
        break;
        
        case SDL_QUIT:
            return true;

#ifndef __ANDROID__
        case SDL_DROPFILE:
            // a folder dropped on the window: "Import saves" takes it when its page is open
            if ( event.drop.file )
            {
                FolderPick::NoteDropped(event.drop.file);
                SDL_free(event.drop.file);
                event.drop.file = NULL;
            }
            break;
#endif

        default:
            break;
        }
        
        for(SDL_EventFilter &e : EventHandlers)
        {
            if ( (e)(NULL, &event) == 0 )
                break;
        }
    }

    return false;
}

// VR (src/vr): while a VR backend is active the engine's "screen" is an
// offscreen 2D panel of a fixed size, and presentation is the backend's job.
// Both stay unset (and these functions unchanged) when VR is off.
static Common::Point virtualRes(0, 0);
static bool (*presentHook)() = NULL;
// Desktop: the frame drawn at another size than the drawable (an offscreen target shown
// scaled before the swap; see GFXEngine::UpdateRenderTarget). 0 x 0 = the drawable.
static Common::Point renderRes(0, 0);
static void (*framePresenter)(bool afterSwap) = NULL;

void SetRenderSize(const Common::Point &res, void (*presenter)(bool afterSwap))
{
    renderRes = res;
    framePresenter = (res.x > 0 && res.y > 0) ? presenter : NULL;
}

Common::Point DrawableSize()
{
    return Common::Point(winRes.W, winRes.H);
}

void KeepWindowInUsableArea()
{
#ifndef __ANDROID__
    if ( !window || (SDL_GetWindowFlags(window) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP)) )
        return;
    SDL_Rect a;
    if ( SDL_GetDisplayUsableBounds(WindowDisplay(), &a) != 0 || a.w <= 0 || a.h <= 0 )
        return;
    int x = 0, y = 0, w = 0, h = 0, top = 0, left = 0, bottom = 0, right = 0;
    SDL_GetWindowPosition(window, &x, &y);
    SDL_GetWindowSize(window, &w, &h);
    if ( SDL_GetWindowBordersSize(window, &top, &left, &bottom, &right) != 0 )
        top = left = bottom = right = 0;
    int nx = 0, ny = 0;
    if ( DisplayModes::PlaceInArea(x - left, y - top, w + left + right, h + top + bottom, a.x, a.y, a.w, a.h, &nx, &ny) )
    {
        SDL_SetWindowPosition(window, nx + left, ny + top);
        printf("display: window moved inside the usable area (%d,%d %dx%d): %d,%d -> %d,%d\n", a.x, a.y, a.w, a.h, x, y,
               nx + left, ny + top);
    }
#endif
}

void SetVirtualResolution(const Common::Point &res)
{
    virtualRes = res;
}

void SetPresentHook(bool (*hook)())
{
    presentHook = hook;
}

ResRatio GetRResolution()
{
    if (virtualRes.x > 0 && virtualRes.y > 0)
        return ResRatio(virtualRes.x, virtualRes.y);
    if (renderRes.x > 0 && renderRes.y > 0)
        return ResRatio(renderRes.x, renderRes.y);
    return winRes;
}

Common::Point GetResolution()
{
    if (virtualRes.x > 0 && virtualRes.y > 0)
        return virtualRes;
    if (renderRes.x > 0 && renderRes.y > 0)
        return renderRes;
    return Common::Point(winRes.W, winRes.H);
}

// Drawable pixels per window unit (2 on a Retina display with high-DPI on, 1 elsewhere).
float PixelRatio()
{
#ifdef __ANDROID__
    return 1.0f;
#else
    if ( !window || winPts.x <= 0 )
        return 1.0f;
    return (float)winRes.W / (float)winPts.x;
#endif
}

Common::Point GetWindowSize()
{
    if (virtualRes.x > 0 && virtualRes.y > 0)
        return virtualRes;
    return winPts;
}

// An SDL pointer position (window units) as a drawable pixel. VR / virtual panels already
// report panel pixels and pass through unchanged.
Common::Point WindowToDrawable(const Common::Point &p)
{
    if (virtualRes.x > 0 && virtualRes.y > 0)
        return p;
    int x, y;
    // the frame's own size (an offscreen target is shown over the whole drawable)
    const Common::Point d = GetResolution();
    DisplayLayout::WindowToDrawable(p.x, p.y, DisplayLayout::Size(winPts.x, winPts.y),
                                    DisplayLayout::Size(d.x, d.y), &x, &y);
    return Common::Point(x, y);
}

// The display the window is on (0 before it exists).
int WindowDisplay()
{
#ifdef __ANDROID__
    return 0;
#else
    int i = window ? SDL_GetWindowDisplayIndex(window) : 0;
    return i < 0 ? 0 : i;
#endif
}

bool DesktopSize(Common::Point *out)
{
#ifdef __ANDROID__
    (void)out;
    return false;
#else
    if ( const char *e = getenv("UA_DESKTOP_SIZE") )
    {
        int w = 0, h = 0;
        if ( sscanf(e, "%dx%d", &w, &h) == 2 && w > 0 && h > 0 )
        {
            *out = Common::Point(w, h);
            return true;
        }
    }
    // the window's own display; a failed lookup is "unknown", never silently display 0
    const int disp = window ? SDL_GetWindowDisplayIndex(window) : 0;
    if ( disp < 0 )
    {
        printf("display: the window's display is unknown (%s)\n", SDL_GetError());
        return false;
    }
    SDL_DisplayMode d;
    if ( SDL_GetDesktopDisplayMode(disp, &d) != 0 || d.w <= 0 || d.h <= 0 )
        return false;
    *out = Common::Point(d.w, d.h);
    return true;
#endif
}

static bool ParseSizeEnv(const char *name, Common::Point *out)
{
    const char *e = getenv(name);
    int w = 0, h = 0;
    if ( e && sscanf(e, "%dx%d", &w, &h) == 2 && w > 0 && h > 0 )
    {
        *out = Common::Point(w, h);
        return true;
    }
    return false;
}

bool NativeSize(int display, Common::Point *out)
{
#ifdef __ANDROID__
    (void)display; (void)out;
    return false;
#else
    if ( ParseSizeEnv("UA_NATIVE_SIZE", out) )
        return true;
    Common::Point d;
    if ( ParseSizeEnv("UA_DESKTOP_SIZE", &d) )
        return false;   // a stand-in desktop: the real screen's size would not match it
    int w = 0, h = 0;
    if ( !PlatformNativeSize(display, &w, &h) || w <= 0 || h <= 0 )
        return false;
    *out = Common::Point(w, h);
    return true;
#endif
}

#ifdef UA_TEST_HOOKS
static uint64_t sTestSwapTicks = 0;   // test builds: time spent in the buffer swap (UA_TEST_FPS_LOG)
uint64_t TestTakeSwapTicks()
{
    const uint64_t t = sTestSwapTicks;
    sTestSwapTicks = 0;
    return t;
}
static void (*sTestPresentProbe)(bool, bool) = NULL;
void SetTestPresentProbe(void (*probe)(bool presented, bool afterSwap))
{
    sTestPresentProbe = probe;
}
#endif

void Flip()
{
    if (presentHook && presentHook())
        return;
#ifndef __ANDROID__ // no window on Quest; the VR backend always presents
    // the offscreen frame onto the drawable. The window's own framebuffer stays bound through the swap: a
    // macOS swap with another framebuffer bound does not show the window's new picture (the screen kept the
    // last frame drawn without the target, e.g. the briefing). The target is bound again after the swap.
    void (*presenter)(bool) = framePresenter;
    if ( presenter )
        presenter(false);
#ifdef UA_TEST_HOOKS
    if ( sTestPresentProbe )
        sTestPresentProbe(presenter != NULL, false);
    const uint64_t swap0 = SDL_GetPerformanceCounter();
    SDL_GL_SwapWindow(window);
    sTestSwapTicks += SDL_GetPerformanceCounter() - swap0;
    if ( sTestPresentProbe )
        sTestPresentProbe(presenter != NULL, true);
#else
    SDL_GL_SwapWindow(window);
#endif
    if ( presenter )
        presenter(true);
#endif
}

bool SetVideoMode(const Common::Point &requested, uint32_t full, SDL_DisplayMode *mode)
{
    Common::Point sz = requested;
#ifdef __ANDROID__
    (void)full; (void)mode;
    return true; // no window: the 2D canvas is the VR panel
#endif

    bool ok = true;
    if (window)
    {
        if (WindowHidden())
        {
            // Going fullscreen would put the window back on screen.
            full = 0;
            mode = NULL;

            // ...which would otherwise shrink the drawable to the logical mode
            // size. Keep the pinned size if one was asked for.
            HiddenWindowSize(&sz);
        }

        if ( SDL_SetWindowFullscreen(window, full) != 0 )
        {
            printf("display: SDL_SetWindowFullscreen(%u) failed: %s\n", full, SDL_GetError());
            ok = false;
        }

        if (full != 0 && mode)
        {
            SDL_Delay(250);
            if ( SDL_SetWindowDisplayMode(window, mode) != 0 )
            {
                printf("display: SDL_SetWindowDisplayMode(%dx%d) failed: %s\n", mode->w, mode->h, SDL_GetError());
                ok = false;
            }
        }
        else
        {
            // compare in window units (SDL_SetWindowSize's), not drawable pixels
            if (winPts != sz)
            {
                if (SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED)
                {
                    SDL_RestoreWindow(window);
                    SDL_Delay(250);
                    
                    SDL_SetWindowSize(window, sz.x, sz.y);
                    
                    SDL_MaximizeWindow(window);
                    SDL_Delay(250);
                }
                else
                    SDL_SetWindowSize(window, sz.x, sz.y);
            }
        }
        
        RefreshWindowSizes();
    }
    return ok;
}

void RestoreWindow()
{
#ifdef __ANDROID__
    return;
#endif
    SDL_RestoreWindow(window);
    SDL_Delay(250);
}

void SetReleativeMouse(bool mode)
{
#ifdef __ANDROID__
    curRelMouse = mode;
    return;
#endif
    if (mode != curRelMouse)
    {
        if (mode)
            SDL_SetRelativeMouseMode(SDL_TRUE);
        else
        {
            SDL_SetRelativeMouseMode(SDL_FALSE);

            int WW = 0, WH = 0;
            SDL_GetWindowSize(window, &WW, &WH);
            SDL_WarpMouseInWindow(window, WW / 2, WH / 2);
        }

        curRelMouse = mode;
    }
}

void EventsAddHandler(SDL_EventFilter func, bool first)
{
    if (first)
        EventHandlers.push_front(func);
    else
        EventHandlers.push_back(func);
}

void EventsDeleteHandler(SDL_EventFilter func)
{
    EventHandlers.remove(func);
}

void PostQuitMessage()
{
    SDL_Event event;
    event.type = SDL_QUIT;
    SDL_PushEvent(&event);
}

std::vector<std::string>& GetCmdLineArray()
{
    return CommandLine;
}

void AddCmdLine(const std::string &arg)
{
    CommandLine.push_back(arg);
}

int32_t FindCmdLineArg(const std::string &arg)
{
    for (size_t i = 0; i < CommandLine.size(); i++)
    {
        if (StriCmp(CommandLine[i], arg) == 0)
            return i;
    }
    return -1;
}


}
