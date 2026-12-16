#!/bin/bash
# Network smoke test, the part that runs where the games play (the second test machine). Started by net-smoke.sh
# from the root of the copy it sent:   bash tools/net-smoke/node-job.sh <label> <cases>
#   <cases>: comma list of pair, version, started, full, data
# Environment (set by net-smoke.sh on the command line): NET_NODE_WORK (work folder holding game/ and pack/),
# MUTE (the library that silences the game), NET_PORT (UDP port of the test games), NET_SECS (seconds of play in
# the pair case), NET_CMAKE_IGNORE (prefixes CMake must not search), NET_LEVEL / NET_LEVEL2 (maps), JOBS.
# Builds the copied engine with test hooks, then plays each case with hidden, silent game processes over
# 127.0.0.1 and judges it with judge.sh. Results: $NODE_OUT/<case>-*.log|ypa_log.txt|rc, verdicts.txt.
set -u
label=$1 cases=${2:?cases}
here=$(cd "$(dirname "$0")" && pwd); tree=$(cd "$here/../.." && pwd)
: "${NET_NODE_WORK:?}" "${MUTE:?}" "${NET_PORT:?}"
W=$NET_NODE_WORK; mkdir -p "$W"
OUT=${NODE_OUT:-$W/out}; mkdir -p "$OUT"
export TMPDIR=$W/tmp MUTE; mkdir -p "$TMPDIR"
V=$OUT/verdicts.txt; : > "$V"
say() { echo "$(date +%H:%M:%S) $*"; }

[ -d "$W/game/LEVELS" ] || { echo "NOT RUN: no game data in $W/game"; exit 2; }
[ -d "$W/pack/hd-models" ] || { echo "NOT RUN: no pack in $W/pack"; exit 2; }
export GAME=$W/game PACK=$W/pack OUT RUNROOT=$W/run

# ---- build (test hooks)
P=$tree/deps/prefix; B=$W/build-$label
if [ ! -f "$B/CMakeCache.txt" ]; then
	say "configure $label"
	PKG_CONFIG_LIBDIR="$P/lib/pkgconfig" PKG_CONFIG_PATH="" cmake -S "$tree/src" -B "$B" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
	  -DCMAKE_PREFIX_PATH="$P" -DCMAKE_IGNORE_PREFIX_PATH="${NET_CMAKE_IGNORE:-}" -DCMAKE_OSX_ARCHITECTURES=arm64 \
	  -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 -DLUA_INCLUDE_DIR="$P/include" -DLUA_LIBRARY="$P/lib/liblua.a" \
	  -DCMAKE_SKIP_RPATH=ON -DCMAKE_EXE_LINKER_FLAGS="-Wl,-rpath,@executable_path/../Frameworks" \
	  -DUA_BUILD_ID="netsmoke-$label" -DUA_TEST_HOOKS=ON > "$OUT/configure.log" 2>&1 || { tail -20 "$OUT/configure.log"; echo "BUILD FAILED (configure)"; exit 2; }
fi
say "build $label"
nice -n 5 cmake --build "$B" -j${JOBS:-3} > "$OUT/build.log" 2>&1 || { grep -m30 -E "error" "$OUT/build.log"; echo "BUILD FAILED"; exit 2; }
[ -n "$(ls -d "$W/app-$label"/*.app "$W/app-$label"/*/*.app 2>/dev/null)" ] || { mkdir -p "$W/app-$label" && (cd "$W/app-$label" && ditto -x -k "$tree/base-app.zip" .) || { echo "NOT RUN: base app"; exit 2; }; }
A=$(ls -d "$W/app-$label"/*.app "$W/app-$label"/*/*.app 2>/dev/null | head -1)
cp "$B/UA_source" "$A/Contents/MacOS/UA_source" || { echo "NOT RUN: could not put the engine into the app"; exit 2; }
codesign -f -s - "$A/Contents/MacOS/UA_source" 2>/dev/null || { echo "NOT RUN: could not sign the engine"; exit 2; }
cmp -s "$B/UA_source" "$A/Contents/MacOS/UA_source" || codesign -v "$A/Contents/MacOS/UA_source" || { echo "NOT RUN: engine in the app is not the one built"; exit 2; }
say "app $A"

G1=$here/gfx-1998.txt
PORT="UA_TEST_NET_PORT=$NET_PORT"
inst() { GFX=$G1 "$here/mpinst.sh" "$@" "$PORT"; }   # 1998 look everywhere: the cheapest pictures, the same rules
LVL=${NET_LEVEL:-100}       # 4-station map used by the two-machine tests
LVL2=${NET_LEVEL2:-101}     # 2-station map (the "full" case)
QUIT=${NET_SECS:-60}        # seconds of mission play

