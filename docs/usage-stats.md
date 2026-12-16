# Anonymous usage stats: what is sent, wire format v4

UA Reforged can send **anonymous usage stats**: a crash report if the game crashes, a short performance
summary after each mission, how missions end and how long they took to load, how long the app was open, which
kind of controls were used, a coarse description of the computer or headset, a few error codes, and a count of
how many people play, how far a new install got on its first days (title screen, first mission), whether a training
lesson was finished, and for games played together how hosting and joining went (fixed values only: never an invite
code, an address or a name). It is **off unless you
say yes**. The first start asks once; Options has the switch **"Send anonymous usage stats"** on the desktop
and in VR. Turning it off stops sending at once and deletes everything the app kept for it (the random
install number, the unsent queue, any crash file). Nothing done while it is off is ever sent: turning it on starts
counting from that moment (the session's time, levels, controls and look changes from zero; a mission or a co-op
game already under way is not reported at all), and turning it off resets those counts too.

This file is the exact contract between the apps and the site's endpoint. A field that is not listed here
is never sent; a body that breaks a rule here is refused by the server (`400`).

## What is never sent

No name, no account, no email, no IP address stored, no hardware IDs or serial numbers, no MAC address, no
device name, no user name, no file paths, no file names from your disk, no memory contents, no save games, no
chat or text you typed, no location, no advertising ID. A bug report's note is typed in the web browser on the
site's own form, never in the game, and never travels through this channel. Crash reports carry only program-module **base names**
(`UA_source`, `libSDL2-2.0.0.dylib`, `ntdll.dll`) and numeric offsets inside them, never a folder.

## Transport

| | |
|---|---|
| Endpoint | `POST https://uareforged.pages.dev/api/ping` (fixed in the apps; HTTPS only) |
| Headers | `Content-Type: application/json`, `User-Agent: UA-Reforged` (fixed, no OS or device in it) |
| Body | one JSON object, UTF-8, ASCII only in practice; **≤ 4096 bytes**, `crash` bodies **≤ 8192 bytes** |
| Answers | `204` accepted · `400` bad body (the app drops it, no retry) · anything else / no answer = try later |
| Client rules | background thread only; 3 s timeout per try; at most one retry right away; then the event waits in a local queue of **at most 20 events** (oldest dropped) and is sent on a later start; never blocks the game or a menu; silent on failure |

The server should store the fields below and the receive time, and nothing from the connection (no IP, no
headers beyond what it needs to answer).

## Common fields (every event)

| Field | Type | Rule |
|---|---|---|
| `v` | integer | `4` on a body that uses something new in v4 (the events `coop_host`, `coop_join`, `setup`, and `level_end` with `result` `done`), else `3`, so a server that only knows v3 keeps taking everything else. The server accepts `4` with every event and field below, `3` with the v3 ones only, and still `2` from older builds with the v2 events and fields only |
| `install` | string | 32 lowercase hex digits (`^[0-9a-f]{32}$`): 128 random bits from the OS's secure random source, made when stats are turned on, deleted when they are turned off (a new one each time they are turned on again). Never derived from the hardware. |
| `app` | string | `desktop` or `vr` |
| `platform` | string | `mac`, `windows`, `linux` or `quest` |
| `version` | string | app version, `^[0-9A-Za-z.+-]{1,32}$` (e.g. `0.8.1`, `0.9.1`) |
| `event` | string | `launch`, `level_start`, `level_end`, `perf`, `session_end`, `crash`, `error`, `bug_report`; v4: `setup`, `coop_host`, `coop_join` |

Key order in the apps' bodies is the order of the tables (common fields first); the server must not depend on
it. Unknown keys: `400`. Missing required keys: `400`.

### Shared value rules

