#ifndef WINP_H_INCLUDED
#define WINP_H_INCLUDED

#include <map>
#include <queue>
#include <string>
#include "idev.h"
#include "utils.h"
#include "system/inpt.h"
#include "frame_rate.h"

// Joystick/pad diagnostic log: env/sdlInputLog.txt in the data dir, mirrored
// to stderr as "[UA_JOY] ..." when UA_JOY_DEBUG=1.
void sdlInputLog(const char *format, ...) __attribute__((format(printf, 1, 2)));

class NC_STACK_winp: public NC_STACK_idev
{
public:
    enum 
    {
        MAXCHARQUEUE = 64,   // (a slow frame can bring a whole typed or tool-typed code: kept, not dropped)
        MAXJOYMAP    = 32,
        MAXJOYHAT    = 4,
    };

public:
    static constexpr const char * __ClassName = "winp.class";

public:
    virtual size_t Init(IDVList &stak);
    virtual size_t Deinit();
    
    virtual bool GetState();
    virtual float GetSlider();
    
    virtual bool BindKey(const std::string &keyName);
    virtual void ResetSlider();

    NC_STACK_winp() {};
    virtual ~NC_STACK_winp() {};
    
    virtual const std::string ClassName() const {
        return __ClassName;
    };
  
public:
    static void InitFirst();
    
    static void OnMouseDown(Common::Point pos, int btn, int clkNum);
    static void OnMouseUp(Common::Point pos, int btn, int clkNum);
    static void OnMouseMove(Common::Point pos, Common::Point rel);
    
#ifdef __ANDROID__
    static SDL_Haptic * GetJoyHaptic() { return _joyHaptic; };
#else
    // the game controller's force feedback; with no game controller, the first stick's
    static SDL_Haptic * GetJoyHaptic();
#endif

    // Pad rumble (DualSense & friends). Magnitudes 0..65535, ms duration.
    // Returns false if no game controller is open or it cannot rumble, which
    // is what keeps the legacy SDL_Haptic path in charge for real FF sticks.
    static bool Rumble(uint16_t lowFreq, uint16_t highFreq, uint32_t ms);
    static bool HasRumble();
    static bool JoyDebug() { return _joyDebug; };
    // the last poll read a game controller (throttle = momentary R1/L1 buttons)
    static bool PadThrottleButtons() { return _padThrottle; };

