UA REFORGED - for Windows 10 (version 1803 or newer) and Windows 11, 64-bit
===========================================================================

The 1998 game Urban Assault on the open-source OpenUA engine, with modern
graphics. Unofficial, free, non-commercial fan project.

Free. No CD needed: the app gets the game files for you. This download
contains no game files at all: on first start the app downloads them, or uses
your own copy. See "Your game files" below.


IF WINDOWS WARNS YOU
--------------------
UA Reforged is not signed, so Windows may warn about it:
- "Windows protected your PC" (SmartScreen) when you start the installer:
  click "More info", then "Run anyway".
- Windows Security has flagged UA Reforged's game file
  (UA-Reforged-engine.exe) by mistake before and removed it; then the game
  does not start, and the launcher says so. To get it back:
  1. Open Windows Security > Virus & threat protection > Protection updates
     > Check for updates.
  2. Open Protection history, choose the entry for UA-Reforged-engine.exe,
     then Actions > Restore.
  3. Start UA Reforged again. (Or install UA Reforged again.)
  The engine is built from its public source code:
  https://github.com/ameliaaura/uareforged


INSTALLING
----------
1. Run UA-Reforged-@VERSION@-Windows-Setup.exe ("More info" > "Run anyway" if
   SmartScreen asks, see above).
2. The installer puts UA Reforged in your own account (no administrator
   rights needed, in your Programs folder under AppData), with "UA Reforged"
   in the Start menu and on the desktop. Uninstall it from Settings > Apps,
   or with "Uninstall UA Reforged" in the Start menu (that also removes the
   desktop shortcut).
   Want it somewhere else? The zip has the same files: unzip it anywhere and
   start "UA Reforged.exe".
3. The first start shows one dialog, "Get Urban Assault and play". It says
   how much it downloads (2.1 GB with the new look), how long that takes
   (about 10 minutes at 30 Mbit/s, longer on slower connections) and how much
   free disk space it needs (about 5.2 GB), and checks the
   free space before anything downloads. Click "Download and play": the app
   downloads the game and the new look, shows one progress window for both,
   and then starts the game. Untick "Include the new look" to keep the 1998
   look for now (you can get it later from the launcher).
   Already have the game? Click "I already have the game" and choose its
   folder (the one that contains DATA and LEVELS).
   UA Reforged only reads your game folder; your saves and settings are kept
   in UA Reforged's own folder (%LOCALAPPDATA%\UA Reforged).
4. Every later start shows a small launcher: the campaign, Play, Install on my
   Quest, and Get the Reforge pack while it is not installed.


YOUR GAME FILES
---------------
"Download and play" downloads the original 1998 game with its Metropolis Dawn
add-on (the community's OpenUA Standalone Package, 445 MB) straight from the
Metropolis Dawn fan community's server onto your PC. They host it, not us,
and the game files belong to Microsoft. If that link is not working, the app
says so and "Get help" opens the UA Reforged help page with other ways to get
the game. You can also use your own retail Urban Assault CD install with "I
already have the game".
To pick a different folder later, delete
    %LOCALAPPDATA%\UA Reforged\game-folder.txt


THE NEW LOOK: THE REFORGE PACK (OPTIONAL)
-----------------------------------------
Remastered units, buildings and skies, HD textures, restored videos, sharp
menus and the floor pack (a 1.6 GB download, 2.4 GB on disk; it needs about
4.5 GB free while it installs). "Download and play" includes it unless you
untick it. The app checks every file and sets the pack up. You can cancel;
the next start offers to resume. No internet: the game starts with the 1998
look. Skipped it? While the pack is missing, the launcher has a "Get the
Reforge pack" button.
Manual install: unzip every pack part into %LOCALAPPDATA%\UA Reforged\ so
that this folder exists:
    %LOCALAPPDATA%\UA Reforged\reforge-pack\hd-models\
The next start sets the pack up (it rebuilds the shared files as hard links).
Things the pack does not cover keep their 1998 look (the campaign map always
does).


INSTALL ON MY QUEST (UA REFORGED VR)
-----------------------------------
UA Reforged VR is the Meta Quest app. To install it from this PC: turn on
Developer Mode for the headset (once, in the Meta Horizon phone app), plug the
headset in with a USB-C cable, start UA Reforged and click "Install on my
Quest" (on the launcher every start, and on the first-start dialog when the
headset is plugged in; your PC does not need the game for this). The Start menu shortcut "Install UA
Reforged VR on my Quest" does the same, and the app offers it by itself when
it sees a headset. Headset not seen on the first-start dialog? Click "Meta
Quest..." there (it looks for the headset again and has the help page), use
that Start menu shortcut, or hold Shift while you start UA Reforged. Windows may also need Meta's "Oculus ADB Drivers".
It downloads the VR app (14 MB) and, the first time, Google's Android
platform tools (adb, 8 MB) from Google, checks both, installs or updates the
app, and can copy your game files to the headset so it does not download the
game again. Nothing else on the headset changes. In the headset: App Library
> Unknown Sources > UA Reforged VR.
Help: https://uareforged.pages.dev/downloads/#quest-computer-h


