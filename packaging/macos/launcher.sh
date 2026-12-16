#!/bin/bash
# UA Reforged - app launcher (Contents/MacOS/UA Reforged).
#
# The app ships no game data. On first launch the player picks their own Urban Assault
# folder (the one with DATA/ and LEVELS/). That folder is only read, never written.
#
# The engine reads and writes everything relative to its working directory, so the
# launcher builds one per user:
#
#   ~/Library/Application Support/UA Reforged/game/
#
# Writable state (profiles, settings, the engine log ENV/ypa_log.txt) is COPIED there once
# from the player's folder; every read-only data dir is a symlink back to the player's
# folder, refreshed on every launch. The engine's own shaders (res/) come from the app
# bundle, because the Reforged renderer needs its versions; fonts/ merges both.
#
# Optional Reforge pack: ~/Library/Application Support/UA Reforged/reforge-pack/
# (hd-models/, hd-textures/, hd-fmv/, ui/, ground/ inside it). Without it the game draws the 1998 look.
# The pack stores files that many levels share once; on first launch (and after a pack update) the
# launcher runs the pack's install-links.sh, which rebuilds the per-level layout as hard links.
# First launch with no game folder: one "Get Urban Assault and play" step fetches the community OpenUA Standalone
# Package (from the Metropolis Dawn community's own server) and the Reforge pack in one go, or uses the player's own
# folder; one disk-space check comes first, and when it is done the game starts straight away. Every later start shows
# a small launcher: the campaign, Play, Install on my Quest, and Get the Reforge pack while none is installed. All of it lives in downloads.sh; every address is in Contents/Resources/downloads.txt
# (+ the site's links.json).
#
# "Install on my Quest" (quest.sh): installs UA Reforged VR on a Meta Quest plugged in by USB. On the launcher, and on
# the first-launch dialog only when one is plugged in (or the Option key / --quest asked for it); offered by itself
# when one is plugged in at launch.
#
# Dialogs show no file paths: a player's path holds their account name. launcher.log keeps the paths.
#
# Anonymous usage stats (docs/usage-stats.md): asked once after the setup ("Help make UA Reforged better?",
# consent.js); off unless the player says yes; Options in the game changes it. The answer lives in
# usage-stats.txt next to launcher.log; the game (UA_SETTINGS_DIR) does the sending.
#
# Environment (for testing): UA_GAME_DIR=<folder> skips the first-launch setup,
# UA_CAMPAIGN=base|ghor|taer skips the launcher (and, without UA_STATS_AUTO, the stats question),
# UA_LINKS_FILE=<file> reads that file instead of the site's links.json, UA_UPDATE_AUTO=update|download|later|skip|whatsnew
# answers the new-version notice. Arguments go to the engine.
#
# New-version notice (update_check in downloads.sh): when links.json names a newer Mac version than this app, one
# dialog before the launcher (Update now / Later / Don't remind me for this version / What's new). Update now
# downloads the signed update, checks it, swaps the app (the old one stays as a hidden backup until the new one has
# started) and starts the new version. Offline or anything odd: no dialog, no wait.

CONTENTS="$(cd "$(dirname "$0")/.." && pwd)"
ENGINE="$CONTENTS/MacOS/UA_source"
OWN="$CONTENTS/Resources/engine"
SUPPORT="$HOME/Library/Application Support/UA Reforged"
RUN="$SUPPORT/game"
PACK="$SUPPORT/reforge-pack"
CONF="$SUPPORT/game-folder.txt"
LOG="$SUPPORT/launcher.log"

WRITABLE="ENV SAVE Ghorsave Taersave Ghor_env Taer_env NUCLEUS.INI joyconf.txt"
OWNED="res fonts hd-models hd-textures hd-fmv"   # built by the launcher, never linked straight to the player's folder

# alert <text>: an error notice with Get help (the site's help page, which links the Discord community). The text goes
# in as an argument, never into the script.
alert() {
    echo "alert: $1"
    [ -n "${UA_NOTICE_AUTO:-}${UA_DIALOG_SNAP:-}" ] && return 0
    local b; b="$(/usr/bin/osascript - "$1" 2>/dev/null <<'EOF'
on run argv
    try
        return button returned of (display alert "UA Reforged" message (item 1 of argv) as critical buttons {"Get help", "OK"} default button "OK")
    on error
        return ""
    end try
end run
EOF
)"
    if [ "$b" = "Get help" ]; then
        /usr/bin/open "$(awk -F'\t' '$1 == "support_url" { print $2; exit }' "$CONTENTS/Resources/downloads.txt" 2>/dev/null | grep . || echo https://uareforged.pages.dev/faq/)"
    fi
}
fail() { alert "$1"; exit 1; }

