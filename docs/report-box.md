# Send Feedback (the in-game report box)

Desktop only (macOS, Windows, Linux). VR and the Quest app keep "Report a bug" opening the site's form in the browser.

## How a player uses it

Choose **Send Feedback** from Multiplayer, Co-op Campaign or the mission results screen. In a busy co-op
lobby the action is also under **More options**. After a failed join, choose **Report this problem**. The
form suggests editable text with the game mode, joining method and a short reason. Only predefined menu
text can supply this suggestion. The game never copies an address, an invite, a player name or chat into
the draft. Version and platform appear in **What is sent**. **Save technical report** writes a local file.

Press **F12** on any menu screen or in a mission (or choose **Send Feedback (F12)** in the Paused menu, or **REPORT A
BUG (F12)** in Options). The menus always name the key the profile really has; the key can be changed in Input
Settings (**SEND FEEDBACK**). A box opens over the game:

1. Pick what it is: **Bug**, **Confusing** or **Idea**.
2. Write it in your own words, up to 2000 characters (any language; Enter starts a new line, Ctrl+V / Cmd+V pastes).
   **Name to credit (optional)**: one line, at most 40 characters as the board counts them. The line beside it says that
   the name is shown on the board ("Raised by ...") only if we keep it when we approve the report, that leaving it empty
   sends the report without a name, and that it is remembered for this profile until you clear it (empty the field; if
   the file cannot be removed the box says so). If the board ever refuses the name, the box says so in plain words
   ("The board did not accept the name to credit: shorten or clear it, then press TRY AGAIN. Your report is kept."), the
   report and its words stay, and the name field is selected.
3. **Include a screenshot** is ticked where the screen can be pictured safely (a single-player mission, the title
   screen): the picture is the game as it was when you opened the box, never the box itself, and the small preview is
   made from exactly the picture that will be sent. Elsewhere the box says "No screenshot on this screen: it may show
   personal details." and none is taken.