case_pair() {
	say "case pair (level $LVL, $QUIT s of play, port $NET_PORT)"
	inst pair-host "$A" $((QUIT + 150)) UA_MP_HOST=$LVL UA_MP_AUTOSTART=1 UA_MP_NAME=ALPHA UA_MP_QUIT_AFTER=$QUIT &
	local hp=$!; sleep 8
	inst pair-guest "$A" $((QUIT + 142)) UA_MP_JOIN=127.0.0.1 UA_MP_NAME=BRAVO UA_MP_QUIT_AFTER=$QUIT UA_TEST_NET_GARBAGE=1 &
	wait $hp $!
}
case_version() {
	say "case version"
	inst version-host "$A" 90 UA_MP_HOST=$LVL UA_MP_NAME=ALPHA &
	local hp=$!; sleep 8
	inst version-guest "$A" 75 UA_MP_JOIN=127.0.0.1 UA_MP_NAME=BRAVO UA_TEST_NET_BUILD=other-build UA_MP_RETRY=1 &
	wait $hp $!
}
case_data() {
	say "case data (different data: warned, then played)"
	inst data-host "$A" 200 UA_MP_HOST=$LVL UA_MP_AUTOSTART=1 UA_MP_NAME=ALPHA UA_MP_QUIT_AFTER=40 &
	local hp=$!; sleep 8
	inst data-guest "$A" 192 UA_MP_JOIN=127.0.0.1 UA_MP_NAME=BRAVO UA_TEST_NET_DATA=7 UA_MP_QUIT_AFTER=40 &
	wait $hp $!
}
case_combat() {
	say "case combat (level $LVL, both stations played by the computer, $QUIT s, port $NET_PORT)"
	inst combat-host "$A" $((QUIT + 180)) UA_MP_HOST=$LVL UA_MP_AUTOSTART=1 UA_MP_NAME=ALPHA UA_MP_QUIT_AFTER=$QUIT UA_MP_BOT=1 &
	local hp=$!; sleep 8
	inst combat-guest "$A" $((QUIT + 172)) UA_MP_JOIN=127.0.0.1 UA_MP_NAME=BRAVO UA_MP_QUIT_AFTER=$QUIT UA_MP_BOT=1 &
	wait $hp $!
}
case_full() {
	say "case full (2-station level $LVL2)"
	inst full-host "$A" 110 UA_MP_HOST=$LVL2 UA_MP_NAME=ALPHA &
	local hp=$!; sleep 8
	inst full-guest1 "$A" 100 UA_MP_JOIN=127.0.0.1 UA_MP_NAME=BRAVO &
	local g1=$!; sleep 25
	inst full-guest2 "$A" 70 UA_MP_JOIN=127.0.0.1 UA_MP_NAME=CHARLIE UA_MP_RETRY=1 &
	wait $hp $g1 $!
}
case_started() {
	say "case started"
	inst started-host "$A" 145 UA_MP_HOST=$LVL UA_MP_AUTOSTART=1 UA_MP_NAME=ALPHA &
	local hp=$!; sleep 8
	inst started-guest1 "$A" 137 UA_MP_JOIN=127.0.0.1 UA_MP_NAME=BRAVO &
	local g1=$!; sleep 45
	inst started-guest2 "$A" 80 UA_MP_JOIN=127.0.0.1 UA_MP_NAME=CHARLIE UA_MP_RETRY=1 &
	wait $hp $g1 $!
}

n=0 bad=0
for c in ${cases//,/ }; do
	n=$((n+1))
	pkill -f "app-$label/.*/UA_source" 2>/dev/null; sleep 1
	if [ "$(type -t case_$c)" = function ]; then case_$c; fi
	"$here/judge.sh" "$OUT" "$c" "$QUIT" > "$OUT/verdict-$c.txt"; jrc=$?   # the judge's own status counts
	cat "$OUT/verdict-$c.txt" | tee -a "$V"
	{ [ $jrc -eq 0 ] && grep -q "^$c PASS" "$OUT/verdict-$c.txt"; } || bad=1
done
pkill -f "app-$label/.*/UA_source" 2>/dev/null
say "done"; cat "$V"
[ $bad -eq 0 ] && [ "$(grep -c "^[a-z]* PASS" "$V")" -eq "$n" ] && exit 0 || exit 1