| Field | Type | Rule |
|---|---|---|
| `preset` | string | `original`, `low`, `medium`, `high` or `ultra` (the Graphics preset; desktop: while the look switch, F10, shows the other look, that look). VR: New Look = `high`, Original look = `original`. Desktop with no preset chosen yet: `high` when the Reforge pack is installed (the first start's benchmark runs at High), else `original`. |
| `level` | integer | `0`–`9999` (the game's level number) |
| `input` | string | `keyboard_mouse`, `controller`, `mixed` or `vr_controllers`: what was actually pressed during that mission or session. Desktop: key presses, mouse clicks and wheel turns are counted against controller button presses and stick pushes; both kinds with the smaller one at least a tenth of the larger = `mixed`, else the larger one. Quest: always `vr_controllers`. Absent when nothing was pressed. |

## `launch`: once per app start

| Field | Type | Req. | Rule |
|---|---|---|---|
| `preset` | string | yes | see above |
| `os` | string | yes | `^[0-9A-Za-z .()_+-]{1,40}$`; name + version only, e.g. `macOS 15.2`, `Windows 11 23H2`, `Windows 10 22H2`, `Ubuntu 24.04` (Linux: the distribution name + version from os-release), `Quest OS 74` (`Quest OS (Android 14)` when the Horizon OS version can't be read) |
| `gpu` | string | yes | `^[0-9A-Za-z .()_+-]{1,64}$`; the graphics driver's renderer name, coarse: anything after the first `/` cut, `(TM)` / `(R)` removed, spaces collapsed; e.g. `Apple M2`, `NVIDIA GeForce RTX 3070`, `Adreno 740`; `unknown` when none |
| `ram_gb` | integer | no | memory, rounded down to one of `2`, `4`, `8`, `16`, `32`, `64` (`64` = 64 GB or more; under 4 GB = `2`); absent when the system doesn't say |
| `cpu_cores` | integer | no | logical processor cores, rounded down to one of `1`, `2`, `4`, `6`, `8`, `12`, `16`, `24`, `32` (`32` = 32 or more) |
| `refresh_hz` | integer | no | the display's refresh rate in whole Hz, `1`–`500` (Quest: the headset's display rate at start); absent when unknown |
| `display` | string | no | desktop only: the main display's size as a bucket of its height in the system's display mode (macOS: points, not Retina pixels): `sd` (< 720), `720p` (720–1079), `1080p` (1080–1439), `1440p` (1440–2159), `4k` (2160–2879), `5k+` (2880 and up) |

```json
{"v":3,"install":"3f9c2a7d0b5e4c18a6d2f0e9b7c41a55","app":"desktop","platform":"mac","version":"0.8.1","event":"launch","preset":"high","os":"macOS 15.2","gpu":"Apple M2","ram_gb":16,"cpu_cores":8,"refresh_hz":60,"display":"1080p"}
```

## `level_start`: when a mission starts (new, restarted, loaded or network)

Sent at the mission's first playable frame (v3; v2 sent it when the level had loaded).

| Field | Type | Req. | Rule |
|---|---|---|---|
| `preset` | string | yes | |
| `level` | integer | yes | 0–9999 |
| `load_ms` | integer | no | loading time in milliseconds, `0`–`600000`: from the moment the mission was asked for (Play, Load, Restart, joining a network game) to its first playable frame |

```json
{"v":3,"install":"3f9c2a7d0b5e4c18a6d2f0e9b7c41a55","app":"vr","platform":"quest","version":"0.9.1","event":"level_start","preset":"high","level":7,"load_ms":4210}
```

## `level_end`: how a mission ended

Sent when a mission ends; when the app is closed during a mission it is kept for the next start (`quit`).

| Field | Type | Req. | Rule |
|---|---|---|---|
| `preset` | string | yes | at the end of the mission |
| `level` | integer | yes | 0–9999 |
| `result` | string | yes | `won` (the host station went through the gate), `lost` (the host station was destroyed), `quit` (Exit Mission, or the app was closed during the mission), `restart` (Restart, or a saved game was loaded during the mission), v4: `done` (see below) |
| `duration_s` | integer | yes | seconds from the first playable frame to the end, pauses included, `0`–`86400` (capped) |
| `input` | string | no | see the shared rules: what was pressed during this mission |
| `vr_table_s` | integer | Quest only | seconds the war table (the miniature command view) was open, `0`–`86400` |
| `vr_unit_s` | integer | Quest only | seconds spent inside a unit other than the host station (first person), `0`–`86400` |
| `vr_jumps` | integer | Quest only | how many times the player jumped into a unit (a different unit from the one before, the host station not counted), `0`–`100000` |

```json
{"v":3,"install":"3f9c2a7d0b5e4c18a6d2f0e9b7c41a55","app":"desktop","platform":"windows","version":"0.8.1","event":"level_end","preset":"medium","level":7,"result":"won","duration_s":911,"input":"controller"}
```

```json
{"v":3,"install":"3f9c2a7d0b5e4c18a6d2f0e9b7c41a55","app":"vr","platform":"quest","version":"0.9.1","event":"level_end","preset":"high","level":1,"result":"lost","duration_s":640,"input":"vr_controllers","vr_table_s":402,"vr_unit_s":198,"vr_jumps":6}
```

**`done` (v4): a training lesson finished.** Training Mission 1 and 2 (levels `25` and `26`) can never be won: their
lesson ends (every enemy Host Station destroyed) and then asks the player to leave. A single-player run of one of them
that would end as `quit` is sent as `done` when the lesson asked to leave (`res/lessons.lua`, `World.ExitTutorialWindow`)
or, when the mission was left from the game (not by closing the app), no enemy Host Station was left (the rule the
title card uses for "Training Mission 1 finished"). Both lessons end the same way, so level 26 uses the same rule.
Nothing else changes: `restart` and `lost` stay as they are, and every other level is never `done`. A body with `done`
says `"v":4`.

```json
{"v":4,"install":"3f9c2a7d0b5e4c18a6d2f0e9b7c41a55","app":"desktop","platform":"windows","version":"0.9.3","event":"level_end","preset":"high","level":25,"result":"done","duration_s":512,"input":"keyboard_mouse"}
```

## `perf`: when a mission ends or the game is quit during one

Measured over the mission's played frames (a frame = one pass of the game loop while the mission runs).

| Field | Type | Req. | Rule |
|---|---|---|---|
| `preset` | string | yes | at the end of the mission |
| `level` | integer | yes | 0–9999 |
| `res` | string | yes | render resolution `WxH`, `^[1-9][0-9]{1,4}x[1-9][0-9]{1,4}$` (desktop: the game's drawing size; Quest: one eye's image) |
| `fps_avg` | number | yes | frames ÷ seconds, 0–1000, one decimal |
| `fps_p1low` | number | yes | "1 % low": 1000 ÷ the 99th-percentile frame time in ms, 0–1000, one decimal |
| `frame_ms_p95` | number | yes | 95th-percentile frame time in ms, 0–10000, one decimal (0.25 ms resolution up to 250 ms) |
| `duration_s` | integer | yes | played seconds, 0–86400 (capped) |
| `hitches` | integer | yes | frames that took over 100 ms, 0–1000000 |
| `vr_hz` | integer | Quest only | the headset's display rate during the mission, 0–240 |

Missions shorter than 5 seconds or 30 frames send no `perf`.

```json
{"v":3,"install":"3f9c2a7d0b5e4c18a6d2f0e9b7c41a55","app":"desktop","platform":"windows","version":"0.8.1","event":"perf","preset":"medium","level":7,"res":"1920x1080","fps_avg":118.4,"fps_p1low":61.2,"frame_ms_p95":11.3,"duration_s":842,"hitches":3}
```

```json
{"v":3,"install":"3f9c2a7d0b5e4c18a6d2f0e9b7c41a55","app":"vr","platform":"quest","version":"0.9.1","event":"perf","preset":"high","level":1,"res":"1680x1760","fps_avg":89.6,"fps_p1low":71.4,"frame_ms_p95":11.5,"duration_s":604,"hitches":0,"vr_hz":90}
```

## `session_end`: how long the app was open

Sent when the app is closed normally (kept in the queue if it can't be sent in time). While the app runs, a small
local file (`usage-stats-session.txt`, the fields below) is updated once a minute; if the app is killed or crashes,
the next start sends it with `ended` = `killed` or `crash`. Day-1 / day-7 return rates are worked out by the site
from the days the same install sent a `launch`; the app sends nothing extra for that.

| Field | Type | Req. | Rule |
|---|---|---|---|
| `preset` | string | yes | at the end |
| `minutes` | integer | yes | minutes the app was open, menus included, `0`–`100000` (rounded down) |
| `levels` | integer | yes | missions started in that session, `0`–`10000` |
| `ended` | string | yes | `quit` (closed normally), `killed` (closed by the system or force-quit; counted to the last minute), `crash` |
| `input` | string | no | see the shared rules: what was pressed during the whole session |
| `look_switches` | integer | yes | how many times the player switched between the New Look and the Original look, `0`–`1000` (desktop: Graphics preset Original ⇄ any other, and the in-mission look switch F10 / Esc menu > LOOK, not the two internal switches of a compare screenshot; Quest: Settings > LOOK) |
| `preset_changes` | integer | yes | how many times the Graphics preset changed, `0`–`1000` (look switches included, the F10 look switch too) |

```json
{"v":3,"install":"3f9c2a7d0b5e4c18a6d2f0e9b7c41a55","app":"desktop","platform":"mac","version":"0.8.1","event":"session_end","preset":"high","minutes":47,"levels":3,"ended":"quit","input":"keyboard_mouse","look_switches":2,"preset_changes":3}
```

## `crash`: on the next start after a crash

A crash handler (POSIX signals on macOS / Quest, a structured-exception filter on Windows) writes a small local
file (`usage-stats-crash.txt`) only while stats are on, then hands the crash on to the system (macOS crash
reporter, Windows Error Reporting, Android tombstones keep working). On the next start the file is sent and
deleted once the server accepted it (or moved into the queue); with stats off it is deleted unsent.

| Field | Type | Req. | Rule |
|---|---|---|---|
| `preset` | string | yes | at the time of the crash |
| `level` | integer | no | the mission running at the time (absent: in the menus) |
| `build` | string | yes | build identifier, `^[0-9A-Za-z._-]{1,40}$` (the source commit of the build, `dev` for local builds) |
| `signal` | string | yes | `^[A-Z0-9_]{1,24}$`: `SIGSEGV`, `SIGBUS`, `SIGILL`, `SIGFPE`, `SIGABRT`, `SIGTRAP`, or on Windows `EXC_` + the 8-digit hex exception code (`EXC_C0000005`) |
| `module` | string | yes | base name of the module with the faulting address, `^[0-9A-Za-z._+-]{1,64}$`, `unknown` when none |
| `offset` | string | yes | faulting address minus that module's load address, `^0x[0-9a-f]{1,16}$` |
| `frames` | array of strings | yes | 0–32 return addresses, innermost first, each `module+0xoffset` with the module rule above (`^[0-9A-Za-z._+-]{1,64}\+0x[0-9a-f]{1,16}$`) |
| `minutes` | integer | yes | minutes played in that session before the crash, 0–100000 |

```json
{"v":3,"install":"3f9c2a7d0b5e4c18a6d2f0e9b7c41a55","app":"desktop","platform":"mac","version":"0.8.1","event":"crash","preset":"high","level":12,"build":"0b8d9f6345e4","signal":"SIGSEGV","module":"UA_source","offset":"0x1a2f40","frames":["UA_source+0x1a2f40","UA_source+0x1a3b18","UA_source+0x9c204","libdyld.dylib+0x3f10"],"minutes":23}
```

Offsets are turned back into function names offline with `tools/symbolicate-crash.py` and the build's own
symbol files (kept with the release builds, never shipped).

## `error`: a non-fatal problem that matters

A short code from this fixed list, plus an optional number. No free text.

| Field | Type | Req. | Rule |
|---|---|---|---|
| `code` | string | yes | one of the codes below |
| `detail` | integer | no | 0–1000000000, meaning per code |
| `preset` | string | no | when the game was running |
| `level` | integer | no | when a mission was involved |

| `code` | Where | `detail` |
|---|---|---|
| `pack_download_failed` | Reforge pack download (desktop launcher, Quest start screen) | curl exit code (desktop) or HTTP status when known |
| `pack_checksum_mismatch` | a pack part's SHA-256 didn't match | part number (1-based) |
| `game_download_failed` | "Get the game" download | curl exit code or HTTP status when known |
| `game_folder_invalid` | the chosen / copied game folder has no usable DATA + LEVELS | — |
| `links_json_invalid` | the site's links.json was refused (bad type / host) | — |
| `level_load_failed` | the engine couldn't set up a level | — (`level` set) |
| `material_map_missing` | "material map not loaded" during a level load | how many |
| `shader_load_failed` | a shader failed to compile or link | how many |
| `audio_device_failed` | no audio output device could be opened | — |
| `vr_session_lost` | Quest: the OpenXR session was lost (not a normal exit) | — |

Launcher-side errors (desktop) are kept in the local queue and sent by the game on that start or the next one.
Each code is sent at most once per app start.

```json
{"v":3,"install":"3f9c2a7d0b5e4c18a6d2f0e9b7c41a55","app":"desktop","platform":"windows","version":"0.8.1","event":"error","code":"pack_checksum_mismatch","detail":2}
```

```json
{"v":3,"install":"3f9c2a7d0b5e4c18a6d2f0e9b7c41a55","app":"desktop","platform":"mac","version":"0.8.1","event":"error","code":"material_map_missing","detail":3,"preset":"high","level":5}
```

## `bug_report`: the player chose "Report a bug"

**Report a bug** on the Quest (the pause menu) opens the site's feedback form in the web browser at
`https://uareforged.pages.dev/contribute/?ref=<ref>#feedback`, where the player types the note. On the desktop the
browser route stays only where the in-game report box cannot open (VR); there it works as described here. The in-game
report box ([report-box.md](report-box.md)) is separate from the usage stats: it sends no `bug_report` event, shares no
reference with them, and its "Open the web form" button opens the form with no reference at all. `<ref>` is a new short random reference for each report (8 characters from
`abcdefghjkmnpqrstuvwxyz23456789`; not the install number and not derived from it). The form sends the reference
with the note so the two can be matched. **With stats on**, the game also sends this event with the same
reference and what it knows about this session; **with stats off, only the browser opens and nothing is sent.**
At most 5 per app start.

| Field | Type | Req. | Rule |
|---|---|---|---|
| `ref` | string | yes | `^[a-z0-9]{8}$` (the app uses the 31 characters above) |
| `preset` | string | yes | now |
| `level` | integer | no | the mission running now, else the last one played in this session |
| `minutes` | integer | yes | minutes the app has been open, `0`–`100000` |
| `input` | string | no | see the shared rules (this session so far) |
| `errors` | array of strings | no | the error codes sent in this session, 0–10 entries, each one from the fixed list |
| `crash_signal` | string | no | the last crash (the one reported at this start): `signal` rule of `crash` |
| `crash_frames` | array of strings | no | its first 1–5 frames (`frames` rule of `crash`; the site's crash signature is made from these) |
| `fps_avg` | number | no | the last performance summary of this session, rule of `perf` |
| `fps_p1low` | number | no | the same summary's 1 % low, rule of `perf` |

```json
{"v":3,"install":"3f9c2a7d0b5e4c18a6d2f0e9b7c41a55","app":"desktop","platform":"mac","version":"0.8.1","event":"bug_report","ref":"k7m2q9xa","preset":"high","level":7,"minutes":32,"input":"keyboard_mouse","errors":["shader_load_failed"],"crash_signal":"SIGSEGV","crash_frames":["UA_source+0x1a2f40","UA_source+0x1a3b18"],"fps_avg":58.2,"fps_p1low":31.0}
```

## `setup` (v4): how far a new install got

Each stage at most **once per install**, when it is first reached: three bodies per install at the very most. Only an
install whose number was made by the **first-start answer** (the launcher's question on the desktop, the start screen
on the Quest) follows its setup; a number from before v4 (an existing player) or one made by turning stats on in
Options sends no `setup`. The furthest stage sent is kept as `setup = <stage>` in `usage-stats.txt` (with the
install number; it goes when stats are turned off). A later stage reached first (an app killed before the title)
covers the earlier ones: a stage is sent only when it is further than the one kept.

| Field | Type | Req. | Rule |
|---|---|---|---|
| `stage` | string | yes | `title` (the title screen was reached), `mission_started` (a mission's first playable frame; not the first start's graphics benchmark), `mission_ended` (a mission that reached a playable frame ended, any result) |

The earlier stages of a first start can **never** be seen, because they happen before the question is answered: on
the desktop the launchers ask after "Set up UA Reforged" (the game files and the Reforge pack, or the choice to skip
it); on the Quest the start screen asks after the downloads. Nothing is ever counted, kept or sent before the answer,
so "game files ready" and "Reforge pack ready or skipped" have no value here; everyone who answers has passed them.

```json
{"v":4,"install":"3f9c2a7d0b5e4c18a6d2f0e9b7c41a55","app":"vr","platform":"quest","version":"0.9.3","event":"setup","stage":"mission_started"}
```

## `coop_host` (v4): one hosted co-op session

Sent once per hosted session, when it ends: the host leaves the lobby or the session (back to the menu), or the app
closes (then it waits in the queue for the next start). A session runs from **Invite a friend** / the host page's
start to that end, over every shared mission in between. Only fixed values: no invite code, no address, no callsign,
nothing about a guest, and no time other than the bucket below.

| Field | Type | Req. | Rule |
|---|---|---|---|
| `reach` | string | no | who can come in, as the lobby's line under the player list worked it out (its last settled value): `direct` (the router forwards the game's port and its address is public), `reply` (friends outside need one reply message), `blocked` (may not get in), `off` (the player turned both outside options off), `home_only` (no internet seen: no STUN server answered and the router forwarded nothing). Absent when the automatic set-up never finished |
| `invite_copied` | string | yes | `yes` / `no`: the invite (the message or the code) was copied |
| `guest_joined` | string | yes | `yes` / `no`: a guest sat in the lobby (its data checked) |
| `first_guest` | string | yes | from the first copy to the first guest in the lobby: `<1m`, `1-3m`, `3-10m`, `>10m`; `none` when there was no copy, no guest, or the guest came before any copy |
| `mission_started` | string | yes | `yes` / `no`: a shared mission (two players or more) started |
| `second_mission` | string | yes | `yes` / `no`: a second shared mission started in the same session |
| `max_players` | integer | no | `2`, `3` or `4`: the most players at a shared mission's start (absent without one) |

```json
{"v":4,"install":"3f9c2a7d0b5e4c18a6d2f0e9b7c41a55","app":"desktop","platform":"mac","version":"0.9.3","event":"coop_host","reach":"reply","invite_copied":"yes","guest_joined":"yes","first_guest":"1-3m","mission_started":"yes","second_mission":"no","max_players":2}
```

## `coop_join` (v4): one join the player started

Sent once per join attempt the player started on the join page (Connect / Enter), when it ends. A join the game makes
by itself (back into the host's next session after a mission) sends nothing.

| Field | Type | Req. | Rule |
|---|---|---|---|
| `route` | string | yes | `link` (a join link from the site started the game with the code, not edited since), `paste` (an invite pasted on the join page: the message, its link or a code), `typed` (a code typed, or edited after a paste), `address` (Network page: Join with Address), `home_list` (a game chosen in Join a friend's list "Games on your home network") |
| `outcome` | string | yes | as the status line tells it: `joined` (in the host's lobby), `no_answer` (nothing came back), `stale_invite` (the invite is from an earlier session), `full`, `started` (the mission had started), `version` (another version or build), `bad_code` (the code was refused before any connect: a typo, a newer kind, no usable address, another port), `cancelled` (the player stopped it, or the app closed), `other` (anything else: another kind of session, a data mismatch, nothing could be sent) |

```json
{"v":4,"install":"3f9c2a7d0b5e4c18a6d2f0e9b7c41a55","app":"desktop","platform":"windows","version":"0.9.3","event":"coop_join","route":"paste","outcome":"joined"}
```

## Files on the player's device

All in the app's own settings folder (macOS `~/Library/Application Support/UA Reforged/`, Windows
`%LOCALAPPDATA%\UA Reforged\`, Quest: the app's private storage):

| File | Holds | Removed |
|---|---|---|
| `usage-stats.txt` | the answer (`yes` / `no`) and, while on, the install number and (v4, a new install only) the furthest `setup` stage sent | the install number and the stage when stats are turned off |
| `usage-stats-queue.txt` | up to 20 events that could not be sent yet (the fields above, never more) | when sent, and all of it when stats are turned off |
| `usage-stats-crash.txt` | the last crash (fields of `crash`) | after sending, or at start when stats are off |
| `usage-stats-session.txt` | this session so far (fields of `session_end`), rewritten once a minute | when the app closes normally, at the next start after it was sent or queued, and when stats are turned off |

Nothing about a request is logged to disk. `UA_STATS_DEBUG=1` prints one line per request (event and result,
never the install number) to the game's console output, for troubleshooting.

## What the site keeps

The site's own privacy page is the authority: <https://uareforged.pages.dev/privacy/#usage-stats>. In short: the
day and the country (from Cloudflare) are noted with each message; the IP address and the user agent are never
stored; the install number is kept only as a salted SHA-256 hash; crash reports, performance summaries, mission
results, loading times, session summaries and error codes are kept as totals (one example report per crash type);
bug reports are kept one per reference without the install number; the v4 setup stages, training lessons finished,
hosting and joining results are kept as daily totals only; usage counts (app and mission starts) are
deleted after 400 days, mission results, loading times, session summaries and bug reports after 90 days, the v4 daily totals after 90 days.

## Libraries

No new dependency. HTTPS goes through what the platform already has: NSURLSession (Foundation, macOS),
WinHTTP (Windows), `java.net.HttpURLConnection` (Quest, through JNI, as the start screens' downloads already do),
curl as a child process (Linux: the system's, else the copy in the package; no cookies, no config files).
Random bytes: `getentropy` (macOS), `BCryptGenRandom` (Windows), `arc4random_buf` (Android), `getrandom` (Linux).

## Version history

- **v4** (the releases after UA Reforged 0.8.7 / 0.9.2): `level_end` result `done` (Training Mission 1 / 2 finished); new events `setup`,
  `coop_host`, `coop_join`. Only bodies that use one of these say `"v":4`; the rest stay `"v":3`. A server without v4
  refuses those bodies with `400` (unknown event or value); the app drops them (no retry, not queued, nothing logged
  except the `UA_STATS_DEBUG` console line).
- **v3** (UA Reforged 0.8.1 / 0.9.1): first public version. Adds `level_end`, `session_end`, `bug_report`;
  `load_ms` on `level_start`; `ram_gb`, `cpu_cores`, `refresh_hz`, `display` on `launch`. `level_start` moves to the
  first playable frame.
- **v2**: launch / level_start / perf / crash / error; release candidates only. The server keeps accepting it.
- `v:1` was a launch / level-start count only and never shipped.