4. Read **What is sent, and nothing else**.
5. Press **SEND** (or Ctrl+Enter / Cmd+Enter). **CANCEL**, Esc or a controller's B / Back closes the box, at any time,
   also while sending: a request already on its way is stopped and never sent again ("Cancelled. If the report was
   already on its way, it may have arrived."); before Send, nothing is sent at all.

The box says **Sent. Thank you.** with a reference, or why it was not sent; your words stay until you send or cancel.
**YOUR REPORTS** (in the box before sending, and after sending) lists the reports this profile sent and what became of
them (below).
**OPEN THE WEB FORM** copies your words and opens the site's form (no reference of any kind in the address).
Single player: the mission waits while the box is open. Multiplayer: the battle goes on (no screenshot there).
Screenshots are only seen by us and are never shown on the board.

## Your reports

**YOUR REPORTS** shows, per profile, the reports sent from the box (the newest 30): the date, the kind, the first words
and the last status the board gave, in plain words:

| Status | When |
|---|---|
| Received | the board has it; not on the board (yet). Unread reports are kept 30 days |
| On the board as #12: new / looking into it / planned / not planned | it became public ticket 12 (also when it was joined to an existing ticket, or that ticket was merged into another: the board then names the ticket it is on now) |
| Fixed in 0.8.7 | the ticket is fixed, in that version |
| Not on the board | it was taken off the board, or it was never put on it and is older than the 30 days the board keeps unread reports |

For a report on the board the selected row's details show the ticket's address, and **OPEN ON THE BOARD** opens it in the
browser (the same way OPEN THE WEB FORM does; a merged ticket's old address forwards to the one it was merged into).
Up / Down, Page Up / Page Down, the mouse wheel or a click selects a report; **PREVIOUS** / **NEXT** turn the page;
Esc, a controller's B or **BACK** goes back to the box (your words are still there). **FORGET THIS LIST** asks once
("FORGET ALL n?") and then deletes the list file; the reports stay on the board as they are.

**When the board is asked.** Only when the player opens the list or presses **REFRESH**: never in the background, never at
start-up, never while the list is closed. One request at a time, each report at most once per opening of the list: a
report counts as asked as soon as its request goes out, answered or not, and REFRESH is not active while a round is
running (it then asks only the reports not asked yet in this opening). Not asked: a report checked in the last minute (the
board's answer can lag up to 60 s) and a fixed or not-planned report checked in the last day. A report that is not on the
board is always asked again (the board does not tell an unread report from a refused or forgotten one); its age only
changes the words ("Not on the board" after 31 days). An answer that asks to wait (429, 503, 500 or another 5xx) stops the
round; the wait is the larger of the `Retry-After` header and the body's `retry_after`, at most a day, and 5 minutes (10
for 429) only when neither is given. In the running game it is timed by the monotonic clock (changing the computer's
clock cannot shorten or lengthen it); it is also kept in the list file for the next start, where a stored wait more than a
day away is cut to a day. No answer, a timeout, a redirect (never followed) or something that is not the board's answer
stops the round too, and nothing is asked for the next 30 seconds. An answer that came in is never lost: BACK, FORGET THIS
LIST or closing the box first record any wait already answered, then stop the round. Quitting the game stops a running
round and its curl child within about 50 ms (the game waits at most 300 ms). The list then shows the last known statuses
with the date each was last checked, and says why.

Each request: `GET https://uareforged.pages.dev/api/board/report/<ref>`, no body, no cookies, `User-Agent: UA-Reforged`,
`Accept-Language: en`. It carries the report's reference and nothing else. The reference is the only key to a report's
status: the game never writes it to its log (the log names a report by its position in the round only), and on Linux and
macOS the address goes to curl on its standard input, never on its command line (other users of the computer cannot see
it in the process list). The board does not log it either, but it is in the address, so the platform's request logs can
see it. macOS and Linux use the system's curl for these requests (it never repeats one by itself; macOS's NSURLSession
would send a GET again at once when a connection closes unanswered; macOS release builds always run `/usr/bin/curl`),
Windows uses WinHTTP like the sends (with `Accept-Language: en`), with the same rules: no redirect followed, at most 16 KB
of answer, 13 s at most, stopped at once by BACK or closing the game.

**What is kept on the computer** (in the profile's folder next to its saves, written the way the saves are: a new file is
written and then renamed over the old one, so a failed write leaves the old file as it was; a damaged file is read as far
as it can be and written clean the next time). Both files are readable by their owner only: on macOS and Linux they are
created with mode 0600 before any data goes in, also when an existing file is replaced (the other save files keep their
usual modes); on Windows they inherit the profile folder's permissions (the game sets none). Each is read in one bounded
binary read of at most 64 KB, whatever it holds; a file larger than that is treated as damaged (the list shows nothing from
it and says so, Save as does not copy it):

| File | Holds |
|---|---|
| `SAVE/<profile>/fbreports.txt` | per report (at most 30): the reference, the date sent, the kind, the first words of the text (at most 48 characters, so a short report is kept whole, with any name written in it), the last status the board gave (ticket number, its state, the fixed-in version) and when it was checked; the time before which the board asked not to be asked again. Never the screenshot or the name to credit |
| `SAVE/<profile>/fbname.txt` | the last name to credit, until the field is emptied (it is kept also when the box is cancelled) |

A profile deleted in the game takes both files with it. *Save as* a new profile copies both (the same player), only when
the new profile itself was saved. If the profile's folder cannot be written, the report is still sent and the box says
that it could not be put on the list.

## The key

Default **F12**: free in the 1998 key table (input.def binds F1, F2, F4–F8; F9 is the debug view, F10 / Shift+F10 the
look switch) and in the WASD layout; no system shortcut on Windows or Linux, none on macOS with fn. It is given only
where the profile being loaded binds neither Send Feedback nor F12 to anything else (`src/report_key.h`): a player's
own binding always wins, and the box is then simply unbound (the menus name no key). It is decided at every profile
load (nothing carries over from the profile loaded before). A profile saved by this version keeps its own choice,
including "unbound" (`input.hotkey[47] = nop`). Limit: 0.8.5 drops the `input.hotkey[47]` line when it saves a profile,
so after a 0.8.5 save the default rule decides again.

## What leaves the computer (for the privacy page)

A report only when the player presses SEND: one HTTPS POST to `https://uareforged.pages.dev/api/board/report`, whether
usage stats are on or off. No report is sent while the box is open, when it is cancelled before Send, or when it is never
opened. The only other requests are the status lookups of **YOUR REPORTS** (below), only while the player has that list
open (on opening it or on REFRESH). The box never touches the usage stats: no stats event is sent because of a report, and the report carries no
stats reference or install number (and the stats never carry the report's reference).

| Field | Value | Example |
|---|---|---|
| `v` | report format | `1` |
| `ref` | a reference made for this report from the operating system's secure random generator (16 characters); the same on every try of this report | `k3j9x2m4q8w7e5r1` |
| `type` | what the player picked | `bug`, `confusing`, `idea` |
| `text` | what the player wrote (trimmed; invisible control characters removed) | |
| `credit` | only when the player typed a name to credit: one line (spaces made one, trimmed), at most 40 by a safe upper bound of the board's count (below); shown publicly only if we keep it at approval | `Pilot7` |
| `app` | always `desktop` here | `desktop` |
| `version` | the game's version | `0.8.6` |
| `platform` | the operating system family only | `mac`, `windows`, `linux` |
| `look` | the look in use | `1998`, `reforged` |
| `quality` | the graphics quality in use | `original`, `low`, `medium`, `high`, `ultra` |
| `resolution` | the game's drawing size in pixels | `1920x1080` |
| `ui_scale` | the Interface size setting | `auto`, `1x`, `1.5x`, `2x`, `3x` |
| `mission` | the mission number, only when the box was opened in a mission | `7` |
| `screenshot` | only when ticked, and only on the screens below: a baseline JPEG of the game's own frame (never the desktop or other windows), at most 1920 px wide and 1 MiB, no metadata | |

The request itself (the same on every platform, measured on macOS): `Content-Type: application/json`,
`Content-Length`, `User-Agent: UA-Reforged`, `Accept-Language: en`, plus the transport's generic `Host`, `Accept`,
`Accept-Encoding` and `Connection`. No cookies, no stored credentials. Like any web request it shows the server the
connection's address; the board does not store it.

**The name's limit.** The board counts UTF-16 units after Unicode NFC. The game has no Unicode tables, so it counts an
upper bound: NFC is canonical decomposition (NFD) followed by composition, composition never makes a string longer, so the
board's count is at most the sum of each character's NFD length. Each character counts the largest NFD length in its
class (checked for every code point against the Unicode 17 tables): 1 for ASCII and CJK ideographs U+4E00–U+9FFF, 2 for
Cyrillic and kana, 4 for other BMP characters, 6 above U+FFFF. Typing and pasting stop at 40 by this count, so a name the
game accepts is never over 40 on the board; some names that would have fitted are refused (for example 39 letters and
U+FA6C, which NFC makes 41, is refused; ten Devanagari U+0958 fit where the board would take twenty).

Not sent: no player or profile name (only the name to credit, when the player types one), no file paths or folder names, no save games or settings files, no hardware
details, no language setting, no install number, no usage stats reference.

### Where a screenshot may be taken

| Screen | Screenshot | Why |
|---|---|---|
| Single-player mission (3D view and HUD, Paused menu row: taken after the menu closes) | yes (default on) | unit and mission messages only; the HUD never draws a player or profile name |
| Title screen with nothing over it | yes (default on) | game art and the version label only |
| Multiplayer mission | no | player names, chat |
| Multiplayer lobby, session / name / address pages | no | names, addresses, chat |
| Save/Load (profiles), profile names, Import saves (typed folder paths) | no | personal names and paths |
| Options, Display and compatibility, Advanced graphics | no | the graphics device's name |
| Input Settings, STICK AND THROTTLE, CONTROLLER BUTTONS | no | device names, text entry |
| Language list, Help, About, Cinema, briefing, debriefing | no | not needed; may show profile data |
| Any screen added later | no | the rule is a list of allowed screens (`ShotAllowed` in `src/report_box.cpp`) |

## Sending, answers, deadlines

Every platform sender (`src/usage_stats_platform.cpp`: Windows WinHTTP, Linux curl; `src/usage_stats_net_apple.mm`:
macOS NSURLSession): no redirect is followed (a 3xx is the answer; Windows sets the redirect policy NEVER and refuses
to send if that cannot be set), normal TLS certificate checks, a `Content-Length` (no chunked upload), at most 16 KB of
answer (more, or an answer cut short, is a failure), and a hard cap on the whole request of 13 seconds that also stops
within about 100 ms on Cancel or when the game closes (Windows: a watchdog closes the request handle; Linux: the curl
child's stdin is written without blocking inside the same deadline, and the child is killed). The game never waits for
the network: the request runs on its own thread.

A 200 / 201 counts as sent only with the board's receipt for this report (`"ok": true` and this `ref`). When the board
refuses the picture (413, or a 400 naming the screenshot) the report goes once more without it, same reference, and the
box says the screenshot could not be included. 400 / 411 / 415 are not sent again unchanged. 429, 503 (`closed`,
`offline`) and 500 wait for the board's `retry_after` (daily limits and "closed": until 00:00 UTC), at least 5 minutes
when none is given; a non-JSON page or no answer: 30 s; no connection: when the player asks. Every new try is the
player's own.

## Test aids (test-hook builds only)

Compiled only with `-DUA_TEST_HOOKS=ON` (absent from release builds: `strings` finds none of these names there):
`UA_REPORT_AT=<frame>[:menu|:options|:sdlkey]` (open the box), `UA_REPORT_SCRIPT` (drive it: type, text, paste, back,
shot, send, retry, web, cancel, close, esc, snap, quit; the name and the list: credit, focus, list, refresh, forget, open,
next, listback, sel, wheel, sym, click, hits), `UA_REPORT_DUMP=<file>` (the exact body and the "What is sent"
lines), `UA_BOARD_URL` (a local board: `http://127.0.0.1:<port>/…`, `http://localhost:<port>/…`, or a never-resolving
`https://<name>.invalid/…`), and `UA_MENU_AT=…,feedback` (the Paused-menu row). A release build always sends to the
board: a report only when the player presses Send, status lookups only from an open YOUR REPORTS list (and on macOS
always with `/usr/bin/curl`; `UA_CURL` is honoured by test-hook builds only).

Code: `src/report_box.cpp` (box, screenshot, request, the list view), `src/report_logic.cpp` (fields, limits, reference,
answers, the name to credit), `src/report_list.cpp` (the list file, status answers, what the player reads),
`src/report_key.h` (the key rule); tests `tests/report_logic_test.cpp`, `tests/report_list_test.cpp`,
`tests/report_sender_test.cpp`.
