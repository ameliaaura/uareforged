#!/bin/bash
# Network smoke test (private test tooling): two hidden, silent game processes on ONE machine, host and guest over
# 127.0.0.1, from the lobby to a running mission and a clean exit, plus the join refusals. No human, no second computer.
#
#   tools/net-smoke/net-smoke.sh <engine worktree> [--rev REV] [--label NAME] [--cases pair,version,started,full,data]
#                                [--out DIR]
# Needs (environment):
#   NET_DEPS      the macOS dependency prefix the engine builds against
#   NET_BASE_APP  a zip of a built macOS app (its engine is replaced by the one built here)
#   NET_WORK      a folder for the copy sent to the test machine and for the results (default: <worktree>/build/net-smoke)
#   NODE_RUN      the script that runs a job on the second test machine (node-run.sh)
#   NET_NODE_WORK on the test machine: the work folder holding game/ (original data) and pack/ (Reforged pack)
#   NET_MUTE      on the test machine: the library that silences the game (every run is silent)
#   NET_PORT      UDP port of the test games (default 61250; players use 61234), so test runs cannot meet
#   NET_SECS      seconds of mission play in the pair case (default 60)
#   NET_CMAKE_IGNORE  prefixes CMake must not search on the test machine (optional)
# Light jobs on the test machine (3 compile jobs), one game pair at a time; stopped below 30 % free memory there.
#
# Never builds or plays on this machine: the worktree's committed head (or REV) is exported with the dependency
# prefix and the base app, sent to the test machine, built there with test hooks, and played case by case (one game
# pair at a time; started/full add a third process that only joins). Cases (tools/net-smoke/node-job.sh):
#   pair     lobby -> mission for NET_SECS (60) s -> both quit through the menu (UA: quit complete, exit 0); every
#            state summary after the start must be "in step"; the guest sends five malformed messages, the host
#            must drop exactly five and play on
#   version  the guest pretends to be another build (UA_TEST_NET_BUILD): refused, "different version"
#   started  a third player joins after the start: refused, "already started"
#   full     a third player joins a full 2-station game: refused, "full"
#   data     the guest pretends to have other game data (UA_TEST_NET_DATA): refused by the host in the lobby
# Exit: 0 every case PASS · 1 a case failed · 2 not run (build failed, test machine busy/unreachable) · 5 usage.
# Output: <out>/verdicts.txt (one line per case), REPORT.txt, the games' logs (default <NET_WORK>/runs/<time>-<label>).
set -u
WT="" LABEL="" CASES="pair,version,started,full,data" OUT="" REV=HEAD
while [ $# -gt 0 ]; do case "$1" in
	--label) LABEL=$2; shift 2;; --rev) REV=$2; shift 2;; --cases) CASES=$2; shift 2;; --out) OUT=$2; shift 2;;
	-*) echo "unknown option $1"; exit 5;; *) WT=$1; shift;; esac; done
[ -n "$WT" ] && [ -f "$WT/src/CMakeLists.txt" ] || { sed -n 2,26p "$0"; exit 5; }
: "${NET_DEPS:?set NET_DEPS (see the head of this script)}" "${NET_BASE_APP:?set NET_BASE_APP}" "${NODE_RUN:?set NODE_RUN}"
: "${NET_NODE_WORK:?set NET_NODE_WORK}" "${NET_MUTE:?set NET_MUTE}"
WT=$(cd "$WT" && pwd)
NET_WORK=${NET_WORK:-$WT/build/net-smoke}
SHA=$(git -C "$WT" rev-parse --short=7 "$REV")
LABEL=${LABEL:-$SHA}
OUT=${OUT:-$NET_WORK/runs/$(date +%Y%m%d-%H%M%S)-$LABEL}
COPY=$NET_WORK/netsmoke      # one copy for the test machine (it keeps one build folder per label); its name is the job's
mkdir -p "$OUT" "$COPY"
here=$(cd "$(dirname "$0")" && pwd)

# the committed head's source, these scripts (from this checkout), the dependency prefix, the base app
rm -rf "$COPY/src" "$COPY/tools"; mkdir -p "$COPY/tools" "$COPY/deps"
git -C "$WT" archive "$REV" src | tar -x -C "$COPY" || { echo "NOT RUN: export failed"; exit 2; }
cp -R "$here" "$COPY/tools/net-smoke"
rsync -aL --delete "$NET_DEPS/" "$COPY/deps/prefix/" || { echo "NOT RUN: copying the dependencies failed"; exit 2; }
cp -p "$NET_BASE_APP" "$COPY/base-app.zip" || { echo "NOT RUN: no base app"; exit 2; }
echo "exported $LABEL ($SHA) cases $CASES"

# wait for the test machine, start; a lost race for its slot (90/91) means wait again
w=0
while :; do
	until why=$("$NODE_RUN" --probe --light 2>&1); do
		case "$why" in *unreachable*) echo "NOT RUN: test machine unreachable"; exit 2;; esac
		[ $w -ge "${NET_NODE_WAIT:-3600}" ] && { echo "NOT RUN: test machine busy for $w s ($why)"; exit 2; }
		[ $w = 0 ] && echo "test machine busy ($why); waiting for my turn"; sleep 30; w=$((w+30)); done
	NODE_MIN_FREE_MEM=30 "$NODE_RUN" --light --out "$OUT" --sh "NET_NODE_WORK='$NET_NODE_WORK' MUTE='$NET_MUTE' NET_PORT='${NET_PORT:-61250}' NET_SECS='${NET_SECS:-60}' NET_CMAKE_IGNORE='${NET_CMAKE_IGNORE:-}' JOBS=3 bash tools/net-smoke/node-job.sh '$LABEL' '$CASES'" "$COPY"
	rc=$?
	case $rc in 90|91) [ $w -ge "${NET_NODE_WAIT:-3600}" ] && break; echo "lost the test machine's slot (exit $rc); waiting again"; sleep 30; w=$((w+30));; *) break;; esac
done
{ echo "net smoke $LABEL ($SHA), cases $CASES, exit $rc"; cat "$OUT/verdicts.txt" 2>/dev/null; } > "$OUT/REPORT.txt"
cat "$OUT/REPORT.txt"; echo "logs: $OUT"
case $rc in 0) exit 0;; 1) exit 1;; *) exit 2;; esac