SIZES
-----
Windows installer: 61 MB download, 194 MB installed (the zip: 81 MB). Game:
445 MB download, 675 MB on disk. Reforge pack: 1.6 GB download, 2.4 GB on
disk. The first-start setup (game + new look): 2.1 GB download, about 5.2 GB
free disk space needed while it installs. Full list:
https://github.com/ameliaaura/uareforged/blob/main/docs/SIZES.md


GRAPHICS
--------
The Options page has two graphics choices:
- Look: 1998 (exactly as it shipped) or Reforged (the new look; needs the
  Reforge pack). In a single-player mission, F10 (or Esc menu > Switch to
  1998 Look / Switch to Reforged Look) switches the look on the spot.
- Quality: Low, Medium, High or Ultra. On the first start with the Reforge
  pack, a screen asks once which look you want, then a short graphics test
  (a camera tour of about 15 seconds) sets the quality for you.
Advanced lists every graphics feature on its own. INTERFACE sets the size of
the menus and the HUD: a bigger size helps on a TV across the room.
Needs a graphics card with OpenGL 4.1 or newer and a current driver.


IF SOMETHING GOES WRONG
-----------------------
The setup and download notices say what went wrong (not enough free disk
space, a damaged download, no internet, the download server) and have a "Get
help" button: it opens the UA Reforged help page, which links the Discord
community. So does the notice when the game stops unexpectedly.
The launcher writes %LOCALAPPDATA%\UA Reforged\launcher.log, the engine
%LOCALAPPDATA%\UA Reforged\engine.log and
%LOCALAPPDATA%\UA Reforged\game\ENV\ypa_log.txt.


PLAYING TOGETHER (WINDOWS FIREWALL)
-----------------------------------
To let friends join co-op games you host, Windows Firewall must let UA
Reforged in. The installer offers this on its "Playing together" page: it
adds one rule, "UA Reforged co-op hosting (UDP in)", for UA Reforged's game
file only and only for UDP, on home and public networks. Windows asks for
permission once. Uninstalling UA Reforged removes the rule.
If you said no, or if the Windows question was hidden behind the game and
Windows blocked the game, the launcher notices the block when you start
UA Reforged and offers "Fix it" (Windows asks for permission once).


PRIVACY
-------
Anonymous usage stats are optional and off unless you say yes (the first start
asks once; Options > SEND ANONYMOUS USAGE STATS changes it). When on: crash
reports, a performance summary after each mission, how missions end and how
long they load, how long the app is open, the kind of controls used, coarse
hardware steps (memory, cores, refresh rate, screen size), error codes, a
usage count, how far a new install got (title screen, first mission), whether
a training lesson was finished, and how hosting and joining co-op games went
(never a code, an address or a name). No name, no IP, no files, no personal data. Options > REPORT A
BUG opens the feedback form on the website in your browser. Details:
https://github.com/ameliaaura/uareforged/blob/main/docs/usage-stats.md

LICENCE
-------
Engine: GNU GPL version 2 (LICENSE-engine-GPL-2.0.txt). The matching source
code: https://github.com/ameliaaura/uareforged (see SOURCE.txt). Third-party
licences (SDL2, OpenAL Soft, Lua, Ogg/Vorbis, FFmpeg under the LGPL and the
libraries they use) are in the licenses folder; the font licences (SIL OFL
1.1, IPA 1.0) are next to the fonts in engine\fonts\. The Reforge pack has
its own LICENSE.txt.
Urban Assault and all of its content belong to Microsoft.
