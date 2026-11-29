# The Reforge visual upgrade

Everything the Reforged renderer adds is drawn by the engine itself (procedural shadows,
glow, trails, battle marks, atmosphere, the sharp UI text layer). The optional Reforge pack adds
remastered unit models, buildings and skies, HD textures, restored videos, sharp UI packs and
the floor pack. Without it the game keeps its 1998 look.

## The Reforge pack in the macOS app

The app looks for the pack in `~/Library/Application Support/UA Reforged/reforge-pack/`. When
none is there it offers a one-click download (`packaging/macos/downloads.sh`): the download
address and the size and SHA-256 of every part are in `packaging/macos/downloads.txt`. Each
link is checked first, each part's checksum is checked, the parts are unpacked next to the download, the pack's `install-links.sh --verify` rebuilds
and checks the shared files, and only then the folder is moved into place. A cancelled or broken
download resumes on the next start; the player's game folder is never touched. The launcher
links `hd-models/`, `hd-textures/` and `hd-fmv/` into the game's working folder and sets
`UA_HDMODELS_DIR`, `UA_SKY_DIR`, `UA_UI_DIR` and `UA_R2_GROUND_DIR`. "Don't ask again" writes
`~/Library/Application Support/UA Reforged/reforge-pack-offer-off`; delete it to get the offer
back. A broken link (no answer, HTTP error, a web page instead of the file, wrong size, a stall
of 30 s after two automatic resumes, a bad checksum) gives a plain notice with *Open help page*
or *Try again later*, removes the partial files, and the game starts with the 1998 look.

Before any download the app reads `links_url` (the site's `release/links.json`): its
`game_url`, `game_min_bytes`, `pack_url`, `pack_parts`, `help_url`, `pack_help_url` and
`message` replace the built-in values, so a broken link can be fixed without a new app. The
file is only parsed and checked (`packaging/macos/links.js`: strict types, https only, hosts on
the `allow_host` list of `downloads.txt`); one bad value rejects the whole file and the built-in
values are used. Testing: `UA_LINKS_URL`, `UA_GAME_URL`, `UA_PACK_URL` (other addresses),
`UA_GAME_AUTO=get`, `UA_PACK_AUTO=yes|no`, `UA_NOTICE_AUTO=help|folder|later`, `UA_PACK_NOUI=1`.

**New-version notice (desktop, from 0.8.5).** The app reads links.json once per start, in the background from
the moment it knows the game folder (the setup, the pack and the Quest install use that same read). Its optional
`latest` field names the newest version per platform:
`"latest": {"mac": {"version": "0.8.5", "url": "https://uareforged.pages.dev/downloads/"}, "windows": {...}, "linux": {...}}`.
`version` = 2 to 4 numbers (`0.8.5`, `0.8.4.1`; compared part by part, missing parts = 0), `url` = https on
`github.com/ameliaaura/uareforged` or `uareforged.pages.dev` only (no port, query, `.`/`..` segments). A bad `latest`
is dropped on its own (logged `latest_ignored`); the rest of the file still counts. Older apps skip the key. When
the version is newer than the app's own (`app_version`, written into `downloads.txt` by the build script), one
dialog before the game starts: Update now / Later / Don't remind me for this version (`update-skip.txt` in the app's
support folder; a newer version asks again) / What's new (opens the url). **One-click update:** the entry's optional
`"update": {"url": "<file on the release page>", "manifest": "<base64>", "sig": "<base64>"}` (made by
`tools/sign-update.sh`) carries a manifest (`name`, `version`, `platform`, `bytes`, `sha256`) signed with ECDSA P-256 /
SHA-256. The app checks the signature against `update_key` in `downloads.txt` (`/usr/bin/openssl` on the Mac, .NET
`ECDsaCng` on Windows, the system's `openssl` on Linux), then that the manifest names its platform, a version newer than its own (no downgrade or
replay) equal to `latest.version`, and the file's name; after the download, size and SHA-256. Mac: the zip is unpacked
next to the app, `codesign --verify --deep --strict`, same bundle id and version, the apps are swapped (the old one
kept as a hidden `.<name>-<version>.update-backup` until the new one has started; put back if it does not start
within 60 s), then `open -n`. A translocated app or a folder it may not write to gets the download page with a short
explanation. Windows (installed with Setup.exe only; a zip copy gets the download page): `launcher\update.ps1` waits for
the launcher to close, runs `Setup.exe /S /D=<install folder>` (per-user, no administrator prompt), checks the
installed version and starts UA Reforged again. Linux (the AppImage only; the tar.gz folder, a system without
`openssl` or an AppImage in a folder it may not write to gets the download page): the downloaded AppImage (ELF with
the AppImage magic) is copied next to the running one and renamed over it in one step, the old file kept as a hidden
`.<name>-<version>.update-backup` until the new one has started (put back if it does not confirm within 60 s); the
file keeps its name and place, so menu entries and Steam shortcuts still work. Any failure: a short notice, the download page, the current version
starts. Without `update` the first button is Download. Test-hook builds (`UA_TEST_HOOKS=ON`) also accept the test key
(`tests/launcher/update-key-test.txt`, as `update_key_test`); release builds refuse to build with it. Offline, a bad file, a missing field,
the same or an older version, or links.json not read within 2 s of that point: no dialog, the game starts. A start
with the game and the Reforge pack in place asks for `links.json?start` (the site does not count it as a setup).
Testing: `UA_LINKS_FILE=<file>` (a local links.json, no request), `UA_UPDATE_AUTO=update|download|later|skip`
(answers the dialog, opens no browser); tests `tests/launcher/update_notice_test.sh` (Mac, CI) and `update_notice_test.ps1`
(Windows PowerShell 5.1).

