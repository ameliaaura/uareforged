# Installing and playing UA Reforged

UA Reforged is free. It needs **the original Urban Assault game files** (the folders `DATA` and `LEVELS`).
They belong to Microsoft, so we never host or ship them. The app fetches the free community **OpenUA Standalone
Package** (the full game plus the Metropolis Dawn add-on, 445 MB) for you, straight from the Metropolis Dawn
community's own server. Already have the game (your retail CD install)? Choose its folder instead. More in
[GAME-DATA.md](GAME-DATA.md). Every download and disk size: [SIZES.md](SIZES.md).

Downloads and checksums: **[uareforged.pages.dev/downloads](https://uareforged.pages.dev/downloads/)** and the
[GitHub releases](https://github.com/ameliaaura/uareforged/releases).

- [macOS](#macos)
- [Windows](#windows)
- [Linux (new)](#linux-new)
- [Meta Quest 3](#meta-quest-3)
- [The Reforge pack](#the-reforge-pack)
- [Graphics presets](#graphics-presets)
- [Keyboard (desktop)](#keyboard-desktop)
- [Where things are saved](#where-things-are-saved)
- [Importing old saves](#importing-old-saves)
- [Uninstalling](#uninstalling)
- [Something went wrong](#something-went-wrong)

---

## macOS

**Needs** an Apple Silicon Mac (M1 or later) with macOS 11 or newer. Intel Macs are not supported.

1. **Download** `UA-Reforged-<version>-macOS-arm64.zip` (14 MB), unzip it and drag **UA Reforged.app** into
   *Applications*.
2. **Open it the first time.** The app is not notarised by Apple, so macOS blocks the first start once:
   1. Open *UA Reforged*. macOS says it was blocked: click **Done**.
   2. Open *System Settings > Privacy & Security* and scroll down to *Security*: "UA Reforged was blocked to
      protect your Mac". Click **Open Anyway**.
   3. Click **Open Anyway** again and confirm with Touch ID or your password.

   This needs an administrator: on a standard (non-admin) account macOS asks for an administrator's name and
   password. You only do it once. (On macOS 14 and older, Control-click > **Open** also works; on macOS 15 and
   newer it does not.)
3. **Download and play.** The first start shows one dialog, *Get Urban Assault and play*, with the total size
   (2.1 GB), a rough time and the free disk space it needs (about 5.2 GB; it checks before anything downloads).
   Click **Download and play**: the app downloads the game (445 MB, from the Metropolis Dawn fan community's
   server) and the [Reforge pack](#the-reforge-pack) (1.6 GB) in one progress window, then starts the game.
   Already have the game? Click **I already have the game** and choose the folder that holds `DATA` and `LEVELS`.
   Untick **Include the new look** to keep the 1998 look for now.
4. **Play.** Every later start shows a small launcher: pick the campaign and click **Play**. The *Options* page
   has **Look** (1998 / Reforged) and **Quality** (Low to Ultra).

## Windows

**Needs** Windows 10 (version 1803 or newer) or Windows 11, 64-bit, and a graphics card with OpenGL 4.1 and a
current driver.

1. **Download** `UA-Reforged-<version>-Windows-Setup.exe` (60 MB) and run it. It is not code-signed, so
   SmartScreen may say *Windows protected your PC*: click **More info**, then **Run anyway**.
   It installs for your account only (no administrator rights), into your Programs folder under AppData, with a
   Start menu entry. Want it somewhere else? The `-Windows-x64.zip` has the same files: unzip it anywhere and
   start `UA Reforged.exe`.
2. **Download and play.** The first start shows one dialog: click **Download and play** (the game, 445 MB, and
   the Reforge pack, 1.6 GB, in one progress window; then the game starts), or **I already have the game** to
   choose your folder. Untick **Include the new look** to keep the 1998 look for now.
3. **Play.** Every later start shows a small launcher: pick the campaign and click **Play**. The *Options* page
   has **Look** (1998 / Reforged) and **Quality** (Low to Ultra).

## Linux (new)

New in 0.8.5. **Needs** a 64-bit PC (x86_64) with a desktop Linux that has glibc 2.35 or newer (Ubuntu 22.04+,
Linux Mint 21+, Debian 12+, Fedora 36+, SteamOS 3.5+, or similar), and a graphics driver with OpenGL 4.1 (Mesa
for AMD / Intel, or NVIDIA's driver). X11 and Wayland desktops both work (the game uses X11, through XWayland on
Wayland; `SDL_VIDEODRIVER=wayland` uses Wayland directly). ARM computers are not supported.

1. **Download** `UA-Reforged-<version>-Linux-x86_64.AppImage`, make it executable (file properties, or
   `chmod +x UA-Reforged-*.AppImage`) and start it. No FUSE on your system? Use the `-Linux-x86_64.tar.gz`
   instead: unpack it anywhere and start `./ua-reforged` in the folder.
2. **Download and play.** The first start shows one dialog: choose **Download and play** (the game, 445 MB, and
   the Reforge pack, 1.6 GB, in one progress window; then the game starts), or **I already have the game** to choose your folder (needs
   zenity or kdialog for the folder picker; otherwise start once with `--game-dir <folder>`). Untick
   **Include the new look** to keep the 1998 look for now. The dialogs work with mouse, keyboard or a game
   controller (d-pad, A, B), so a TV setup needs no keyboard after the download.
3. **Play.** Every start shows a small launcher with a **Play** button per campaign.

`--add-to-menu` adds UA Reforged to your desktop's application menu. On Steam / SteamOS: *Add a Non-Steam Game*
and pick the AppImage. The Linux edition has no *Install on my Quest* (use the Mac or Windows app).

## Meta Quest 3

UA Reforged VR is a separate app for the headset, with the Command Deck (the battlefield as a table-top
miniature) and a New Look / Original switch. It is not in the Meta Horizon Store, so you install it yourself
("sideloading"). Built and tested on the Quest 3; the Quest 3S has the same chip and should work, but is
untested. Quest 2 and Quest Pro are untested.

**You need** the headset, a USB-C cable that carries data, a Mac or Windows PC, and Developer Mode (free).

1. **Turn on Developer Mode (once).** Sign in at [developers.meta.com/horizon](https://developers.meta.com/horizon/)
   with your headset's account and create an organisation (any name; Meta may ask you to confirm the account
   first). Then in the **Meta Horizon** phone app: *Devices > your headset > Headset settings > Developer mode > On*.
   Restart the headset. Meta's own guide:
   [set up your headset for development](https://developers.meta.com/horizon/documentation/native/android/mobile-device-setup/).
2. **Connect it.** Plug the headset into your computer, put it on and choose **Allow** for USB debugging
   (tick *Always allow from this computer*).
3. **Install the app.** Pick one:
   - **The easy way: from UA Reforged on your computer.** Start the desktop app and click **Install on my
     Quest**: it is on the first-start dialog and on the launcher every start, and the app offers it by itself
     when it sees a headset. Your computer does not need the game for this. On Windows the Start menu shortcut
     **Install UA Reforged VR on my Quest** does the same. The app downloads and checks the
     VR app and, the first time, Google's Android platform tools (adb), installs or updates the app, and can
     copy your game files to the headset. Nothing else on the headset changes. On Windows you may need Meta's
     [Oculus ADB Drivers](https://developers.meta.com/horizon/downloads/package/oculus-adb-drivers/).
   - **SideQuest**: install [SideQuest](https://sidequestvr.com/setup-howto) (the Advanced Installer), wait for
     the green dot, drag `UA-Reforged-VR-<version>-Quest3.apk` onto its window.
   - **adb**: with Google's [Platform Tools](https://developer.android.com/tools/releases/platform-tools):
     `adb install -r UA-Reforged-VR-<version>-Quest3.apk`
4. **Start it.** In the headset: *App Library >* the filter at the top right *> Unknown Sources > UA Reforged VR*.
5. **First launch.** Point a controller at a button and pull the trigger. Choose **Get the game** (fetched onto
   the headset from the Metropolis Dawn community's server), or copy your own game folder into
   `Android/data/io.github.ameliaaura.uareforged.vr/files/ua` and choose **Check again**. Then say yes to the
   **Reforge pack for Quest** for the new look. Use Wi-Fi and keep the headset on its charger while it downloads.

In the game: *Pause > Settings > LOOK* switches between New Look and Original (from the next level);
*Pause > Settings > DISPLAY* sets the refresh rate (90 Hz by default). Hold the Meta button on the right
controller to recentre.

Step-by-step with pictures: the site's [Quest guide](https://uareforged.pages.dev/downloads/#quest-computer-h).

## Anonymous usage stats (optional)

On the first start after installing or updating, UA Reforged asks once: **"Help make UA Reforged better?"**
With **Yes, happy to help** the app sends a crash report if the game crashes, a short performance
summary after each mission, how missions end and how long they take to load, how long the app is open, which kind
of controls you use, a coarse description of the computer or headset, a few error codes and a count of how many
people play. **No thanks** (or closing the
question) keeps it off; nothing is pre-selected. Change it any time:

- **Mac / Windows / Linux:** *Options* > **SEND ANONYMOUS USAGE STATS: ON / OFF** (near the bottom, next to
  *Report a bug*; it applies at once).
- **Quest:** *Pause > Settings > CONTROLS, PRIVACY >* **SEND ANONYMOUS USAGE STATS**.

No name, no IP, no files, no personal data. Turning it off deletes the random install number, anything not yet
sent and any crash file. Everything sent, field by field: [usage-stats.md](usage-stats.md).

**Send Feedback (desktop):** press **F12** on any screen, choose *Send Feedback* in the Paused menu, or
*Options* > **REPORT A BUG (F12)**. Pick Bug, Confusing or Idea, write what happened in your own words and press
Send. A screenshot of the game (without the box) is included unless you untick it; the box lists exactly what is
sent before you send it (no file paths or saves, and no name unless you type one to credit: it is shown on the board
only if we keep it). Reports go to the site's open feedback board; we read every one before anything is public, and
screenshots are only seen by us. *YOUR REPORTS* shows what became of the reports you sent from that profile (the board
is asked only when you open it or press Refresh). Single-player missions wait while the
box is open. If it cannot be sent, your words stay in the box: try again or open the web form. The key can be
changed in *Options > Input* (*SEND FEEDBACK*). Details: [report-box.md](report-box.md).

**Report a bug (Quest):** *Pause >* **Report a Bug** opens the feedback form on the site in your browser with a
short reference already filled in; the reference also stays on the menu row, in case the browser doesn't come up
(type it into the form at uareforged.pages.dev/contribute).

## Game controllers (desktop)

Any controller SDL knows works (DualSense, DualShock 4, Xbox and most others). Plug it in before starting
the game.

| Button | Does |
|---|---|
| Left stick | steer; tanks: aim the gun up / down (or drive, see below); aircraft: nose up / down |
| R1/L1 (RB / LB) | drive forward / back; aircraft: faster / slower |
| Right stick, D-pad | aim the gun (tanks) |
| R2/L2 (RT / LT) | fire weapon / fire machine gun |
| Triangle (Y) | missile camera |
| Cross (A) | brake |
| Options (Menu) | the in-mission menu (Esc) |
| Share / Create, touchpad click (View on Xbox) | pause in single player; press again to continue |

*Options > Input* and the in-mission menu's **CONTROLLER SETTINGS** have:
- **Tank stick layout: AIM** (ticked): the left stick aims the gun, R1/L1 drive. **DRIVE** (not ticked): the
  left stick drives, the right stick aims, and R1/L1 also drive while the left stick is centred.
- **Invert vertical aim (tanks)** and **Invert vertical aim (aircraft)**: off = push the stick up and the gun /
  nose goes up; on = the other way round (flight-sim style). The tank setting also covers station guns and
  the host station's view. Keyboard and mouse keep their own keys.

**CONTROLLER BUTTONS** (a button on *Options > Input* and a row on the in-mission **CONTROLLER SETTINGS** page)
changes what each button does. The table above is the default.
- Pick an action, then press the pad button for it within 5 seconds (Esc cancels). Every button counts: triggers,
  D-pad, stick clicks, Share / View, Guide, touchpad, paddles.
- Besides the actions above, the keyboard hotkeys can go on a button too: map, squadron manager, give orders,
  create, add to squad, next unit, jump to the host station, aggressiveness, HUD and so on.
- A button another action already has swaps with it; the page says which. **Reset to defaults** puts the table
  above back. Backspace clears a row.
- Use it with the controller (D-pad or left stick to move, A to choose, B to go back), or with the mouse and keys.
- Start / Options always opens the in-mission menu, even after you give it another job, so you cannot lock
  yourself out.
- Changes apply at once and are saved in your profile (`padbtn_…` lines in `user.txt`; only the changed ones).
  The sticks stay as they are (see the layout and invert settings above). VR has its own controls.

In single player the in-mission menu holds the mission while it is open. Settings changed there are saved
to your profile straight away, without saving the mission.

## Flight sticks, throttles and pedals (desktop)

Joysticks that SDL does not know as game controllers can be used too: a flight stick, a separate throttle,
rudder pedals, a wheel, a HOTAS set (stick + throttle), several at once. Plug them in before or during the game;
no restart is needed. Devices that do not look like game controls are left alone (keyboards, mice, touchpads,
motion sensors, RGB / lighting controllers and similar; the input log names each one it skips).

**Nothing moves until you move it.** A device settles for half a second after it is plugged in; where its axes
rest then counts as "doing nothing". An axis starts to count once you move it clearly away from that rest, a
button or hat held at that moment counts once you let go of it, and a throttle lever waits to be moved again at
the start of every mission. An idle wheel, pedals or a parked throttle never steer or drive on their own.

Without any setup:

| Control | Does |
|---|---|
| Stick left / right | steer; aircraft: turn (the game banks by itself); host station: look left / right |
| Stick forward / back | aircraft: nose down / up; tanks: drive (see *Tank stick layout*); host station: look up / down |
| Twist (or pedals) | adds to steering (Urban Assault has no separate rudder) |
| Throttle lever or slider | aircraft: speed, where the lever is = how much thrust (its resting end = none) |
| Trigger and buttons 2-8 | fire, machine gun, missile camera, brake, then the four free joystick keys of the key list |
| Hat | aim the gun up / down / left / right |

- The game tells a throttle lever from a twist by where it rests when the device settles: a lever rests at one
  end (either end; that end is "no thrust"), a twist in the middle. A separate throttle (its name or type says
  throttle) gives speed from its first axis and steering from its rocker; pedals give steering from their rudder
  axis (toe brakes are left free); a wheel gives steering from its wheel only. Anything else you bind yourself.
- **Throttle lever and the other throttle inputs:** the one you used last is in charge. Press R1/L1 on a game
  controller (or a stick button bound to *Drive forward / back*) and that takes over; move the lever and the lever
  takes over again. If the lever in charge is unplugged or cleared, the throttle goes to zero, never to full.
- **Tanks.** *Tank stick layout: DRIVE*: the stick drives (forward / back) and steers, the hat aims the gun; the
  throttle lever does nothing. *AIM*: the stick's forward / back aims the gun and the throttle lever is the driving
  speed (resting end = brake). Reversing in AIM is on the keyboard or R1/L1.
- **Host station:** the stick looks around; the throttle does nothing.
- Hover craft that rise and sink (instead of flying forward on thrust): the lever's middle holds height, forward
  rises, back sinks.

**STICK AND THROTTLE** (a button on *Options > Input*, beside *Invert steering (controller)*) changes all of this:
- Choose a row, then move the axis or press the button you want, on any connected device, within 6 seconds (Esc
  cancels). A switch that is already on does not count: flip it or press another button. The page shows each
  binding as *device name: Axis 3* and, for axes, the value the game gets now.
- Under each axis: **Invert**, **Dead zone** (0 to 25 %), **Response** (*Linear*, *Gentle centre*, *Soft centre*)
  and for the throttle **Throttle lever (rest = minimum)**: on for a lever that stays where you leave it, off for
  a spring-centred axis (then it speeds up / slows down as in 1998).
- Buttons and hat directions can do any action of *CONTROLLER BUTTONS*, including the keyboard hotkeys.
- A control that another action of the same device had is taken from it; the page says which. Binding an action
  on one device takes it off the other connected devices.
- **Clear a binding**, then choose the row (or Backspace on a row). **Reset to defaults** gives every connected
  device its defaults back (they count once moved).
- Bindings are kept per device in `joystick.txt` in the app's settings folder. Two identical sticks are told apart
  by the order they are connected in. A device that is not plugged in keeps its bindings for next time.
- **Old setups keep working.** A stick you chose in `env/sdlJoy.txt`, or set up in `joyconf.txt`, keeps the 1998
  mapping and behaviour exactly until you change something for it on this page (the stick chosen in `sdlJoy.txt` is
  used alone, as before). Your first change saves that mapping as its bindings.
- *Enable Joystick* off turns every stick off too (axes, buttons, hotkeys). Game controllers keep the table above
  and *CONTROLLER BUTTONS*; a stick and a controller can be used together. Force feedback: a game controller's own
  rumble, or with no game controller the first force-feedback stick; effects stop before an unplugged device is
  closed. VR and the Quest keep the 1998 single-joystick behaviour and have their own controls.

## The Reforge pack

The pack is the new look: rebuilt units and host stations, buildings, skies, HD textures, restored videos, sharp
menus and the detailed floor. It is optional; without it the game keeps its 1998 look.

- **Desktop:** *Download and play* on first start includes it: 1.6 GB in two parts, 2.4 GB on disk (about
  4.5 GB free while it installs). It checks every part's SHA-256, sets the pack up (about 30 seconds) and starts
  the game. Cancelling is fine; the next start resumes. Skipped it? The launcher shows **Get the Reforge pack**
  while none is installed.
- **By hand:** download the parts from the Downloads page and unzip them into the app's data folder so that
  `reforge-pack/hd-models/` exists. The next start finishes the setup.
- **Quest:** the headset downloads its own version of the pack, the Reforge pack for Quest (712 MB, textures made
  for the Quest's GPU).

The pack has its own licence (see the [README](../README.md#licences)).

## Graphics presets

*Options* (desktop): **Look: 1998** draws the game exactly as in 1998. **Look: Reforged** adds the Reforged
renderer (shadows, glow, trails, battle marks, skies and atmosphere) and, with the pack, the new models and textures,
at **Quality** Low, Medium, High or Ultra. On first launch you pick the look, and a short benchmark picks the quality.
In a mission, **F10** shows the battle in the other look (a preview; *Keep This Look* in the Paused menu makes it
yours).

- **Advanced graphics and display** (a button on Options) opens the **Advanced graphics** page: every feature in
  plain words (Reforged units, HD textures, Lighting, Shadows, Glow, View distance, Fog edge, Sharp menus & icons,
  *Cutscenes: Match look / Sharper / 1998* and more) and *Reset to quality defaults*. Its top-right button opens
  **Display and compatibility**: graphics device, the 1998 renderer's switches, *Aspect* (Auto, Stretch, Keep 4:3,
  Fill), *Interface size* (Auto, 1x to 3x), *High-DPI* (Mac and Linux) and *Edit tuning file*.
- **TV MODE** (under Display Resolution): the biggest in-mission interface the 1998 layout allows (2x on a 1080p
  TV, 4x on 4K) with a margin from the screen edges, and the controller moves the menu pointer. On a big TV far away
  the text is still small: sit closer or turn down the TV's zoom / overscan.
- **Show frame rate** (Options > Game): a frame-rate number in the top-right corner of a mission.

## Keyboard (desktop)

- **KEYS: 1998 / WASD / CUSTOM** (*Options > Input*): one click switches driving and flying to W A S D (gun R / F,
  brake Ctrl, add to squad E, Squadron Manager Q). Keys you set yourself stay; the game asks before it takes one.
- **Helicopters with Modern keys**. Press **W** to tilt the nose and aim down or **S** to tilt up.
  The up and down arrows still tilt the nose. Hold **R** to increase lift or **F** to reduce it.
  To take off, start with **R**, then tilt forward with **W**. You can use both pairs together.
  The reticle follows the helicopter’s nose. Changing lift takes a moment to change your altitude.
  Planes keep **W/S** for speed. Ground vehicles keep **R/F** for aiming.
  The 1998 layout and profiles with different pitch, speed or ground aim keys use the usual aircraft bindings.
- **Shift adds to route** (*Options > Input*, off by default): each Shift-click on the map adds a stop to the
  selected squad's route (up to 32).
- New players get **beginner tips** in the first missions and a *New to Urban Assault? Start here* card on the title
  screen; *Options > Game* turns the tips off or resets them. To win a mission, open the Transporter Gate (hold its
  sector and all its key sectors) and beam your Host Station into it.

## Where things are saved

| | Data folder | Your saves and settings |
|---|---|---|
| macOS | `~/Library/Application Support/UA Reforged/` | `…/game/` |
| Windows | `%LOCALAPPDATA%\UA Reforged\` | `…\game\` |
| Linux | `~/.local/share/UA Reforged/` (`$XDG_DATA_HOME`) | `…/game/` |
| Quest | `Android/data/io.github.ameliaaura.uareforged.vr/files/` | inside the app's folder |

The app only **reads** your game folder; it never changes it. To choose a different game folder, delete
`game-folder.txt` in the data folder and start the app again.

## Importing old saves

Played Urban Assault before? Bring your campaign over (desktop):

1. On the title screen click **Save/Load**, then **IMPORT SAVES**.
2. A folder window opens: pick the folder of your old game. Any of these works: the game folder itself (it has
   `DATA`, `LEVELS` and `SAVE`), its `SAVE` folder, or one profile folder inside `SAVE`. **CHOOSE FOLDER** opens the
   window again. You can also cancel it and type or paste the folder (Ctrl+V, Cmd+V on a Mac) and press Enter, or
   drop the folder on the game window.
3. The page lists every profile it found with its play time, missions won and the date it was last saved. Profiles
   marked `+` will be imported; click one to unmark or mark it. A profile marked `-` cannot be imported: the line
   under the title says why when you select it.
4. Click **IMPORT**. The profiles appear in your list (marked `=` on the import page); load one as usual.

What it does and doesn't do:

- It **copies**. Your old folder is only read, never changed.
- It **never overwrites**. If you already have a profile with that name, the copy gets a number (*SDU7 2*).
- A profile whose `user.txt` is damaged is not imported. A damaged mission save inside a good profile is left out
  and the rest comes in.
- Metropolis Dawn campaigns keep their own saves (`Ghorsave`, `Taersave`). To import those, start that campaign in
  the launcher first, then import.
- If your saves are not where you expect on Windows: the 1998 game installed under *Program Files* wrote them to
  `%LOCALAPPDATA%\VirtualStore\Program Files (x86)\<game folder>\SAVE`. Picking the game folder looks there too.
- A profile that played at 640 x 480 is asked once about the screen's size, as any existing player is.

- The profile's own markers come with it (`sgisold.txt`, `resfit.txt`, `wintip.txt`); your look and graphics
  choices (`look.txt`, `gfx.txt`, `gfx-look.txt`) stay as they are on this computer.
- Links (shortcuts, aliases, symbolic links) inside the folder are not followed.

Tested with: the Metropolis Dawn community package (OpenUA), profiles written by UA Reforged 0.8.5, a mid-mission
save, and a profile in the 1998 file layout rebuilt from the 1998 writer's keys. Saves written by the original 1998
game itself and by repacks use the same format but were not tested with real samples.

## Uninstalling

- **macOS:** move *UA Reforged.app* to the Bin. To remove the downloaded game, pack and saves too, delete
  `~/Library/Application Support/UA Reforged/`.
- **Windows:** *Settings > Apps > UA Reforged > Uninstall* (or *Uninstall UA Reforged* in the Start menu). It
  asks whether to delete UA Reforged's data folder (`%LOCALAPPDATA%\UA Reforged`) as well. Your own game folder is never touched.
- **Linux:** delete the AppImage (or the tar.gz folder). To remove the downloaded game, pack and saves too,
  delete `~/.local/share/UA Reforged/`; `--add-to-menu` also wrote `~/.local/share/applications/ua-reforged.desktop`.
- **Quest:** *App Library > Unknown Sources > UA Reforged VR > … > Uninstall*. This also removes the downloaded
  game and pack from the headset.

## Something went wrong

- **"Files are missing" after choosing a folder:** you picked the wrong level of folder. Choose the one that
  holds `DATA` and `LEVELS` directly: not the zip, not a folder above it, not `DATA` itself.
- **A download broke:** the app says what went wrong, cleans up and offers the help page. Try again later, or
  choose a folder instead.
- **The game stopped:** the notice has a **Show log in Finder** / **Show log in Explorer** button that opens the
  folder with the log file.
- **Logs** (attach them to a [bug report](https://github.com/ameliaaura/uareforged/issues/new/choose)):
  - macOS: `~/Library/Application Support/UA Reforged/launcher.log` and `…/game/ENV/ypa_log.txt`
  - Windows: `%LOCALAPPDATA%\UA Reforged\launcher.log`, `engine.log` and `game\ENV\ypa_log.txt`
  - Linux: `~/.local/share/UA Reforged/launcher.log` (the engine's output too) and `…/game/ENV/ypa_log.txt`
  - Quest: `adb logcat -d -s UAVR`
- **Questions:** [Discussions > Q&A](https://github.com/ameliaaura/uareforged/discussions/categories/q-a).
