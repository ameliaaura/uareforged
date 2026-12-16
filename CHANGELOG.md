# Changelog

What changed for players in each release. The format follows [Keep a Changelog](https://keepachangelog.com/);
versions follow [Semantic Versioning](https://semver.org/) loosely (0.x: anything may still change).
Desktop apps (macOS, Windows and Linux) and the Quest app have their own version numbers.

## [Unreleased]

## [0.9.3] - Desktop - 2026-12-16

### Added
- **Multiplayer invite codes.** Host a versus match with a private code or connect by IP, including a Tailscale address.
- **In-game feedback.** Report a problem or suggest an idea from a lobby or the results screen. Check Your reports for replies.
- **Lobby chat.** Read three lines at a time and scroll through earlier messages. The host’s Start mission button lights up when everyone is ready.
- **A campaign for up to four players.** Open **Co-op Campaign** and choose **Invite a friend** or
  **Join a friend**. Use the same build on every computer. The host chooses the mission. Each guest
  chooses **I'm ready** before the host starts the briefing.
- **Choose the name your friends see.** Select **Change** beside **Your co-op name** on the first
  co-op screen, type your name and choose **Done**. Each profile remembers its own name. You can
  change it on **Join a friend** without losing an invitation. Outlined boxes show where to type
  a code, an address, a chat message or a manual reply.
- **Short invitations on desktop.** When the invitation service is available, the host can send a link
  or share a six-character code. Guests choose **Connect** before the game looks up the invite. The two
  games exchange connection details automatically. Game traffic travels directly between the players.
  Send invites privately. Anyone with a valid code can use it.
- **Play again with the same host.** Choose **Copy a return link** to share a reusable invitation.
  Guests who join through it can choose **Save for next time** in the lobby. Next time, choose
  **Play again with** the saved name, then **Connect**. The host decides whether to let someone in
  on every visit. Accept only requests you expect. A link cannot tell you who is asking.
- **Control saved links.** Each profile can store up to four hosts on this device. Open
  **Join a friend → Network → Forget saved link** to remove one. Hosts can use
  **Network → Turn off my return link** to retire a link and replace the current invitation.
- **Games on your home network.** The host can turn on **Show to people on this network**.
  Nearby players can then select the game from a list. The host chooses **Let in** or **Refuse**.
  Network listing starts off.
- **Connection help.** The menu highlights the next action. If a short code cannot be used,
  the host can copy a long invite from **Network**. Send a manual reply only if the game asks for it.
  Connections can still fail if a router, firewall or network provider blocks direct game traffic.
- **Remove a player.** The host can remove a guest and stop their automatic rejoin. The guest can
  still come back with a working invitation.
- **Delete a co-op save.** Select the save and press Delete, Backspace or X on a controller.
  Confirm to remove just that co-op save. Single-player progress is separate.

### Changed
- With Modern controls, use W and S to tilt a helicopter and R and F to climb and descend.
- **Network games: safer to host over the internet.** Joining now takes one extra quick exchange with the host
  before a seat is given, and every packet from a joined player carries a private code only that player and the host
  know, so someone else cannot knock a player out or send moves in their name. A host also limits how many joins it
  takes from one address (up to four players from one home connection still work), ignores half-sent messages that
  never finish, and stops passing on oversized or flooding messages to the other players. Games of this version
  cannot join games of older versions and the other way round; both show *Cannot join: different version*.
- **Log files stay small.** Lines caused by bad or repeated network messages are printed only a few times, and the
  network log stops at 16 MB a session. The launcher keeps the engine log under 64 MB a launch (on Windows it stops
  writing at the limit; on macOS and Linux it stops writing at the limit and moves an oversized launcher log aside to
  `launcher.old.log`).

### Fixed
- **Versus lobby: two players can no longer end up with the same faction.** A player's faction change is applied only
  when the faction is on the map and nobody else holds it, and the faction it gives up is the one the lobby knows it
  had, so a late or odd message cannot free another player's faction.
- **Logs stay bounded on every platform.** The game's own log (`ypa_log.txt`) now has a size cap for each run as a
  whole, not only for its network lines. In the launchers' logs the line that says the cap was reached now fits inside
  the cap, appears once even when the game restarts itself, and nothing slips in after it. On macOS and Linux a
  `launcher.log` past half its cap is set aside at the next launch, so the game's start-up lines are always kept.
  Versus diagnostics about late or out-of-order messages are written for the first 20 and then one in 1000.
- **Network games: a host flooded with join packets stays calm.** Before a player has joined, the host now keeps only
  the packets a join is made of (and the receipt of a disconnect it asked for), each of a size a join can have, and
  answers everyone together at most a few hundred times a second. A flood from many addresses can no longer make it
  queue answers without end; a real friend whose answer was held simply gets one when their game asks again a second
  later.
- **Co-op: typing a code on a slow computer.** Typing an invite code, a reply code, an address or a callsign faster
  than the game draws its frames could lose characters (the game kept only 8 waiting and took one a frame). Every
  typed character now arrives, in order. A reply code pasted while "Internet without router setup" is Off turns it On
  for this session only and says so; before, it also saved On in the profile without telling you.
- **Co-op: hosting from a computer with several network addresses.** A host on a computer with more than one address
  (two on the home network, or the home network and a VPN tool) now answers each friend from the address that
  friend's game sent to. Before, an answer could leave from another of the computer's addresses, and the friend's game
  (or router) threw it away: the join ended with *No answer from the host*. Computers with one address behave as
  before.
- **Co-op: a friend on a slow connection stays in after the mission.** At the end of a mission the host waited about
  1 second for each friend's game to confirm the end before going on, and released a friend that had not confirmed it
  10 seconds later. The host now waits as long as that friend's connection needs (three of its measured round trips,
  at most 6 seconds in all), and keeps sending the end to a friend on a slow connection for up to 30 seconds before
  releasing the seat. Friends on a quick connection see no change.
- **Propeller planes no longer glow.** With the Reforge pack, the propeller blur of the Hetzel and the other
  propeller planes is a faint translucent disc like the helicopter rotors since 0.8.6, and Glow leaves it alone. The
  1998 look is unchanged. With Reforge pack 0.8.2 the propellers of the Hetzel, FLUG1, TFLUG and the Zeppelin
  also turn (a new blade-blur picture in the pack; the fixed blades show only while a plane waits).
- **Network games on a lossy connection.** Joining no longer stalls when one of the host's first replies is lost or
  arrives out of order, a message sent again after its receipt was lost is no longer applied twice (a unit could
  appear twice), and a large message whose pieces arrive out of order is no longer thrown away.
- **Co-op: hosting again after a crash keeps the router forwarding.** When the game ended without cleaning up (a
  crash, or the game was killed) and you host again within 15 minutes, the router row now says **Forwarded** instead
  of **Rule exists**: the game takes over the forwarding it set up earlier for this computer, keeps it renewed while
  you host and removes it when the session ends. Rules set up by hand or for another computer are still left alone.

## [0.8.9] - Desktop - 2026-12-07

0.8.9 fixes five faults in 0.8.7 and 0.8.8. Nothing else changes; the Quest app stays 0.9.2 and the Reforge pack
stays 0.8.1.

### Fixed
- **Saved games of "Assi's Way" (level 44) and "Sulog's Fine Thread" (level 54) load again** (reported by players).
  Since 0.8.7 every save of these two missions was refused with "A saved mission file is damaged": loading it,
  restarting the mission from the in-mission menu or switching the look with F10 took you back to the campaign map.
  The files were never damaged. Saves you made with 0.8.7 or 0.8.8 load in 0.8.9 as they are; keep them.
- **The game could crash a moment after Esc opened the in-mission menu at 640 x 480.** It happened when the
  interface has fewer than about 484 rows: the game at 640 x 480 (the 1998 resolution), or a large interface size on
  a smaller screen. The menu now always fits between the energy bar and the toolbar and stays on screen, also when you drag
  it by its title. At those sizes the controller page shows only the hint lines that fit.
- **A crash in the Squadron Manager when a squad was destroyed or merged while you were dragging it** (seen
  in a crash report). Windows stopped the game; on macOS and Linux the list was read past its end.
- **Linux: the Reforge pack update to 0.8.1 was refused on Ubuntu 22.04, Debian 12 and systems based on them**
  with "the new MANIFEST.tsv names a file twice or a file no system can hold", again at every start. Your pack and
  game were never touched. The launcher now checks the pack's file list in a way every awk understands, and the
  free-space check before a pack update adds up the pack's size correctly there too. If you installed `gawk` as
  the workaround, you can keep it or remove it.
- **Menus with side bars read memory that had already been freed.** With *Aspect* on AUTO on a screen wider than
  16:9 (for example 2560 x 1080 or 3440 x 1440), or with *Keep 4:3* or *Fill* chosen, the side bars of the menus
  were filled from the briefing's map after it had been freed, at every mission start, cancelled briefing and
  debriefing. Nothing went wrong in our tests, but it could have shown a wrong picture at the sides or crashed.
  The bars are now drawn only from a picture that is still there.

## [0.8.8] - Desktop - 2026-11-30

0.8.8 fixes one fault in 0.8.7. Nothing else changes; the Quest app stays 0.9.2.

### Fixed
- **macOS: missions at the screen's native resolution were never shown** (reported by a player). On a screen set to
  a scaled size (for example a 4K monitor that looks like 2560 x 1440, or a laptop screen set to *More Space* in the
  display settings), choosing the **(native)** entry of the resolution list and starting a mission left the briefing,
  or the last menu picture, on screen; only the mouse pointer moved while the mission ran unseen. The same could
  happen there with *High-DPI* on and the game resolution equal to the screen's own size, and, on any
  high-resolution screen, after choosing the native entry, in a mission played at another size before the next
  restart. The game now shows every frame in all these cases. Windows and Linux are not known to be affected; they
  get the same fix.

## [0.8.7] - Desktop - 2026-11-29

0.8.7 is the first desktop release since 0.8.5. 0.8.6 was never released on its own: everything listed under 0.8.6
below is in 0.8.7 too, so updating from 0.8.5 brings both. The Quest app stays 0.9.2.

### Added
- **Desktop: Settings in a mission.** The Paused menu (*Game Menu* in multiplayer) has a **Settings** row under
  *Controller Settings*. It opens a short page with **IN BACKGROUND**, **SCREEN SYNC** and **FRAME RATE LIMIT** (the
  same choices as in Options, below). Each click changes the value at once; Esc (or B on a controller) goes back to
  the menu.
- **Desktop: FRAME RATE LIMIT (Options > Advanced graphics and display > Display and compatibility).** *SCREEN* (the
  default: follows the screen's refresh rate, as before), *30*, *60*, *120* or *UNLIMITED*. Applies at once. A value
  set by hand in `NUCLEUS.INI` (`gfx.maxfps`) still works and shows as its number; the game never writes that file.
  Frames at a limit are now evenly spaced (at 30 fps every frame is about 33 ms, not a mix of short and long ones).
- **Desktop: SCREEN SYNC: ON / OFF (Display and compatibility).** On (the default) matches frames to the screen.
  Off can raise the frame rate on a fast screen (for example above 60 fps where sync held it at 60) but may show
  tearing. Applies at once, no restart.
- **Desktop: IN BACKGROUND (Display and compatibility).** What the game does while another window is in front or
  the game is minimised: *KEEP RUNNING* (the default, as before), *MUTE*, or *PAUSE AND MUTE* (single player only;
  a network game never pauses). The sound comes back at the level you had.
- **Desktop: MONITOR (Display and compatibility, only with two or more screens).** The screen the game opens on,
  shown by its name (on macOS the names the system gives the screens). Applies at the next start.
- **Desktop: Render scale (Options > Advanced graphics, last row).** 100 % (the default in every quality) / 85 % /
  75 % / 67 % / 50 %: draws the 3D world at fewer pixels and scales it up. Lower is softer; the HUD, map, windows,
  text and cursor stay sharp. It helps most at high resolutions and on slower graphics hardware; on a fast graphics
  card at 1080p it can be slightly slower. Applies from the next frame. Below 100 % the world is drawn without
  anti-aliasing (the interface keeps it).
- **Desktop: the screen's own size in the resolution list.** The entry equal to your screen's real pixel size is
  marked **(native)**. On a scaled desktop (a high-resolution Mac screen set to a scaled size, a 4K screen
  at 150 % on Windows) the list now goes up to the screen's real pixels with or without *High-DPI*, so the native size,
  2560 x 1440 and 3840 x 2160 are offered whenever the screen has them. Choosing the native entry offers a restart;
  from then on the game draws at exactly the screen's pixels. Picking any other size later turns it off again.
- **Desktop: controller presets (CONTROLLER BUTTONS, in Options > Input and in a mission).** Three new rows at the
  top: **CONTROLLER: 1998 / MODERN / CUSTOM** (MODERN: jump to the Host Station on B, add to squad on X, next squad
  leader / next unit on D-pad left / right, the map on D-pad up, the Squadron Manager on D-pad down; your own buttons
  show as CUSTOM and are kept aside when you switch away, also after a restart), **Aircraft nose: LEFT STICK /
  RIGHT STICK / BOTH STICKS** (with RIGHT STICK the left stick's up and down sets the speed) and **Tank right stick:
  TURN AND AIM / AIM ONLY / UP AND DOWN ONLY**. The page shows the controller's name, and Xbox pads show
  *Menu (Start)* and *View (Back)*. The in-mission page adds two short hint lines. Existing profiles keep the 1998
  buttons.
- **Desktop: Send Feedback: a name to credit and Your reports.** The box has an optional *Name to credit* line
  (shown on the board as "Raised by ..." only if we keep the report; remembered for that profile until you clear
  it). **YOUR REPORTS** lists what you sent from that profile (date, kind, first words, status such as *On the board
  as #12: planned* or *Fixed in 0.8.7*) and asks the board for the status only when you open it or press *Refresh*;
  *Forget this list* deletes it. The list is a file only you can read.

### Changed
- **Desktop: Interface size and the big map cost less above 1x.** At Interface size 1.5x, 2x, 3x, Auto and in TV mode,
  the big map and the in-mission windows (Squadron Manager, messages, Paused menu, tool bar, energy bar, build list)
  are only drawn again when something in them changes, as they already were at 1x (a big map at 1080p and 1.5x ran
  about a fifth faster in our test). The picture is the same.
- **Desktop: Options > Display and compatibility says where and when Interface size shows** (hover hint). Interface
  size and TV mode already apply without a restart.
- **Desktop: Reset to defaults on CONTROLLER BUTTONS** goes back to 1998 and keeps your own buttons aside (the
  CONTROLLER row brings them back). Cars steer with the right stick's left / right in every Tank right stick choice.
  A button held while a TV-mode menu closes, or while its action changes, acts only after you let go of it once.
- **Desktop: controller action names and button labels in every language** on the CONTROLLER BUTTONS page (they were
  English, or the 1998 key list's words, before).
- **Desktop: beginner tip cards and the F10 hint keep clear of message lines, the frame rate, tooltips and the
  saving-failed notice.** With no free place a card waits instead of covering them.
- **Windows: a copy unpacked from the zip** gets *Download* instead of *Update now* in the new-version notice, with a
  line saying that installing once with Setup gives one-click updates.
- **Windows: `engine.log` is current while the game runs** (it lagged up to 4 KB behind until the game ended).

### Fixed
- **The situation analyzer's advice** (inherited from the original code): *Beam to your strongest power station* was
  given while you already stood on it, *Conquer sectors to bump up efficiency* almost never came, and *Conquer and
  stabilize land* never did. All three now come when they should (reported by the community).
- **Multiplayer: a player who joined after the host pressed Start** stopped the game; the session now closes to new
  players when the game starts, as the original game did (a late join times out).
- **Language and save files with stray NUL bytes** no longer glue the next line on or read past the end; mission
  briefings of any length the game can draw load as before.
- **The Input page's intro** is no longer wrapped onto extra lines when it already fits.

## [0.8.6] - Desktop - not released on its own (included in 0.8.7)

### Added
- **Desktop: Look and Quality, two simple choices (Options).** *Look* is 1998 or Reforged: units, buildings, sky,
  icons, menus and cutscenes all switch together. *Quality* is Low, Medium, High or Ultra: only how much work the
  graphics card does; it never changes the look. Players whose saved setting was the Original preset open in the
  1998 look and keep it until they pick Reforged.
- **Desktop: choose your look at the first start.** A new player picks 1998 or Reforged once, before anything else.
  With Reforged a short benchmark follows (about 15 seconds, with a caption saying what it does; Esc skips it and
  nothing is saved) and sets the quality. With 1998 there is no benchmark. Players who already have saves are not
  asked.
- **Desktop: starts at your screen's own size.** A new player starts at the screen's own resolution instead of
  640 x 480, so icons, menus and units are sharp from the first mission. Players already at 640 x 480 are asked once
  on the title screen (*Use* the screen's size or *Keep* 640 x 480); nobody else's setting changes.
- **Desktop: "New to Urban Assault? Start here".** On a new player's first start (after the look choice and the
  benchmark) the title screen offers *START HERE*, which opens Training Mission 1, or *NO THANKS*.
- **Desktop: beginner tips.** In the three training missions and the first campaign missions, short cards explain
  the basics the moment they matter: the Host Station, creating a squad, jumping into a vehicle, the map, the
  Squadron Manager, energy, conquering sectors, and how to win: when the Transporter Gate opens (you hold its sector
  and all its key sectors), beam your Host Station into it. Each card shows once per profile, names your own keys and
  never pauses the game. *Options > Game*: **Beginner tips** (on for new players) and **Reset tips** (show them again).
- **Desktop: the Options page in two parts.** The main page has the choices most players need: Look and Quality,
  Display Resolution, Windowed Mode and TV mode, a **Sound** group (volumes, Music, Swap left/right sound) and a
  **Game** group (explosion effects, Enemy indicators, Wall signatures, **Show frame rate**, Beginner tips, Reset tips,
  Enemy commanders), then usage stats and *Report a bug (F12)*. **Advanced graphics and display** opens the
  **Advanced graphics** page (every graphics feature in plain words: Reforged units, HD textures, Lighting, Shadows,
  Glow, View distance, Fog edge, Sharp menus & icons, Cutscenes and more, with *Reset to quality defaults*), and from
  its top right the **Display and compatibility** page (graphics device, 16-bit textures, software cursor, horizon
  depth, draw the sky, fullscreen movies, Aspect, Interface size, High-DPI, Edit tuning file).
- **Desktop: Show frame rate (Options > Game).** Off by default; on, a mission shows its frame rate ("142 fps") in
  the top-right corner, kept clear of open windows and messages.
- **Desktop: Cutscenes: Match look / Sharper / 1998 (Advanced graphics).** *Match look* (the default) plays the
  restored HD videos in the Reforged look and the original ones in the 1998 look; *Sharper* always plays the HD
  videos, *1998* always the originals.
- **Desktop: Restart now.** When a change only takes effect after a restart (the look, some Advanced rows), the game
  offers *Restart now* and starts itself again. From a mission, the mission comes back where you left it, as if loaded
  from the campaign map, so winning it still shows the debriefing and the map. If the game keeps asking to restart,
  the launcher stops after a few times and says so; a crash is still reported as a crash.
- **Desktop: switch between the 1998 look and the Reforged look in a mission (F10)**, or from the Paused menu. The
  mission reloads from where you are in the other look (a few seconds), with the battle as it was: units, missiles in
  flight and buildings going up; your save slot, restart point and profile are untouched. It is a preview: *Keep This
  Look* (Paused menu) makes it your look, then *Restart now* finishes the switch and brings the mission back. Needs
  the Reforge pack; single player only. The first three missions in the Reforged look show a short hint with the key
  (the Paused menu can turn it off), and a one-time tip after your first win says which key switches the look.
- **Desktop: compare screenshot (Shift+F10, or Paused menu > Save Side-by-Side Screenshot)**: the same moment in
  both looks, side by side with a small "1998 | REFORGED" label, saved as `compare_0001.png` (then 0002, ...) in your
  Pictures folder under `UA Reforged` (or in the game's `ENV/SNAPS` if that is not possible); a short message shows
  the folder. The mission holds still while both pictures are taken.
- **Desktop: Cinema on the title screen**: watch the game's videos again: the intro, the training briefings, the
  first contact with each faction, and the victory and defeat endings once you have reached them.
- **Desktop: Send Feedback from inside the game.** Press **F12** on any screen (or choose *Send Feedback* in the
  Paused menu, or *Report a bug* in Options), pick Bug, Confusing or Idea, write it in your own words and press Send.
  A screenshot of the game as it was (without the box) is included unless you untick it, and the box lists exactly
  what is sent before you send it: no names, file paths or saves. Reports go to the site's open feedback board, where
  we read every one before anything is public; screenshots are only seen by us. Single-player missions wait while the
  box is open. If it cannot be sent, your words stay in the box: try again, or open the web form instead. F12 is only
  given where your profile does not use it already; the key can be changed in Input Settings (*SEND FEEDBACK*).
- **Desktop: WASD keys (Options > Input > KEYS).** The button shows which keys you use (*KEYS: 1998*, *MODERN (WASD)*
  or *CUSTOM*). One click (after a question) moves driving and flying to W A S D: W forward / faster, S back / slower, A
  and D turn, for tanks and aircraft alike. The gun goes up and down with R and F, brake is Ctrl, *Add vehicle to
  squad* moves from A to E and the *Squadron Manager* from S to Q; aircraft still lift and dip the nose with the arrow
  keys or the mouse. Only those keys change. If one of the new keys is already yours for something else, the game
  asks: *KEEP MINE* or *REPLACE*. *Reset Defaults* gives the factory keys of the layout you use (it asks which if your
  keys are your own mix). The keys are physical positions, the same on AZERTY or QWERTZ keyboards, and the key list
  and hints show the letters printed on your keyboard. Existing profiles keep their keys.
- **Desktop: new players choose their keys once.** On the first start, after the look choice (and its benchmark), the
  title screen asks *Which keys do you want to play with?*: **1998 KEYS** (the default; Enter and Esc too) or
  **MODERN (WASD)**. The box lists what the modern layout moves, with the keys of your own keyboard: W A S D drive and
  fly, and the Squadron Manager, Add vehicle, aircraft speed, gun height and brake keys, each with its old key. MODERN
  is exactly the WASD switch above; 1998 KEYS changes nothing. It is asked once per profile and can be changed any
  time under Input > KEYS. Only a profile with no progress anywhere and untouched factory keys is asked: returning
  players, imported saves and profiles with any key of their own never are, and keep their keys. `UA_KEYS_ASK=0` turns
  the question off.
- **Desktop: Shift adds to route (Options > Input, off by default).** In 1998 a new Shift-click on the map after letting
  go of Shift started a new route. With this option on, every Shift-click adds a stop at the end of the selected squad's route; the squad
  drives the stops in order and the route is drawn on the map. A route holds 32 points (the game says when it is
  full). Shift-clicking a squad that is attacking gives it a new route. A plain click still sends the squad straight
  to one place. Routes are kept in saved games as they always were.
- **Desktop: flight sticks, throttles and pedals.** Joysticks that are not game controllers now work, several at once
  (a HOTAS stick and throttle, pedals, a wheel), plugged in before or during the game. Nothing moves until you move
  it: idle devices, parked wheels and throttles never steer or drive on their own. Without setup the stick steers and
  pitches, a twist or pedals add to steering, a throttle lever sets an aircraft's speed where you leave it (its
  resting end = no thrust), the trigger fires and the hat aims; the throttle input you used last (lever or R1/L1) is
  in charge. The new **STICK AND THROTTLE** page (*Options > Input*) binds every axis and button by moving it, with
  invert, dead zone, response and "throttle lever" per axis, and shows conflicts. Bindings are kept per device. A
  stick set up in `joyconf.txt` or chosen in `sdlJoy.txt` keeps its 1998 behaviour until you change it on the page.
  VR and the Quest are unchanged.
- **Invert the mouse and the controller's steering.** Invert mouse up/down, invert mouse left/right and invert
  steering (controller), next to the vertical aim inverts on the Input page and the in-mission controller settings
  page. All off by default.
- **Desktop: Enemy commanders: 1998 or Smarter (Options > Game).** *1998* (the default) plays exactly as the
  original game. *Smarter* turns on the newer enemy commander: it changes where the enemy sends its forces (fronts
  where it already outnumbers you, sectors under pressure), not how many it has; campaign difficulty is untouched. It
  applies from the next mission you start or load, is saved with your settings, and is single player only:
  multiplayer always uses the 1998 commanders, so every player's game stays the same.
- **Desktop: Edit tuning file (Options > Advanced graphics and display > Display and compatibility).** For
  tinkerers: makes `ai-tuning.txt` in the game's folder from the example and opens it in your text editor (or its
  folder, or shows the full path). Changes apply at the next mission, no restart needed. While the file exists it
  decides, and Options shows *Custom (tuning file)*; clicking the switch then offers to rename the file to
  `ai-tuning.off.txt` (never deleted). A broken value no longer stops the game: it is skipped or put back in range,
  with a warning in the log.
- **Desktop: TV mode (Options, under Display Resolution: *TV MODE: ON*).** For playing on a TV from the sofa: the
  interface in a mission becomes as big as the 1998 layout allows (twice its pixel size on a 1080p TV, four times on
  4K; about a third bigger than the normal *Auto* size), the small energy numbers use the larger font, and the whole
  picture keeps a small margin from the screen edges, so a TV that cuts off its edges still shows everything. With a
  controller, the stick or D-pad moves the pointer in the menus and the Paused menu, A clicks and B goes back. Its
  honest limit: this is the biggest the 1998 layout allows, and on a big TV far away the text is still small; sit
  closer or turn down the TV's zoom / overscan. Off by default; the menus change at once, a mission at its next start.
- **Desktop: fit the game to your screen (Options > Advanced graphics and display > Display and compatibility).**
  *Aspect*: **Auto** (the default: missions fill the screen as before; on screens wider than 16:9 the menus keep their
  shape in the middle and the sides show a blurred, darkened copy of the menu picture instead of black bars),
  *Stretch*, *Keep 4:3* (the whole picture in a centred 4:3 frame) or *Fill* (missions use the screen's own shape, no
  stretching, so ultrawide works). *Interface size*: **Auto** or 1x / 1.5x / 2x / 3x, the size of the in-mission
  interface (HUD, map, squad manager) on your real screen, whatever resolution is chosen. On Mac and Linux
  *High-DPI* lets the game draw at a Retina or scaled display's real pixels (sharper, more work for the graphics
  chip); off by default, it applies at the next start.
- **More resolutions**: 16:10, ultrawide (2560x1080, 3440x1440, 3840x1600) and super-ultrawide (5120x1440,
  5120x2160) sizes and your display's own modes; with High-DPI on, the list goes up to the screen's real pixel size.
  The list follows the display the game is on. A resolution older versions don't have is saved so that going back
  to an older version still opens at a size it knows, in the same windowed or full-screen mode.
- **Desktop: View shape (Advanced graphics > Fog edge).** *Round (1998)*, the default in every preset: the view fades
  out with the true distance from you, as in the original game. *Wide*: the fade of earlier versions, which reached
  about 1.4 times farther at the sides of the screen. Applies at once.
- **Desktop: View distance MAX** (33 sectors), used by the Ultra quality; FAR stays 25.
- **Desktop: Import saves.** *Save/Load > IMPORT SAVES* brings your campaign profiles over from an old Urban Assault:
  the 1998 CD game, the Metropolis Dawn package, a repack, OpenUA, or an older UA Reforged data folder on another
  disk. Choose the folder (the game folder, its SAVE folder or one profile), see each profile with its play time,
  missions won and date, and import the ones you want. They come in as copies: your old folder is only read, a
  profile is never overwritten (a second *SDU7* becomes *SDU7 2*), and a damaged profile or save file is left out with
  a plain reason. The folder can also be typed, pasted or dropped on the window.
- **Desktop: one simple setup dialog.** The first start shows one dialog, *Get Urban Assault and play*: what it
  downloads (2.1 GB with the new look), about how long that takes and how much free disk space it needs. *Download
  and play* gets the game and the Reforge pack with one progress window and starts the game straight away. *I already
  have the game* uses your own copy.
- **Desktop: Help opens the How to play page.** Help on the title screen, in Options, F1 and the in-mission `?` open
  the How to play page on the UA Reforged site in your browser. If no browser can be opened, the game shows the
  address to type.
- **Desktop: small updates for the Reforge pack.** When a new version of the Reforge pack comes out, players who
  already have the pack are asked once at start-up and download only the files that changed (a few MB instead of
  1.6 GB). Each update is signed with the UA Reforged update key. The new pack is built next to the current one and
  every file is checked before it replaces the current pack in one step; if anything goes wrong (even a crash or a
  power cut), the current pack stays as it was. New players still get the whole current pack.

### Changed
- **Desktop: Interface size Auto keeps the HUD readable at high resolutions.** At resolutions taller than 800 pixels
  the map, energy bars and icon bar are enlarged (1.5x, 2x, 3x or 4x) to about the size they have at 1280 x 720,
  instead of shrinking with the resolution. Up to 1280 x 720 / 1366 x 768 nothing changes. *Interface size: 1X* gives
  one interface pixel per screen pixel (the old size).
- **Desktop: the Reforged title screen** shows the 1998 painting and the worn 1998 wordmark with eight even buttons
  (Cinema like the others) and easier-to-read captions. The 1998 look's title is unchanged.
- **Desktop: the in-mission menu is called Paused** (*Game Menu* in multiplayer), with *Continue* first, the look rows
  written as actions, *Send Feedback* and *Controller Settings*. The title screen says *Language* and *Cinema* and
  shows the version. Some menu words are plainer: *Graphics device*, *Draw the sky*, *Swap left/right sound*.
- **Desktop: Replaying a won mission: you choose.** Playing a mission you have already won still takes you to its
  finished map, as in 1998, and now asks right away: *Replay from the start* or *Stay on the finished map* (Esc
  stays). While you stay, the Paused menu has a *REPLAY FROM START* row. A replay from the start is practice: when it
  ends, your campaign progress (technology, beam energy, score and play time) is exactly what it was before. The
  fresh start is an idea from DroidUA. The Quest app keeps the 1998 behaviour.
- **Mission time, overall time and the play time in the save list now match a stopwatch.** They ran 6 % or 8 % fast
  and disagreed with each other. Only the shown time changed: the game speed and your saved times are the same.
- **Desktop: the F10 hint no longer slows the game** (it is drawn once and reused).
- **Desktop: a big map no longer costs frame rate with Sharpening on.** The map is only drawn again when something
  on it changes, and its moving units up to 30 times a second (with a big map on a 1080p screen: about two to four
  times faster in our tests). Orders, waypoints and units appearing or disappearing still show at once.
- **Desktop: the Squadron manager, the messages, the menus and the tool bar cost less with Sharpening on.** Like the
  map, each one is only drawn again when something in it changes, and in that same frame, so selecting, scrolling
  and live numbers still show at once.
- **Desktop: Sharpening Off is faster too.** Only the parts of the classic interface layer that hold something are
  sent to the graphics card. The picture is the same.
- **Desktop: clearer launcher messages.** A failed download, a full disk or a file that could not be saved now says
  what really went wrong (connection, disk space, or this computer) with a *Get help* button. The free disk space is
  checked once, before anything downloads, and counts what is already downloaded. A download that cannot be unpacked
  is kept unless it is really damaged, and a problem with the Reforge pack never stops the game: it starts with the
  1998 look.
- **Windows: the installer no longer asks about shortcuts**: a new install makes the Start menu and desktop
  shortcuts; an update leaves your desktop as you had it. If Windows Security removed or blocked the game file, the
  launcher says so and shows how to restore it.
- **Windows: the program files say who made them.** The engine and `UA Reforged.exe` carry version information
  (UA Reforged, Amelia Aura, GPL-2.0, the source address), a standard Windows manifest and a real build date. Every
  Windows release is now checked with Microsoft Defender before it is published (0.8.5 was briefly flagged by a false
  alarm that newer Defender signatures no longer give).
- **A tuning file no longer applies in multiplayer** (change from 0.8.5): every player there plays the 1998
  commanders, so both players see the same game.

### Fixed
- **Boxes and lists drawn over a menu now hide the menu text under them** (the Cinema list, the resolution question
  and other boxes showed the labels of the page underneath), and the Cinema page no longer has a red title bar.
  Long lines in the question boxes and in the STICK AND THROTTLE / CONTROLLER BUTTONS messages are split to fit
  instead of being cut off in the 1998 look's wider font.
- **Damaged mission saves are refused instead of crashing the game.** A mission save, restart file or won end state
  that the game cannot read is no longer offered by *Load Mission*, *Restart* or the in-mission *Load*; one that fails
  while loading brings back the campaign map with a message, and a damaged won end state starts the mission fresh as
  a practice replay.
- **Your progress is safe when saving fails.** Every save (profile, mission save, restart and won-mission files) is
  built completely first and then put in place in one step, so a save that fails part way (full disk, file in use,
  read-only folder) can no longer leave a profile empty or cut short. If a save cannot be written, the game says why
  and keeps your last good save. Quitting with an unsaved profile keeps the menu up and tells you (Quit again leaves
  anyway).
- **Desktop: Options > Input > Reset Defaults in German and Russian** gives the real 1998 keys again.
- **Mission messages no longer cover the map window.** Messages such as the F10 tip now start beside an open map,
  squadron or message window, or below it when there is no room.
- **Helicopter rotors no longer glow.** With the Reforge pack, spinning rotors are a faint translucent blur like the
  1998 rotors, and Glow leaves them alone. The 1998 look is unchanged.
- **Desktop: crooked, blurry interface icons with Sharpening on** at the screen's own resolution: the sharp interface
  is now scaled down smoothly.
- **Desktop: View distance works on its own.** A view distance you pick in this version applies even with the
  original game's *Far view* option off. Profiles from earlier versions and the presets keep the view they had until
  you pick one.
- **Multiplayer on very large maps: no more units jumping across the map** (positions wrapped around on maps wider or
  deeper than about 54 sectors).
- **Linux: Help and Report a bug show the address when the browser cannot be opened** (on a desktop without
  `xdg-open` they did nothing), and the launcher's *Get help* buttons do the same.
- **Windows: the engine log reaches `engine.log` line by line again**, so the last lines before a crash are no longer
  lost.

## [0.8.5] - Desktop - 2026-11-24

### Added
- **Linux edition (new, x86_64)**: an AppImage and a tar.gz folder for desktop Linux with glibc 2.35 or newer
  (Ubuntu 22.04+, Mint 21+, Debian 12+, Fedora 36+, SteamOS 3.5+). The same one-step setup as on Mac and Windows
  (the game from the Metropolis Dawn community, the checked Reforge pack download), the first-start benchmark,
  the usage stats question and *Report a bug*. Its dialogs work with a game controller. No *Install on my Quest*.
- **Desktop: a short notice when a new version is out, with one-click Update now.** At start-up the app checks the
  small links file it already reads from the UA Reforged site; when a newer version is listed there, one dialog says
  so before the game starts: Update now, Later, Don't remind me for this version, and What's new. Update now
  downloads the new version, checks its signature (every update is signed with the UA Reforged update key, so the
  site alone can never push one) and installs it: on a Mac it swaps the app (the old one is kept until the new one has
  started), on Windows it runs the installer silently into the same folder, on Linux the AppImage replaces itself
  (the tar.gz folder gets the download page). Then the new version starts. If anything goes wrong the app says so,
  opens the download page and your current version starts as usual. Offline or anything unexpected: no notice and
  no wait. The check sends nothing about you or your game.

### Changed
- **Desktop: the game speed no longer depends on the frame rate.** The game used to run faster the higher the
  frame rate (about 8 % at 144 fps, 17 % at 240 fps, twice as fast at 1000 fps), which is why it was held at
  60 fps. It now runs at exactly its old 60 fps speed at any frame rate, from 20 fps to 1000. Aircraft bank as
  they did at 60 fps, guns no longer recharge slower and tanks still dodge at high frame rates; steering (keys,
  sticks, mouse), brakes, drifting host stations and the AI's map scans also behave as at 60 fps.
- **Desktop: 120 Hz and 144 Hz screens now get their full frame rate.** The frame cap follows the screen's
  refresh rate (with vsync) instead of 60, exactly (144 Hz = 144 fps), and follows the window to another screen.
- **Desktop: faster.** The Mac and Windows engines are now built with the compiler's optimiser, as the Quest
  app always was.

### Fixed
- **No more crash when holding the mouse on Yes or No in the in-mission confirm box** and dragging off it
  (seen on Windows).
- **No more crash drawing the map's lines** (seen on Windows after a long session).
- **The main menu's buttons no longer lose their labels** after the first-start graphics benchmark (or any level
  started straight from the title screen) until the game is restarted.
- **Downloads carry on where they stopped.** When the game download (from the Metropolis Dawn community), the
  Reforge pack or the VR app is cut short, stalls or the connection drops, the app now carries on from where it
  stopped instead of reporting the download as broken and starting again: automatically a few times, then with a
  Try again button, and also after Cancel or the next time the app starts. A file is only used once its size (and
  checksum, where known) are right; a partial download of an older version of a file is never used.
- **Russian and Japanese menus no longer show empty boxes with the modern menu style** (High, Ultra or
  *STYLE: MODERN*). The modern style's font has Latin letters only; a language it cannot write now keeps its own
  font in the modern menus. English, German and French keep the modern font.
- **No more crash pressing New on the save screen** when a profile is named just "UNNAMED" (no number after it).
- **"." and ".." are no longer accepted as a profile name** (they saved outside the save folder).
  Both fixes come from upstream OpenUA (Marisa-Chan).

## [0.8.4] - Desktop - 2026-11-22

### Fixed
- **Desktop: no more crash when a night mission loads with ATMOSPHERE on** (Medium and up). The game could close
  at the start of a night map, most often on the second mission of a session (seen on Windows). Freed model
  resources were left in a list that the night window lights read at the sky load.
- **Desktop: no more crash when buildings are destroyed** (seen on Windows, e.g. level 2). A building's explosion
  could get itself back as its own debris and then read past the end of its effect list.
- **Desktop: no more crash from a particle effect on some units** (seen on Windows on level 20 against the
  Mykonians). Some 1998 smoke and fire emitters name a point their model does not have; they now emit from the
  unit's centre.
- **Windows: no more crash with ATMOSPHERE High or Ultra on maps with weather** (dust, rain, snow) when GLOW is
  on, seen with NVIDIA graphics (for example level 75).
- **Windows laptops with two graphics chips now run the game on the fast one** (NVIDIA Optimus, AMD switchable
  graphics), not on the built-in chip.
- **Mac and Windows: the first start now runs the short graphics benchmark and picks a preset** for your computer
  (with the Reforge pack installed). It never ran before, so new players started with the expensive defaults. A
  preset you already chose is kept. If you have played before but never saved anything under *Options >
  Graphics*, you get this one-time benchmark of about 20 seconds on your first 0.8.4 start. Press Esc to skip it:
  nothing is saved then, it offers itself once more on the next start and then stops asking. If it ever fails to
  finish, the next start skips it and uses Medium.

## [0.8.3] - Desktop - 2026-11-16

### Added
- **Desktop: change what every game controller button does.** *Options > Input* has a new **CONTROLLER
  BUTTONS** button, and so does the in-mission menu's *CONTROLLER SETTINGS* page. Pick an action, press the pad
  button you want for it. Any button works, triggers, D-pad, stick clicks, Share / View, the touchpad and paddles
  included. Besides firing, driving, braking, the missile camera, pause and the menu, a pad can now also do the
  keyboard hotkeys: map, squadron manager, orders, next unit, jump to the host station, aggressiveness and more.
  A button another action already uses swaps with it. Works with the controller itself (D-pad, A to choose, B to
  go back) as well as the mouse and keys; *Reset to defaults* is on the page. Saved in your profile, applies at
  once. Start / Options always opens the in-mission menu, so you cannot lock yourself out. Nothing changes until
  you change something: the defaults are the old buttons. VR keeps its own controls.

### Fixed
- **Desktop: menus and loading screens no longer come out garbled after changing the screen resolution**
  (seen on Windows). The screen after the change, often the campaign map with its tip, showed smeared
  pieces of old pictures and noise behind the text. The hi-res text layer now starts out clean whenever
  the resolution or the window size changes.

## [0.8.2] - Desktop / [0.9.2] - Quest - 2026-11-11

### Fixed
- **City walls: the 1998 artists' hidden joke graffiti no longer shows on the original textures** (it was already
  gone from the sharp textures). Some buildings showed lettering such as "GURU MEDITATION ERROR" and a signature
  along the bottom of a wall. Now cleaned on the Quest and on desktop with sharp textures off, with the same
  touch-up the sharp textures got; nothing else in the look changes, and there is nothing new to download.
  *Wall Signatures* (off by default) still brings the signature back.

## [0.8.1] - Desktop / [0.9.1] - Quest - 2026-11-09

### Added
- **Anonymous usage stats, optional and off unless you say yes.** The first start asks once ("Help make UA
  Reforged better?"; nothing pre-selected, closing it = no); *Options > Send anonymous usage stats* (desktop) and
  *Pause > Settings > CONTROLS, PRIVACY* (VR) change it any time. When on: a crash report on the next start
  after a crash, a performance summary after each mission, how each mission ended and how long it took to load,
  how long the app was open, which kind of controls were used, a coarse description of the computer or headset
  (memory and cores in steps, refresh rate, screen size step), in VR the time at the war table and inside units, a
  few error codes, and a count of app and mission starts. No name, no IP, no files, no personal data. Exactly what
  is sent: [docs/usage-stats.md](docs/usage-stats.md).
- **Report a bug** (desktop *Options*, VR *Pause* menu) opens the site's feedback form in the browser with a short
  reference; with usage stats on, the game sends that session's diagnostics under the same reference so the note
  and the details can be matched. The note itself is typed on the website.

## [0.9.0] - Quest - 2026-11-08

The first public release of **UA Reforged VR** for the Meta Quest 3.

### Added
- **UA Reforged VR**, a standalone Quest app (sideloaded; not in the Meta Horizon Store). One app with a
  **New Look / Original** switch (*Pause > Settings > LOOK*).
- **Command Deck**: the live battlefield as a table-top miniature, with commander tools, and a dive into any
  of your units.
- 90 Hz by default (*Pause > Settings > DISPLAY*), comfort options and controller support for both hands.
- In-headset first launch: **Get the game** (the community OpenUA Standalone Package, fetched from the Metropolis
  Dawn community's server onto the headset) and the **Reforge pack for Quest**, with the same link, size and
  checksum checks as the desktop apps. Or copy your own game folder over USB.
- Licence texts and the source offer inside the app.

### Known limits
- Tested on the Quest 3. The Quest 3S should work but is untested; Quest 2 and Quest Pro are untested.
- In-game videos are skipped on the Quest.

## [0.8.0] - Desktop - 2026-11-08

The first public release of the desktop apps.

### Added
- **macOS app** for Apple Silicon (macOS 11 or newer): a self-contained app with every library inside.
- **Windows version** (Windows 10 1803+ and 11, 64-bit): an installer that needs no administrator rights, and
  a zip with the same files.
- **Reforged renderer**: sun shadows, glow, unit trails, battle marks, remastered skies with 3D clouds,
  per-level light and haze, lit windows at night, and a detailed floor.
- **Graphics presets**: Original, Low, Medium, High and Ultra in *Options > Graphics*, with a short benchmark on
  first launch. **Original** draws the game exactly as in 1998.
- **Reforge pack** support: rebuilt units and host stations, buildings, skies, HD textures, restored videos,
  sharp menus and the floor. The app offers a one-click download on first start and checks every part.
- **Set up everything**: with no game folder yet, one dialog and one progress window fetch the community OpenUA
  Standalone Package (from the Metropolis Dawn community's server) and the Reforge pack. Your own CD install works
  too (*I already have the game*), and the pack can be skipped.
- **Launcher** at every start: pick the campaign (the last one is remembered), *Play*, *Install on my Quest*, and
  *Get the Reforge pack* while none is installed.
- **Safe downloads**: link check, resume after a dropped connection, size and SHA-256 checks, plain messages
  and a help page when something breaks; nothing is left half set up.
- **Install on my Quest**: the desktop apps can install or update UA Reforged VR on a Quest over USB, and copy
  your game files to the headset. A button on the first-launch dialog and the launcher; the computer does not
  need the game for it.
- Dialogs show no file paths (your account name stays off streams and screenshots); *Show log in Finder* /
  *Show log in Explorer* where a log helps.
- Sharp UI text, DualSense and other SDL game controllers.
- **Controller settings** (*Options > Input* and the in-mission menu's *CONTROLLER SETTINGS*): *Tank stick
  layout* AIM (the stick aims, R1/L1 drive) or DRIVE (the stick drives; R1/L1 drive too), and *Invert
  vertical aim* for tanks and for aircraft. By default pushing the stick up aims up.
- **Pause with the controller** in single player (Share / Create, the touchpad click, or View on Xbox), and the
  in-mission menu holds the mission while it is open.

### Unchanged on purpose
- Gameplay, units, levels and factions are the 1998 game's. The campaign map keeps its 1998 picture.
- Your game folder is only read, never changed.

### Known limits
- The Mac app is not notarised: the first start needs *System Settings > Privacy & Security > Open Anyway*
  (an administrator's password). The Windows installer is not code-signed:
  SmartScreen needs *Run anyway*.
- Intel Macs and Linux are not supported in this release.

[Unreleased]: https://github.com/ameliaaura/uareforged/compare/v0.9.3...HEAD
[0.9.3]: https://github.com/ameliaaura/uareforged/releases/tag/v0.9.3
[0.8.9]: https://github.com/ameliaaura/uareforged/releases/tag/v0.8.9
[0.8.8]: https://github.com/ameliaaura/uareforged/releases/tag/v0.8.8
[0.8.7]: https://github.com/ameliaaura/uareforged/releases/tag/v0.8.7
[0.8.5]: https://github.com/ameliaaura/uareforged/releases/tag/v0.8.5
[0.8.4]: https://github.com/ameliaaura/uareforged/releases/tag/v0.8.4
[0.8.3]: https://github.com/ameliaaura/uareforged/releases/tag/v0.8.3
[0.9.2]: https://github.com/ameliaaura/uareforged/releases/tag/v0.9.2
[0.8.2]: https://github.com/ameliaaura/uareforged/releases/tag/v0.8.2
[0.9.1]: https://github.com/ameliaaura/uareforged/releases/tag/v0.9.1
[0.8.1]: https://github.com/ameliaaura/uareforged/releases/tag/v0.8.1
[0.9.0]: https://github.com/ameliaaura/uareforged/releases/tag/v0.9.0
[0.8.0]: https://github.com/ameliaaura/uareforged/releases/tag/v0.8.0