**Pack updates (desktop, from 0.8.6).** Players who already have the pack get a new pack version as a small
patch instead of the whole download. links.json may carry `pack_patches`, a list of steps
`{"from": "0.8.0", "to": "0.8.1", "name": "<zip>", "url": "<release host>/<zip>", "bytes": N, "sha256": "...",
"manifest": "<base64>", "sig": "<base64>"}`. The zip (`tools/make-pack-patch.py`) holds the changed files
(`files/<path>`) and `PATCH.tsv` (every top-level file of the new pack with size + SHA-256, every file in the zip).
The manifest (`UA Reforged pack patch 3`, `name`, `from`, `to`, `bytes`, `sha256`, `base_manifest`,
`target_manifest`; `tools/sign-pack-patch.sh`) is signed with the same update key as the one-click update. A step is
offered when the installed `MANIFEST.tsv` has the step's `base_manifest` (the label in `PACK-VERSION` is only corrected).
The live pack is never changed: the new version is built in `reforge-pack.next` (unchanged files hard-linked from the
live pack, copies where the disk has no hard links; changed files from the patch, each capped at its size), and the whole
new folder is checked: its `MANIFEST.tsv` must have the signed `target_manifest`, every file must have the size and
SHA-256 that `MANIFEST.tsv` (or `PATCH.tsv` for top-level files) gives, with no file more or less. Then two renames switch
folders (`reforge-pack` -> `.prev`, `.next` -> `reforge-pack`) with a flushed `reforge-pack.switch` marker before and
after. Recovery at start: no pack -> the checked `.next` or else `.prev` is put in place; leftovers are deleted. A file of
the installed pack that does not check out stops the update (that version is not offered again). Locks the system
releases on exit: `reforge-pack.use.lock` (shared, every launcher and its game) and `reforge-pack.update.lock` (one
launcher: repair, full install, link repair, updates); the switch needs the use lock exclusively. Pack updates are
fetched from their address only (no redirects, https only), never past their signed size, into a private copy that
everything is read from. Names must be portable (no part ending in a dot, no Windows device names, no two that differ
only in case). A bad `pack_patches` drops only that field; apps before 0.8.6 ignore it. New installs get the full pack.
Checking a whole 2.3 GB pack took 9 s for the whole step on an M4 Mac mini, 6.6 s on an M-series laptop and 13.6 s on a Windows PC.
Testing: `UA_PACKPATCH_AUTO=update|later|skip`, `UA_PACKPATCH_CRASH=download|copy|clone|apply|verify|marker|prev|switch|
switched|cleanup`; tests `tests/launcher/pack_patch_test.sh` (Mac, Linux; CI) and `pack_patch_test.ps1` (Windows
PowerShell 5.1, on the same fixtures: `pack_patch_test.sh --fixtures <dir>`).