    // Pad button remapping (src/pad_remap.h) and the CONTROLLER BUTTONS page.
    enum { PAD_STICK_UP = 23, PAD_STICK_DOWN = 24 }; // extra bits of TakePadPresses / PadHeld
    static uint32_t TakePadPresses();   // down edges since the last call (bit = PadRemap button)
    static uint32_t PadHeld();          // buttons held now
    static void SetPadPage(bool open);  // page open: no button does its action
    // A text field that takes the system's committed text whole (a co-op chat line, src/coop_chat.h): while set and it
    // answers true, a text input event (kind 1, its UTF-8 text) or an input method's composition update (kind 2, the
    // text being composed, empty when it ended) goes to it instead of the byte queue. Unset (the default) or answering
    // false, nothing changes for any other field.
    typedef bool (*TextSinkFn)(int kind, const char *text);
    static void SetTextSink(TextSinkFn fn);
    // ... and each key press as it comes, in the system's event order with the text (scancode, a held key's repeat);
    // only watched: the key reaches the game's key state as before
    typedef void (*KeySinkFn)(int scancode, bool repeat);
    static void SetKeySink(KeySinkFn fn);
    // the next typed character still queued after this frame's TInputState::chr (0: none); a text field takes them all
    // in one frame, so typing faster than the frame rate loses nothing
    static int TakeChar();
    // the system pointer is in the window and not in a bar beside a boxed menu (its last move said so)
    static bool PointerInside();
    static int WheelRows();   // vertical wheel motion this input frame, positive towards older lines
    // a menu reads these buttons itself (bit = PadRemap button): their bindings do not fire, the others' do; 0 = none.
    // Given back, a button still held waits for a release; taken, earlier presses of it are dropped
    static void SetPadOwned(uint32_t mask);
    static uint32_t PadOwned();
    static void SuppressHeldPad();      // buttons held now do nothing until released (bindings or a menu changed)
    // TV mode's pad pointer (menus without a mouse): the game says each frame whether a menu that
    // wants it is up (the shell, the in-mission menu); the stick / D-pad then moves the pointer,
    // A clicks, B is Esc. Only in TV mode.
    static void SetPadPointer(bool want);
    static bool PadPointerOn();         // TV mode's pad pointer drove the pointer at the last poll (A clicks at it)
    // the look switch key (src/look_switch.h): presses of F10 since the last call, first keydown
    // only (key repeat ignored); 0 none, 1 F10, 2 Shift+F10 (Shift as it was on that keydown)
    // stale (optional): set when the press came before the current mission was entered (then 0 is returned)
    static int TakeLookKeyPress(bool *stale = nullptr);
    // a mission was entered (LevelCommonLoader): presses from before it no longer count, unless it is a look
    // switch's own reload of the same mission
    static void NoteMissionEntered(bool lookReload);
    // the mission's start work has run (LookSwitch::MissionStarted): a press kept since the entry is handed out now
    static void NoteMissionStarted();
    // F1's first keydown (never its repeats) in the last 300 ms, taken once: Help on the title / Options screens
    static bool TakeHelpKeyPress();
    static bool TakeKeymapChanged(); // SDL said the keyboard layout changed (since the last call)
    static uint32_t FocusGains();    // how often the game's window got the focus back (the player switched back to it)
    static bool TakePasteChord();    // a paste chord (Ctrl+V; macOS also Cmd+V) was pressed since the last call, at most 1 s ago
    // this frame's KbdLastHit came from an auto-repeat keydown (a held key): the Help action ignores it
    static bool LastHitWasRepeat();
    // A text line over the game has the input (the co-op chat inside a mission, src/coop_chat.h). On: no pad button or
    // stick control (the throttle lever included) does its action and every slider's build-up is cleared. Off: the
    // sliders are cleared again, and each key, mouse button, pad button and stick control still held does nothing until
    // it is released (pressed again, it acts as usual); nothing else is held back.
    static void SetTextCapture(bool on);
    static bool TextCapture();
    static int HeldBackKeys();   // keys / mouse buttons held back now (log)
    static int TakePadHotkey();         // next hotkey id pressed on the pad, -1 = none
    static uint32_t PadInputButtons();  // input buttons held through the pad (bit = index)
    static int PadStyle();              // PadRemap::Style of the open controller
    static bool PadConnected();
    static std::string PadName();       // the open controller's name as the game font can draw it, "" = none
    static void SetPadVehicle(int vehicle); // PadRemap::Vehicle the player controls now (the sticks follow it)

#ifndef __ANDROID__
    // Joystick-class devices (src/joy_devices.h, the STICK AND THROTTLE page). Desktop outside a VR
    // session only; Android and an active VR session keep the 1998 single-device path unchanged.
    static bool SticksOn();                // the new path is in use (false on Android / in VR)
    // The throttle as an absolute lever, 0 (rest) .. 1 (full), or -1 when no lever is in charge this
    // poll. Rule: the input moved last wins between an absolute lever and the relative throttle inputs
    // (game controller R1/L1, stick forward/back buttons, a centred throttle axis). A lever in charge
    // that goes away (unplugged, cleared, reset) stays in charge at 0 (no thrust) until another
    // throttle input is used.
    static float JoyThrottleLever();
    static float JoyThrottleLeverMid();    // the same lever about its physical middle, -1..1 (hover craft)
    static void SetStickPage(bool open);   // page open: no stick control does its action
    static void ReopenPad();               // the sdlJoy.txt stick is no longer used alone: pick a game controller
    static void StickMissionStarted();     // a mission starts: levers wait until moved
    // "Enable Joystick" for the sticks: the query returns true when the player turned it off
    static void SetJoystickOffQuery(bool (*q)());
#endif