[ "$(uname -m)" = arm64 ] || fail "This build needs a Mac with Apple Silicon (M1 or later). Intel Macs are not supported."
mkdir -p "$RUN" || fail "UA Reforged could not create its folder in your Library. Check that your disk is not full."
# a launcher.log past half its cap (64 MB: engine_run_loop in downloads.sh stops writing there) is kept once as
# launcher.old.log: every launch starts with at least half the cap for its own lines (its start-up diagnostics too)
[ -f "$LOG" ] && [ "$(wc -c < "$LOG" | tr -d ' ')" -gt "$(( ${UA_LOG_CAP:-67108864} / 2 ))" ] && mv -f "$LOG" "$SUPPORT/launcher.old.log"
exec >>"$LOG" 2>&1
echo "=== $(date '+%Y-%m-%d %H:%M:%S') launch from $CONTENTS"

# the Option key held while opening the app, or --quest: offer "Install on my Quest" this time
QUEST_ASKED=0
ARGS=()
# -joinlink <link> (a clicked join link, from the link helper) ends the options: it and everything after it go to the
# engine as they are, never read here (the engine checks the link, src/join_link.h)
while [ $# -gt 0 ]; do
    case "$1" in
        -joinlink) ARGS+=("$@"); break ;;
        --quest) QUEST_ASKED=1 ;;
        *) ARGS+=("$1") ;;
    esac
    shift
done
set -- ${ARGS[@]+"${ARGS[@]}"}
[ "$(/usr/bin/osascript -l JavaScript -e 'ObjC.import("AppKit"); ($.NSEvent.modifierFlags & 524288) ? "1" : "0"' 2>/dev/null)" = 1 ] && QUEST_ASKED=1