The campaign map always shows the 1998 picture (the pack carries no campaign-map pictures).

## Graphics presets

*Options* offers **Look: 1998** (the 1998 renderer, unchanged) or **Look: Reforged** at **Quality** Low, Medium,
High or Ultra, with a first-launch benchmark that picks the quality. The choice is saved in
`SAVE/gfx.txt`. On Mac and Windows the benchmark runs once, on the first start with the
Reforge pack installed and no `SAVE/gfx.txt` yet: about 15 seconds of level 75 flown by a
fixed camera, sound off, measured at High; then the game opens with the preset that keeps
60 fps. A saved choice is never replaced. Esc (or closing the game) during the benchmark
saves nothing; it runs once more on the next start and then stops asking. `SAVE/gfx.bench`
tracks the attempts: if a benchmark never finishes (crash, hang), the next start skips it
and uses Medium. Saving any preset removes that file. `UA_GFX_DEFAULT=<preset>` sets the
default, `UA_GFX_BENCH=0` skips the benchmark.

## Model pack layout

The engine reads `hd-models/` in its working directory, or the folder named by
`UA_HDMODELS_DIR`:

```
hd-models/
  VP_<NAME>.obj / .mtl         one per visual prototype the pack replaces (plus VPf/VPw states)
  VP_<NAME>_albedo|normal|orm  PNG + DDS (BC1/BC5), authored far mips (_mip1.._mip5)
  fx/        fx.txt + procedural effect flipbooks and genesis (beam-in) shells
  trails/    trails.txt + trail sprites
  sky/<sky>/ sky.txt + sky_{1024,2048,4096}.dds (+ sky3d_* for 3D clouds), atmos.txt
```

A prototype with no files in the pack keeps its 1998 model. `UA_SKY_DIR` points at the sky
folder (the macOS app sets it for you).

## Optional AI commander tuning

Options > Game > Enemy commanders: **1998** (the default, the original commander, bit-identical to the
1998 game) or **SMARTER** (the newer "influence" commander with the built-in values: it prefers
fronts where it already outguns you and defends sectors under pressure; it changes where the
enemy sends its forces, not how many it has; campaign budgets are untouched). Saved in the
profile (`enemy_commander = 1998|smarter` in `user.txt`; older versions skip the line and play
1998). Applies from the next mission start (a new mission or a loaded game; saved games carry
no commander, so a game saved under one loads under the other).

Tinkerers: Options > Advanced graphics and display > Display and compatibility > **Edit tuning file** makes `ai-tuning.txt` in the game
folder (from the shipped `ai-tuning.example.txt`, else the built-in values with comments) and
opens it in the system text editor (else its folder, else a box shows the full path). The file
is read again at every mission start and wins over the switch (the row shows Custom (tuning
file); clicking it offers to rename the file to `ai-tuning.off.txt`, which Edit tuning file
brings back). `docs/ai-tuning.example.txt` documents every key. Broken values are skipped or put
back in range with a warning in the log. Multiplayer always plays the 1998 commander with the
built-in values on every machine, so both players see the same game (0.8.5 also applied a tuning file
there); the row is greyed in a network game.

## Frame rate and game speed (desktop, since 0.8.5)

