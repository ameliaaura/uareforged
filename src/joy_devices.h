#ifndef JOY_DEVICES_H_INCLUDED
#define JOY_DEVICES_H_INCLUDED

#include <SDL2/SDL.h>
#include <map>
#include <string>
#include <vector>

#include "joy_bind.h"

// Joystick-class devices (desktop, outside a VR session): every connected device that SDL does
// not know as a game controller and that looks like a game control (JoyBind::Ignored) is opened
// through the raw joystick API, any number at once, and comes and goes with hot-plugging.
//
// Nothing moves until the player moves it:
// - a device settles for kSettleMs after it is connected; then where each axis rests is noted,
//   and a device seen for the first time gets its defaults from those rest positions;
// - an axis counts only once it has travelled more than kWakeTravel away from that rest (or was
//   moved to bind it on the page); a throttle lever is put back to sleep at each mission start;
// - a button or hat direction held when the device settles, or when the STICK AND THROTTLE page
//   closes, counts only after its own release.
//
// Roles: a device with a section in joystick.txt uses its bindings. A device without one that
// the player chose in env/sdlJoy.txt, or set up in joyconf.txt, keeps the 1998 single-device
// mapping exactly (JoyBind::LegacyEvaluate); the chosen one is used alone, as before (no game
// controller, no other stick). The first change on the page for such a device saves its mapping
// as bindings and ends that.
// With no such device connected nothing here runs per frame but an empty loop.
namespace JoyDevices
{

static const uint32_t kSettleMs = 500;
static const int kWakeTravel = 10000;   // raw units (the full travel is 65535)

enum Role { ROLE_BINDINGS = 0, ROLE_LEGACY, ROLE_CHOSEN };

struct Device
{
    SDL_Joystick *joy = NULL;
    SDL_JoystickID inst = -1;
    SDL_Haptic *haptic = NULL;
    std::string key;         // "<GUID>#<n>"
    std::string guid;
    std::string name;
    int type = 0;
    int axes = 0, buttons = 0, hats = 0;
    int role = ROLE_BINDINGS;
    JoyBind::LegacyMap legacy;
    uint32_t connectMs = 0;
    bool settled = false;
    std::vector<int> rest;          // per axis, where it rested once settled
    std::vector<bool> awake;        // per axis
    std::vector<bool> supBtn;       // per button: held when it settled / the page closed, not yet released
    std::vector<int> supHat;        // per hat: direction bits held then
    JoyBind::DeviceState state;     // last poll (raw, unmasked: the page shows it)
};

void Init(const std::string &chosenGuid);    // after SDL's joystick init (reads joystick.txt, opens what is there)
void Added(int deviceIndex);                 // SDL_JOYDEVICEADDED for a non game controller
bool Removed(SDL_JoystickID inst);           // true when it was one of ours
void CloseAll();

int Count();
const Device &Get(int i);                    // connected devices, in connection order
bool Exclusive();                            // the env/sdlJoy.txt stick is connected and used alone
// the bindings shown / edited for a device (a legacy device: its mapping as bindings, not saved yet)
JoyBind::DeviceBinds &Binds(const std::string &key);
// the page changed something for this device: a legacy device's mapping becomes its saved bindings
void Changed(const std::string &key);

// one poll of every device: the combined output of the bindings, and of the legacy devices
void Poll(JoyBind::Output &out, JoyBind::LegacyOut &legacy, bool &anyLegacy);

void MissionStarted();                       // throttle levers sleep until moved again
void SuppressHeld();                         // the page closed: held controls wait for their release

bool Save();                                 // joystick.txt (atomic; no write when unchanged)
void ResetToDefaults(const std::string &key);
std::string FilePath();

SDL_Haptic *Haptic();                        // the first device with force feedback, or NULL

// Bind-by-moving: CaptureStart remembers where every axis is and which controls are held; then
// CaptureAxis reports the axis that moved furthest (more than a quarter of its travel) from there,
// CaptureControl a button or hat direction that went from released to pressed since (a control
// already held at the start counts only after its release and a new press).
void CaptureStart();
bool CaptureAxis(int *dev, int *axis);
bool CaptureControl(int *dev, JoyBind::Source *src);
}

#endif