# join links (uareforged://join/<code>, from the site's join page) open the small helper inside this app
# (Contents/Helpers/UA Reforged Link.app), which starts the game with the link. macOS learns about the helper here, once
# per app version and place (not from a temporary copy macOS runs a downloaded app from: that place goes away).
link_helper_register() {
    local h="$CONTENTS/Helpers/UA Reforged Link.app" mark="$SUPPORT/link-helper.txt" want
    [ -d "$h" ] || return 0
    case "$CONTENTS" in */AppTranslocation/*) echo "join links: not registered (the app runs from a temporary copy)"; return 0 ;; esac
    want="$(/usr/bin/defaults read "$CONTENTS/Info" CFBundleShortVersionString 2>/dev/null) $h"
    [ -f "$mark" ] && [ "$(cat "$mark")" = "$want" ] && return 0
    if /System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -f "$h" >/dev/null 2>&1; then
        printf '%s\n' "$want" > "$mark"; echo "join links: helper registered"
    else echo "join links: the helper could not be registered"; fi
}
[ -n "${UA_LINK_REGISTER_OFF:-}" ] || link_helper_register

is_game_dir() { [ -d "$1/DATA" ] && [ -d "$1/LEVELS" ]; }

GAME="${UA_GAME_DIR:-}"
[ -z "$GAME" ] && [ -f "$CONF" ] && GAME="$(cat "$CONF")"
# downloads the app can make: "Get the game" (from the Metropolis Dawn community) and the Reforge pack
. "$CONTENTS/Resources/downloads.sh"
# "Install on my Quest": UA Reforged VR onto a Meta Quest over USB
. "$CONTENTS/Resources/quest.sh"
# just updated: tell the old launcher this version has started and remove the old app's backup
update_finish
# the site's links.json, read once per start in the background (the setup, the pack, the Quest install and the
# new-version notice all use that one read)
links_prefetch
# the pack locks: shared use lock for this whole run (the game inherits it), the update lock when no other copy has it;
# an update cut off earlier is finished or undone here
pack_locks_open
# no game folder yet: "Set up UA Reforged" (the game + the Reforge pack in one step, or your own folder)
setup_first
[ -n "${UA_GAME_DIR:-}" ] || printf '%s\n' "$GAME" > "$CONF"
echo "game folder: $GAME"
# anonymous usage stats: asked once (off unless the player says yes); the game reads the answer from here
stats_ask
export UA_SETTINGS_DIR="$SUPPORT"
# a Meta Quest plugged in (or Option held): offer to install UA Reforged VR on it
quest_offer
# a newer UA Reforged is out (links.json "latest"): one small notice before the launcher, then the start goes on (a slow
# links.json is not stopped here: the pack update check uses it, and the notice then comes just before the game)
update_check early
# the launcher: campaign, Play, Install on my Quest, Get the Reforge pack (UA_CAMPAIGN skips it). Right after a finished
# setup the game starts straight away (Urban Assault); every later start shows the launcher.
# the game's first-start look choice: only for the start straight after this launcher's first setup (UA_FIRST_SETUP=1,
# this run and its own RESTART NOW starts only)
unset UA_FIRST_SETUP
[ -n "$SETUP_DONE" ] && export UA_FIRST_SETUP=1
campaign="${UA_CAMPAIGN:-}"
if [ -z "$campaign" ] && [ -n "$SETUP_DONE" ]; then
    campaign=base; printf '%s\n' "$campaign" > "$SUPPORT/campaign.txt"; echo "launcher: skipped (first start after the setup)"
fi
[ -n "$campaign" ] || play_menu

# writable state: copied once from the player's folder
for name in $WRITABLE; do
    if [ ! -e "$RUN/$name" ] && [ -e "$GAME/$name" ]; then
        cp -RH "$GAME/$name" "$RUN/$name" || fail "Could not copy $name from your game folder."
        chmod -R u+w "$RUN/$name"
    fi
done

# read-only game data: symlinks into the player's folder (never the writable or owned names)
for src in "$GAME"/*; do
    name="$(basename "$src")"
    case " $WRITABLE $OWNED " in *" $name "*) continue ;; esac
    # a tuning file the player put aside in Options ("Use the switch instead" renames it ai-tuning.off.txt) stays aside
    [ "$name" = ai-tuning.txt ] && [ -e "$RUN/ai-tuning.off.txt" -o -L "$RUN/ai-tuning.off.txt" ] && continue
    if [ -L "$RUN/$name" ] || [ ! -e "$RUN/$name" ]; then ln -sfn "$src" "$RUN/$name"; fi
done
# the engine's own shaders (the Reforged renderer needs its versions)
if [ -L "$RUN/res" ] || [ ! -e "$RUN/res" ]; then ln -sfn "$OWN/res" "$RUN/res"; fi
# fonts: the engine's free fonts, plus any extra fonts your game folder brings (same names win)
[ -L "$RUN/fonts" ] && rm -f "$RUN/fonts"
mkdir -p "$RUN/fonts"
for f in "$OWN/fonts"/* "$GAME/fonts"/*; do [ -f "$f" ] && ln -sfn "$f" "$RUN/fonts/$(basename "$f")"; done
# the optional Reforge pack: offer the one-click download when none is installed
pack_offer
# a small signed update for the installed pack (links.json "pack_patches"): one question, a few MB, swapped in safely
pack_patch_check
# a pack another copy is switching right now, or one that could not be put back: this start runs without it
[ -n "$PP_UNSAFE" ] && PACK="$SUPPORT/reforge-pack.unavailable"
if [ -f "$PACK/LINKS.tsv" ] && { [ ! -f "$PACK/.links-done" ] || [ "$PACK/LINKS.tsv" -nt "$PACK/.links-done" ]; } && pp_use_ex; then
    echo "reforge pack: rebuilding shared files (install-links.sh)"
    /bin/sh "$PACK/install-links.sh" || alert "The Reforge pack is incomplete (see launcher.log). The game starts with what is there."
    pp_use_sh
fi
if [ -d "$PACK/hd-models" ]; then
    ln -sfn "$PACK/hd-models" "$RUN/hd-models"
    export UA_HDMODELS_DIR="$RUN/hd-models"
    [ -d "$PACK/hd-models/sky" ] && export UA_SKY_DIR="$PACK/hd-models/sky"
    echo "reforge pack: $PACK"
else
    [ -L "$RUN/hd-models" ] && rm -f "$RUN/hd-models"
    echo "reforge pack: none (1998 models)"
fi
# pack folders the engine reads from its working directory: the pack's copy wins over the game folder's
for name in hd-textures hd-fmv; do
    if [ -d "$PACK/$name" ]; then ln -sfn "$PACK/$name" "$RUN/$name"
    elif [ -L "$RUN/$name" ] || [ ! -e "$RUN/$name" ]; then
        if [ -e "$GAME/$name" ]; then ln -sfn "$GAME/$name" "$RUN/$name"; else rm -f "$RUN/$name"; fi
    fi
done
[ -d "$PACK/ui" ] && export UA_UI_DIR="$PACK/ui/"
[ -f "$PACK/ground/pack.txt" ] && export UA_R2_GROUND_DIR="$PACK/ground"

ENVARGS=()
case "$campaign" in
    ghor) ENVARGS=(-env Ghor_env) ;;
    taer) ENVARGS=(-env Taer_env) ;;
esac

# no network side features in this build
unset UA_RADIO UA_RADIO_LLM

# the new-version notice, when links.json came in too late for it before the launcher
update_check_late

# from here on only the shared use lock (the game holds it while it runs)
pack_locks_done
cd "$RUN" || fail "UA Reforged could not open its game folder."
echo "campaign=$campaign"
# the game; RESTART NOW in it starts it again here (engine_run_loop in downloads.sh: exit code 85, at most 6 starts)
if [ ${#ENVARGS[@]} -gt 0 ]; then engine_run_loop "${ENVARGS[@]}" "$@"; else engine_run_loop "$@"; fi
if [ $rc -ne 0 ]; then
    echo "stopped: the engine exited with code $rc"
    msg="$(tsub "$T_CRASH" CODE "$rc") $T_HELP_LINE"
    echo "notice: $msg"
    if [ -n "${UA_NOTICE_AUTO:-}" ]; then [ "$UA_NOTICE_AUTO" = help ] && show_in_finder "$RUN/ENV/ypa_log.txt"
    else
        case "$(ask "$msg" "OK" "Show log in Finder" "$T_BTN_HELP" "OK")" in
            "Show log in Finder") show_in_finder "$RUN/ENV/ypa_log.txt" ;;
            "$T_BTN_HELP") open_help "$(support_url)" ;;
        esac
    fi
    exit 1
fi
exit 0
