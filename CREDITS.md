# Credits and licences

## Engine

**OpenUA (UA_source)**: an open-source re-implementation of the Urban Assault engine.
Upstream: https://github.com/Marisa-Chan/UA_source. Licence: GPLv2 (see `LICENSE`).

Upstream authors and contributors (from the upstream history):

- Marisa-Chan (lead author)
- MaxN
- Anton Yarcev
- zidane
- omor1
- GoldStar611

macOS port fixes (GL 4.1 core profile, libc++ build fixes): Paul W. Rankin.

Ideas and code from other GPLv2 forks of OpenUA:

- **DroidUA** (eightiesjapan, https://github.com/eightiesjapan/DroidUA, GPLv2): the one-pass particle
  clean-up and the vector render queues with a stable sort come from its speed-up work; replaying a won
  mission from the start (instead of loading its won end state) comes from DroidUA commit 86f02fd.
- **UA-Coop-Edition** (Lukimator, commit 98e9c9e, GPLv2): the four-player co-op campaign's player slots (the host
  in slot 0, a slot reused only after its player left, with what that player held released first) and the host's
  roster sent on every change and every few seconds are adapted from its design, rebuilt on this engine's
  connection-bound seats (`src/net_seats.h`, `src/coop_control.h`). From the same work, several players driving at
  once (one driver per unit, the station's guns drivable, "next unit" and unit selection skipping a unit another
  player drives, a jump into an occupied unit refused, every player marked in the unit it drives) and every player
  giving every station order (building, beaming the station, fill mode, aggression, squad regrouping, a new squad
  selected for the player who asked for it) are adapted, rebuilt on this engine's checked drive leases and order
  records (`src/shared_play.h`, `src/remote_orders.h`): the host checks every movement, shot and order itself. The
  session flow is adapted from it too: the session kept between missions so everyone is back in the same lobby without
  reconnecting, a pause any player can give that holds the game while the network keeps running, a restart of the
  mission from the in-mission menu, and the mission's history sent to the other players in pieces after the end
  (`src/coop_flow.h`, `src/coop_flow_net.h`), rebuilt with one numbered pause state on the host, acknowledged resends,
  a restart that waits for every seat, and checked, complete transfers. Also adapted: one fixed colour per player with
  each player's mark and name over the unit it drives in the 3D view, on the tactical map (nested corners, names that
  avoid each other and stay inside the map) and in the squad manager (a taken station gun included), and the host's
  station gauges, hit flash and station messages with their voice shown on every guest, rebuilt on a host-published
  presence snapshot and sequenced, checked station messages (`src/coop_tactical.h`). The shared campaign map is adapted
  from it as well: the host's map with its won, open and locked missions on every player's screen, only the host's click
  choosing, the host's region shown to the others with the map's hover sound, the briefing and its video started on
  every computer with the host's, and a chat line in the lobby and on the map (spaces kept, long lines wrapped), rebuilt
  as a checked, revisioned view that never writes a guest's campaign, every player's pointer in its colour with its
  name, video numbers instead of file names, and host-stamped, rate-limited chat lines (`src/coop_map.h`,
  `src/coop_chat.h`). Joining a mission that is already running, and coming back after a drop as a new join, are adapted
  from it as well (`src/join_run.h`, `src/join_run_net.h`): the host holds the game while it takes the world's state,
  sends it to that one player in pieces and lets the player in at the station, one join at a time; rebuilt as typed
  records in memory (no save file), staged and checked whole before anything is applied, with its own hold reason, a
  stated time limit and a hold budget, and a returning player gets a new connection binding and nothing it held. The
  host's router port forwarding over UPnP is adapted from it too (`src/net_helper.h`): the router found on the home
  network, its addresses read, the game's UDP port mapped while the host plays and removed when the session ends;
  rebuilt as a choice the host turns on (off unless chosen), with a finite lease renewed while hosting, every router
  address checked to be on the home network, a port another device holds left alone, all of it on a worker the frame
  never waits for, and no outside address lookup at all. The host's choice that the Host Station flies instead of
  teleporting is adapted from it as well (`src/station_flight.h`, `src/station_flight_game.h`): the move order flies
  the station there for free with the enemy stations' engine, keeping over terrain, buildings and other stations by
  looking ahead, turning toward its way, and going through a gate only when it stops on it; rebuilt as an option
  carried in the checked campaign manifest, simulated on the host only, with one player flying it at a time and a stop
  where it is when that player leaves. From its commit 948dc17, pinging a place on the map in a mission and turning
  the Host Station with steer left and right are adapted too (`src/coop_ping.h`, `src/station_turn.h`): rebuilt with a
  ping that knows an enemy, a friend and open ground, checked and rate-limited by the host and shown on the map, in
  the world and in the headset, and with turning as a session option where the host turns the station for the one
  player at the helm and every guest follows its exact heading. No assets or library code are taken from it.

The Reforged changes in this repository (macOS port work, renderer, graphics presets,
model-pack loader, the UI text layer, controller support and the optional AI commander
tuning) are by Amelia Aura and are released under the same GPLv2 terms.

## The game

*Urban Assault* (1998) was developed by TerraTools and published by Microsoft. All game
content (levels, art, models, sounds, music, videos, text) is Microsoft's and is **not**
part of this repository.

## Bundled third-party code

| Component | Where | Licence |
|---|---|---|
| {fmt} | `src/fmtlib/` | MIT (see `src/fmtlib/LICENSE.rst`) |
| any-lite | `src/any-lite/` | Boost Software License 1.0 |
| stb_image, stb_dxt | `tools/reforge/texc/` | Public domain / MIT (see file headers) |
| miniupnpc 2.3.3 (Thomas Bernard): its XML parser (minixml), unchanged | `src/third_party/miniupnpc/` (built into the desktop engine) | BSD-3-Clause (see `src/third_party/miniupnpc/LICENSE`; every release package carries it in `licenses/`) |

## Fonts (in `fonts/`, from upstream)

- Liberation Mono, Sans, Serif 2.00.1: SIL Open Font License 1.1
- Xolonium by Severin Meyer: SIL Open Font License
- Press Start 2P by Cody "CodeMan38" Boisclair: SIL Open Font License
- Textar (https://github.com/yamacraft/textar-font): IPA Font License 1.0

## Libraries linked by the macOS app

Built from source by `packaging/macos/build-mac.sh`; their licence texts are copied into
the app at `Contents/Resources/licenses/`.

| Library | Licence |
|---|---|
| SDL2, SDL2_image, SDL2_ttf, SDL2_net | zlib |
| libogg, libvorbis | BSD-3-Clause |
| FFmpeg (decode-only build, no GPL or non-free parts) | LGPL 2.1 or later |
| Lua 5.5 (linked statically) | MIT |
| OpenAL (Apple system framework) | system |

## Contributors

Everyone whose pull request is merged is listed in the release notes of the version that includes it, and in
the repository's contributor graph. Thank you.

---

UA Reforged is made in Cape Town, South Africa, with thanks to everyone above.
