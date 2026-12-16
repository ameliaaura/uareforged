#!/bin/bash
# One hidden, silent game instance for the network smoke test (own run folder and own copy of SAVE).
#   mpinst.sh <name> <app> <seconds> [ENV=VAL ...]
# Needs GAME (game data), PACK (Reforged pack), OUT (logs), RUNROOT (run folders), MUTE (silencing library). Writes OUT/<name>.log,
# OUT/<name>.ypa_log.txt and OUT/<name>.rc ("exit=<n>" or "killed-at-<s>s").
set -u
name=$1 app=$(cd "$2" && pwd) secs=$3; shift 3
: "${GAME:?}" "${PACK:?}" "${OUT:?}" "${RUNROOT:?}" "${MUTE:?the library that silences the game}"
[ -f "$MUTE" ] || { echo "mpinst: mute library missing ($MUTE): refusing to start a game with sound"; exit 3; }
ENGINE="$app/Contents/MacOS/UA_source"; OWN="$app/Contents/Resources/engine"
R=$RUNROOT/$name
rm -rf "$R"; mkdir -p "$R/fonts" "$R/settings" "$OUT"
cp -R "$GAME/ENV" "$GAME/SAVE" "$R/"; cp "$GAME/NUCLEUS.INI" "$R/"; : > "$R/joyconf.txt"; : > "$R/ENV/ypa_log.txt"
for n in DATA LEVELS LOCALE music; do ln -s "$GAME/$n" "$R/$n"; done
ln -s "$OWN/res" "$R/res"
for f in "$OWN"/fonts/* "$GAME"/fonts/*; do [ -e "$R/fonts/$(basename "$f")" ] || ln -s "$f" "$R/fonts/"; done
for d in hd-models hd-textures hd-fmv; do [ -e "$PACK/$d" ] && ln -s "$PACK/$d" "$R/$d"; done
[ -n "${GFX:-}" ] && cp "$GFX" "$R/settings/gfx.txt"
( cd "$R" && exec env UA_WINDOW_HIDDEN=1 UA_HDMODELS_DIR="$R/hd-models" UA_SKY_DIR="$PACK/hd-models/sky" UA_UI_DIR="$PACK/ui/" \
    UA_R2_GROUND_DIR="$PACK/ground" UA_FMV=0 UA_SETTINGS_DIR="$R/settings" UA_STATS_URL=http://127.0.0.1:9/api/ping UA_STATS_AUTO=no \
    UA_GFX_FILE="$R/settings/gfx.txt" UA_GFX_BENCH=0 "$@" \
    SDL_AUDIODRIVER=dummy DYLD_INSERT_LIBRARIES="$MUTE" "$ENGINE" ) > "$OUT/$name.log" 2>&1 &
pid=$!; echo "$pid" > "$OUT/$name.pid"; t=0
while kill -0 $pid 2>/dev/null && [ $t -lt "$secs" ]; do sleep 1; t=$((t+1)); done
if kill -0 $pid 2>/dev/null; then kill $pid; sleep 2; kill -9 $pid 2>/dev/null; rc=killed-at-${secs}s; else wait $pid; rc="exit=$?"; fi
cp "$R/ENV/ypa_log.txt" "$OUT/$name.ypa_log.txt" 2>/dev/null
echo "$rc" > "$OUT/$name.rc"
echo "== $name ${t}s $rc mute=$(grep -c ua-mute "$OUT/$name.log")"
[ "${KEEP:-0}" = 1 ] || rm -rf "$R"