The game speed no longer depends on the frame rate: the world advances 1084 game ticks per real second at any
frame rate, which is exactly the old speed at the 60 fps cap (the engine used to add one tick per frame, so it ran
about 8 % faster at 144 fps and 2x at 1000 fps). The frame cap therefore follows the screen: `gfx.maxfps = 60`
(the value in the game package's `NUCLEUS.INI`) or `-1` caps at the display's refresh rate, with vsync; any
other value is used as given; `0` is uncapped. The cap is paced on the performance counter (144 Hz = 144 fps) and
follows the window to another display. The engine never runs above 1000 fps. The Quest app keeps its own
display-clock timing.

Code from 1998 that did something once per frame does it per 60 fps frame of time instead (`src/frame_rate.h`):
steering keys, sticks, hats and the mouse ramp up and let go in the same real time; brakes and drift (UFOs, host
stations, the hand brake) stop in the same distance; AI host stations scan the map at the same pace; ground
scraping costs the same energy per second; aircraft bank for their turn rate. `tests/frame_rate_test.cpp` checks
each at 20 to 1000 fps against the 1998 code at 60 fps.

## Saves (since 0.8.6)

Every save (`SAVE/<profile>/user.txt`, mission saves `.sgm`, restart files `.rst`, won-mission files `.fin`, the
profile name in `ENV/user.def`) is built completely in memory (every section must succeed, or nothing is written) and
then put in place in one step: a temp file next to it, checked write, flush and sync, the old file's permissions, a
rename over it, and on Mac/Linux the folder synced (`SaveSafety::WriteSaveEx`). An empty save, a read-only file and any
create, write, sync or rename error remove the temp file and leave the old file exactly as it was; the log names the
step. There is no other way to write: a folder that refuses new files cannot be saved to. When a save fails, a notice
shows for 10 seconds at the top of the menu or mission (disk full / file in use / not writable) and the last good save
is kept. Quit saves the profile while the menu is still up: if that fails the menu stays with the notice, and Quit
again leaves without saving. The older-save marker (`sgisold.txt`) is removed only after the new mission save is on
disk; if it cannot be created after a win, the notice shows. Save As and Restart work as in 0.8.5 (each file written
in one step; Save As copies only real save files, never a leftover temp file).

The player state an aborted mission returns to is kept in memory (the old `settings.tmp` is still written when it
can be, but never read back), so a missing, stale or read-only `settings.tmp` cannot change a profile.

A won mission played again loads its finished map (`<level>.fin`) exactly as in 1998 and asks at once, on a page of
the in-mission menu (with the line "Replays don't change your campaign progress"): REPLAY FROM THE START or STAY ON
THE FINISHED MAP (Esc, B or Start also stay). While staying, the main page has a REPLAY FROM START row (confirmed like
RESTART). Staying is the 1998 game. Replaying from the start builds the level fresh (idea from DroidUA, GPLv2, commit
86f02fd) as a practice replay: when it ends, won, lost or left, campaign progress (tech upgrades, beam energy, score
and play time, contact flags, buddies) goes back to what it was before it started, the profile is not written by its
win, the won end state of the real win is kept, and it cannot be saved (`SaveSafety::EndRules`). `UA_REPLAY_WON=fresh`
always replays fresh (practice), `UA_REPLAY_WON=1998` is the 1998 behaviour without the question; the Quest and desktop
VR sessions keep the 1998 behaviour. Test aid: `UA_WON_CHOICE=<frames>,<replay|stay|menu>` answers the question; an autostart test run (`UA_AUTOSTART_LEVEL`) without it plays a won mission as 1998 (nobody is there to answer).

The mission time, the overall time (debriefing) and the play time in the save list are shown in real seconds: game
ticks / 1084, the fixed-rate clock's ticks per real second (`GameClock::DisplaySeconds`).

## Useful variables

| Variable | Effect |
|---|---|
| `UA_HDMODELS_DIR` | model pack folder (a missing folder turns HD models off) |
| `UA_SKY_DIR` | remastered sky folder |
| `UA_GFX_DEFAULT`, `UA_GFX_BENCH` | default preset, first-launch benchmark on/off |
| `UA_WINDOW_SIZE=WxH` | window size |
| `UA_MAXFPS` | frame cap for this run (0 = uncapped, at most 1000) |
| `UA_GAME_CLOCK=1998` | the old game clock: one extra game tick per frame, so the game runs faster the higher the frame rate (comparison only); the debriefing and the save list then also show the time the 1998 way (ticks / 1024 and / 1000) |
| `UA_REPLAY_WON=fresh` / `1998` | a won mission played again: always a fresh practice replay / exactly as in 1998 without the question (default: finished map + the replay question) |
| `UA_UBO_RING=0/1/2` | Windows/Linux uniform-buffer ring off / mapped / persistent (default 2 with ARB/EXT_buffer_storage, otherwise off; macOS default 0) |
| `UA_AUTOSTART_LEVEL=<n>` | jump straight into level n (testing) |