    static void QueryKeyboard(TInputState *arg);
    static void QueryPointer(TClickBoxInf *arg);
    static bool HasFocus() { return true; };
    
    static Input::TQueryState GetQueryInterface()
    { return Input::TQueryState(__ClassName, QueryKeyboard, QueryPointer, HasFocus); };
    
protected:
    static void CheckJoy();
    static void KeyDown(int16_t vk);
    static void KeyUp(int16_t vk);
    static int InputWatch(void *, SDL_Event *event);

    static SDL_JoystickGUID sdlReadJoyGuid();
    static bool sdlGUIDcmp(SDL_JoystickGUID &gd1, SDL_JoystickGUID &gd2);
    static int sdlJoyAxis(SDL_Joystick* joystick, int axis);
    static void sdlJoyReadMapping(SDL_Joystick* joystick);

    static void JoyPickAndOpen();
    static void JoyOpenDevice(int deviceIndex);
    static void JoyCloseDevice();
    static void CheckGameController(uint32_t *btnState);
#ifndef __ANDROID__
    static void JoyPickAndOpenSticks();
    static void CheckSticks(uint32_t *btnState);
    static void ReleaseSticks();
#endif
    static void CheckVRControllers(uint32_t *btnState);
    static void VRPointerButton(bool &state, bool down, int sdlBtn);
    static void ReleaseVRPointer();
    static int GameCtrlAxisVal(SDL_GameControllerAxis axis);
   

public:
    int16_t _bindedKey = -1;
    int32_t _sliderPos = 0;
    FrameRate::Slider _slider;   // desktop: the time-scaled slider (frame_rate.h)

    // The measured time (1/1024 s) of the frame being processed: INPEngine::QueryInput sets it
    // once per frame before the sliders are read.
    static void SetFrameMeasured(uint32_t measured);
    static float FrameMeasured() { return _frameMeasured; }
    
    static std::map<int16_t, int16_t> KBDMapping;
    
protected:
    static float _frameMeasured;
    static int _kbdLastDown;
    static int _kbdLastHit;
    static std::queue<int32_t> _inputText;
    
    
    static bool _mLstate;
    static bool _mRstate;
    static bool _mMstate;
    static bool _mDBLstate;

    static int _mLUcnt, _mLDcnt;
    static int _mRUcnt, _mRDcnt;
    static int _mMUcnt, _mMDcnt;

    static Common::Point _mPos;
    static Common::Point _mMove;
    static Common::Point _mMoveQuery; // Read on event and null it on query

    static Common::Point _mLDpos;
    static Common::Point _mRDpos;
    static Common::Point _mMDpos;

    static Common::Point _mLUpos;
    static Common::Point _mRUpos;
    static Common::Point _mMUpos;
    
    
    static bool                 _joyEnable;
    static SDL_JoystickGUID     _joyWantGuid;

    static SDL_Joystick        *_joyHandle;
    static SDL_GameController  *_gameCtrl;
    static SDL_JoystickID       _joyInstanceId;
    static SDL_Haptic          *_joyHaptic;
    static bool                 _joyDebug;
    static bool                 _joyStartHeld;
    static bool                 _joyPauseHeld;
    static bool                 _padThrottle;

    static std::array<int, MAXJOYMAP>  _joyAxisMap;
    static std::array<bool, MAXJOYMAP> _joyAxisMapInv;
    static std::array<int, MAXJOYMAP>  _joyButtonMap;
    static std::array<int, MAXJOYHAT>  _joyHatMap;

    static uint32_t             _joyButtonStates;
    static Common::Point        _joyPov;
    static Common::Point        _joyXYpos;
    static Common::Point        _joyZRZpos;
};

#endif // WINP_H_INCLUDED
