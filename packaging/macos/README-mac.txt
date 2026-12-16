HOW TO OPEN UA REFORGED ON A MAC (once, the first time)
macOS blocks apps that Apple has not notarised the first time. To open it:
1. Open UA Reforged. macOS says it "was blocked" or "Not Opened": click Done
   (not Move to Trash).
2. Open System Settings > Privacy & Security, scroll down to Security:
   "UA Reforged was blocked to protect your Mac". Click Open Anyway.
3. Click Open Anyway again and confirm with Touch ID or your password.
You only do this once. Details under "Installing" below.


UA REFORGED - for Macs with Apple Silicon (M1 or later), macOS 11 or newer
==========================================================================

The 1998 game Urban Assault on the open-source OpenUA engine, with modern
graphics. Unofficial, free, non-commercial fan project.

Free. No CD needed: the app gets the game files for you. This download
contains no game files at all: on first start the app downloads them, or uses
your own copy. See "Your game files" below.


INSTALLING
----------
1. Unzip the download and drag "UA Reforged.app" into Applications.
2. Open it the first time. The app is not notarised by Apple, so macOS blocks
   the first start once:
   a. Open UA Reforged. macOS says it "was blocked"; click Done.
   b. Open System Settings > Privacy & Security, scroll down to Security:
      "UA Reforged was blocked to protect your Mac". Click Open Anyway.
   c. Click Open Anyway again and confirm with Touch ID or your password.
   This needs an administrator: on a standard (non-admin) account, macOS asks
   for an administrator's name and password. You only do this once.
   (On macOS 14 and older, Control-click "UA Reforged" > Open > Open also
   works. On macOS 15 and newer it does not.)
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
   in UA Reforged's own folder (~/Library/Application Support/UA Reforged).
4. Every later start shows a small launcher: the campaign, Play, Install on my
   Quest, and Get the Reforge pack while it is not installed.


YOUR GAME FILES
---------------
"Download and play" downloads the original 1998 game with its Metropolis Dawn
add-on (the community's OpenUA Standalone Package, 445 MB) straight from the
Metropolis Dawn fan community's server onto your Mac. They host it, not us,
and the game files belong to Microsoft. If that link is not working, the app
says so and "Get help" opens the UA Reforged help page with other ways to get
the game. You can also use your own retail Urban Assault CD install (copy the
installed folder to your Mac) with "I already have the game".
To pick a different folder later, delete
    ~/Library/Application Support/UA Reforged/game-folder.txt


THE NEW LOOK: THE REFORGE PACK (OPTIONAL)
-----------------------------------------
Remastered units, buildings and skies, HD textures, restored videos, sharp
menus and the floor pack (a 1.6 GB download, 2.4 GB on disk; it needs about
4.5 GB free while it installs). "Download and play" includes it unless you
untick it. The app checks every file and sets the pack up. You can cancel;
the next start offers to resume. No internet: the game starts with the 1998
look. Skipped it? While the pack is missing, the launcher has a "Get the
Reforge pack" button.
Manual install: unzip every pack part so that this folder exists:
    ~/Library/Application Support/UA Reforged/reforge-pack/hd-models/
Things the pack does not cover keep their 1998 look (the campaign map always
does).


INSTALL ON MY QUEST (UA REFORGED VR)
-----------------------------------
UA Reforged VR is the Meta Quest app. To install it from this Mac: turn on
Developer Mode for the headset (once, in the Meta Horizon phone app), plug the
headset in with a USB-C cable, open UA Reforged and click "Install on my
Quest" (on the launcher every start, and on the first-start dialog when the
headset is plugged in; your Mac does not need the game for this). The app
also offers it by itself when it sees a headset. Headset not seen on the
first-start dialog? Click "Meta Quest…" there (it looks for the headset
again and has the help page), or hold the Option key while you open
UA Reforged. It downloads the VR app (14 MB) and, the first time, Google's
Android platform tools (adb, 16 MB) from Google, checks both, installs or
updates the app, and can copy your game files to the headset so it does not
download the game again. Nothing else on the headset changes. In the headset:
App Library > Unknown Sources > UA Reforged VR.
Help: https://uareforged.pages.dev/downloads/#quest-computer-h


SIZES
-----
Mac app: 13 MB download, 27 MB installed. Game: 445 MB download, 675 MB on
disk. Reforge pack: 1.6 GB download, 2.4 GB on disk. The first-start setup
(game + new look): 2.1 GB download, about 5.2 GB free disk space needed while
it installs. Full list:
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


IF SOMETHING GOES WRONG
-----------------------
The setup and download notices say what went wrong (not enough free disk
space, a damaged download, no internet, the download server) and have a "Get
help" button: it opens the UA Reforged help page, which links the Discord
community. So does the notice when the game stops unexpectedly. The launcher writes
~/Library/Application Support/UA Reforged/launcher.log; the game writes
~/Library/Application Support/UA Reforged/game/ENV/ypa_log.txt.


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
licences are inside the app: UA Reforged.app/Contents/Resources/licenses/;
the font licences (SIL OFL 1.1, IPA 1.0) are next to the fonts in
UA Reforged.app/Contents/Resources/engine/fonts/. The Reforge pack has its own
LICENSE.txt.
Urban Assault and all of its content belong to Microsoft.
