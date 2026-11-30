#ifndef UA_SYSTEM_H_INCLUDED
#define UA_SYSTEM_H_INCLUDED

#include <string>
#include <vector>

#include "glapi.h"
#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>

#include "common/common.h"

namespace System 
{
    struct ResRatio
    {
        int32_t W = 0;
        int32_t H = 0;
        float   R = 1.0;

        ResRatio();
        ResRatio(const Common::Point &p);
        ResRatio(int32_t w, int32_t h);
        bool operator==(const ResRatio &b) const;
        bool operator!=(const ResRatio &b) const;
        void Set(int32_t w, int32_t h);
        
        operator Common::Point() const;
    };
    
    void Init(bool oldGL = false);
    void Deinit();
    
    // Events update cycle
    bool ProcessEvents();
    
    // Draw content of backbuffer
    void Flip();
    
    bool SetVideoMode(const Common::Point &sz, uint32_t full, SDL_DisplayMode *mode); // false: SDL refused it
    void RestoreWindow();

    // UA_WINDOW_HIDDEN=1: window stays off screen, fullscreen is refused
    bool WindowHidden();
    
    
    void SetReleativeMouse(bool mode);
    
    TTF_Font *LoadFont(const std::string &fontname, int height);
    // Add the fonts of another directory (absolute or cwd-relative; the release's UI pack fonts/)
    // to the list LoadFont searches. Once per directory.
    void AddFontDir(const std::string &dir);
    
    void PostQuitMessage();
    
    void EventsAddHandler(SDL_EventFilter func, bool first = true);
    void EventsDeleteHandler(SDL_EventFilter func);
    
    // Return drawable area sizes
    ResRatio GetRResolution();
    // VR (src/vr) only: fixed 2D canvas size and a replacement for Flip().
    void SetVirtualResolution(const Common::Point &res);
    void SetPresentHook(bool (*hook)());
    Common::Point GetResolution();
    float PixelRatio();               // drawable pixels per window unit
    Common::Point GetWindowSize();    // window units (SDL sizes and pointer events)
    Common::Point WindowToDrawable(const Common::Point &p); // pointer position -> drawable pixel
    int WindowDisplay();              // the display the window is on
    // The desktop size (window units) of the window's display; UA_DESKTOP_SIZE=WxH stands in
    // for it (tests: a hidden window has no screen of its own size). False when unknown.
    bool DesktopSize(Common::Point *out);
    void RefreshWindowSize();         // re-read window units + drawable pixels from SDL
    std::string DisplayValue(const std::string &key);               // display.txt in the settings folder
    bool SetDisplayValue(const std::string &key, const std::string &value);
    bool HighDpiSetting();            // stored choice (applies at the next start)
    void SetHighDpiSetting(bool on);
    bool HighDpiActive();             // this window has a high-DPI drawable
    // Screen sync (src/screen_sync.h): the gfx.vsync value in force (0 off, 1 on, 2 adaptive):
    // NUCLEUS.INI's, or the Options SCREEN SYNC row's choice stored in display.txt while
    // NUCLEUS.INI still says what it said when the choice was made. Set: in force from now
    // (GFXEngine::ApplyFramePacing applies it) and stored, or the stored choice cleared when it
    // equals NUCLEUS.INI's value. VR builds: NUCLEUS.INI only, Set does nothing.
    int VsyncSetting();
    void SetVsyncSetting(int value, const char *who = "Options");   // who: for the log line
    // Frame rate limit (src/frame_limit.h): the FRAME RATE LIMIT row value in force (-1 the display's refresh
    // rate, 0 none, n frames a second): NUCLEUS.INI's gfx.maxfps, or the row's choice stored in display.txt
    // while NUCLEUS.INI still says what it said when the choice was made. Set: stored, or the stored choice
    // cleared when it equals what NUCLEUS.INI gives (GFXEngine::ApplyFrameCap applies it). VR builds:
    // NUCLEUS.INI only, Set does nothing.
    int FrameLimitSetting();
    void SetFrameLimitSetting(int value, const char *who = "Options");
    // In background (src/background_mode.h): the IN BACKGROUND row's setting (display.txt, KEEP RUNNING when
    // absent), whether the window is in the background now (no focus, or minimised), and the game's hook
    // called on every change between the two (mute / pause). Desktop flat builds only (KEEP RUNNING elsewhere).
    // The MONITOR row (src/monitor_choice.h): the connected displays' names (SDL's), the stored choice resolved
    // against them (-1 = none, or not connected: the window opens where it always did), set for the next start,
    // and whether the next start opens on another display than the window is on now.
    std::vector<std::string> DisplayNames();
    int MonitorSetting();
    void SetMonitorSetting(int index, const std::string &name);   // the display's number and name (-1: clear)
    bool MonitorRestartDue();
    bool NativeDormant();             // the native choice did not apply only because MONITOR chose another display
#ifdef UA_TEST_HOOKS
    uint64_t TestTakeSwapTicks();     // test builds: performance-counter ticks spent swapping since the last call
    // test builds: called in Flip after the present step and before the swap (the window's own back buffer
    // holds what the swap will show), and again right after the swap (its front buffer: what it showed);
    // presented = an offscreen frame was presented
    void SetTestPresentProbe(void (*probe)(bool presented, bool afterSwap));
#endif
    int BackgroundSetting();
    void SetBackgroundSetting(int mode, const char *who = "Options");
    bool InBackground();
    void SetBackgroundHook(void (*hook)(bool background));
    // The screen's real pixel size (the panel's own mode on macOS, the desktop in physical
    // pixels on Windows); UA_NATIVE_SIZE=WxH stands in for it, and with UA_DESKTOP_SIZE alone
    // it is unknown (tests). False when the platform cannot tell (the list then uses the
    // desktop's pixel size).
    bool NativeSize(int display, Common::Point *out);
    // The native entry of the resolution list was chosen (display.txt "nativepixels = WxH@D"):
    // from the next start the window gets that display's real pixels, a high-DPI drawable on
    // macOS and Linux, DPI awareness on Windows, while display D still has that native size.
    // Separate from the HIGH-DPI row's own choice. Rules: display_modes.h.
    bool NativeChoice(Common::Point *size, int *display);   // false = not chosen
    void SetNativeChoice(const Common::Point &size, int display);   // 0 x 0 = clear
    bool NativeApplied();             // it gave this start its pixels
    bool NativeSetThisSession();      // chosen in Options since this start
    bool PixelsNextStart();           // the next start asks for the pixels (same display)
    bool DisplayRestartDue();         // the HIGH-DPI row / native choice changed what the next start gets
    bool DisplayScaled(int display);  // Windows: that display is above 100 % (false elsewhere)
    // Desktop: draw the frame at res (an offscreen target) and show it with presenter: presenter(false)
    // before each swap draws the frame into the window's framebuffer and leaves that framebuffer bound
    // for the swap, presenter(true) after it binds the target again. 0 x 0 = draw into the drawable.
    // GetResolution() then reports res.
    void SetRenderSize(const Common::Point &res, void (*presenter)(bool afterSwap));
    Common::Point DrawableSize();     // the window's drawable in pixels, whatever the frame size
    void KeepWindowInUsableArea();    // a window moved (least) so its frame is inside its display's usable area
    void NativeProfileChanged();      // another profile loads: a native choice made for the last one is no longer "this session's"
    
    std::vector<std::string>& GetCmdLineArray();
    void AddCmdLine(const std::string &);
    int32_t FindCmdLineArg(const std::string &);

}
#endif
