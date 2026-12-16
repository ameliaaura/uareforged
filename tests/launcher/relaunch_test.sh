#!/bin/bash
# RESTART NOW: the launchers' engine loop (engine_run_loop in packaging/<os>/downloads.sh, the code launcher.sh runs)
# with stub engines: a restart then a normal end, the restart cap (6 starts, then a notice and a normal end), a crash
# after a restart (its code reaches the launcher's crash notice), the relaunch code in the engine's environment, the
# same arguments every start. No dialog is shown (UA_NOTICE_AUTO / ask stubbed).
#   tests/launcher/relaunch_test.sh [macos|linux]   (default: both)
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
T="$(mktemp -d "${TMPDIR:-/tmp}/ua-relaunch-test.XXXXXX")"; trap 'rm -rf "$T"' EXIT
PASS=0; FAIL=0
ok() { PASS=$((PASS + 1)); echo "ok   $1"; }
bad() { FAIL=$((FAIL + 1)); echo "FAIL $1"; [ -n "${2:-}" ] && sed 's/^/     | /' "$2"; }

# the stub engine: logs its start (arguments, relaunch code) and exits with the next code of $T/codes
cat > "$T/engine" <<'STUB'
#!/bin/bash
n=$(( $(cat "$STUBDIR/n" 2>/dev/null || echo 0) + 1 )); echo $n > "$STUBDIR/n"
echo "start $n args=[$*] code=${UA_RELAUNCH_CODE:-}" >> "$STUBDIR/starts"
c=$(sed -n "${n}p" "$STUBDIR/codes"); exit "${c:-0}"
STUB
chmod +x "$T/engine"

# run <os> <name> <codes...>: the real function, sourced from the shipped downloads.sh
run() {
    local os=$1 name=$2; shift 2
    local d="$T/$os-$name"; mkdir -p "$d"; printf '%s\n' "$@" > "$d/codes"
    env -i PATH=/usr/bin:/bin HOME="$T" STUBDIR="$d" ENGINE="$T/engine" UA_NOTICE_AUTO=later /bin/bash -c '
        . "$1"
        ask() { echo "DIALOG $*"; }
        engine_run_loop -env Ghor_env "two words"
        echo "rc=$rc capped=$RESTART_CAPPED"' _ "$ROOT/packaging/$os/downloads.sh" > "$d/out" 2>&1
    echo "$d"
}

for os in ${1:-macos linux}; do
    d=$(run $os restart 85 0)
    if grep -q "rc=0 capped=0" "$d/out" && [ "$(wc -l < "$d/starts")" -eq 2 ] && grep -q "restart: starting the game again" "$d/out" \
       && [ "$(grep -c 'args=\[-env Ghor_env two words\] code=85' "$d/starts")" -eq 2 ]; then ok "$os: restart once, then a normal end (same arguments, relaunch code set)"
    else bad "$os: restart once" "$d/out"; fi

    d=$(run $os cap 85 85 85 85 85 85 85 85)
    if grep -q "rc=0 capped=1" "$d/out" && [ "$(wc -l < "$d/starts")" -eq 6 ] && grep -q "notice: UA Reforged asked to restart several times" "$d/out"; then
        ok "$os: the cap: 6 starts, a notice, a normal end"
    else bad "$os: cap" "$d/out"; fi

    d=$(run $os crash 85 3)
    if grep -q "rc=3 capped=0" "$d/out" && [ "$(wc -l < "$d/starts")" -eq 2 ]; then ok "$os: a crash after a restart reaches the crash notice (code 3)"
    else bad "$os: crash" "$d/out"; fi

    d=$(run $os plain 0)
    if grep -q "rc=0 capped=0" "$d/out" && [ "$(wc -l < "$d/starts")" -eq 1 ] && ! grep -q "restart:" "$d/out"; then ok "$os: a normal end: one start"
    else bad "$os: plain" "$d/out"; fi

    # the cap notice is a dialog when not a test run (ask stubbed: it must be called with the message)
    d="$T/$os-capdialog"; mkdir -p "$d"; printf '85\n%.0s' 1 2 3 4 5 6 > "$d/codes"
    env -i PATH=/usr/bin:/bin HOME="$T" STUBDIR="$d" ENGINE="$T/engine" /bin/bash -c '
        . "$1"; ask() { echo "DIALOG $1" >> "$STUBDIR/dialog"; }; engine_run_loop; echo "rc=$rc"' _ "$ROOT/packaging/$os/downloads.sh" > "$d/out" 2>&1
    if grep -q "DIALOG UA Reforged asked to restart several times" "$d/dialog" 2>/dev/null && grep -q "rc=0" "$d/out"; then ok "$os: the cap notice is shown to the player"
    else bad "$os: cap dialog" "$d/out"; fi

    # the first-start look choice: the game is told only on the start straight after the launcher's first setup
    L="$ROOT/packaging/$os/launcher.sh"
    if grep -q '^unset UA_FIRST_SETUP$' "$L" && grep -q '^\[ -n "\$SETUP_DONE" \] && export UA_FIRST_SETUP=1$' "$L" \
       && [ "$(grep -n 'export UA_FIRST_SETUP=1' "$L" | cut -d: -f1)" -lt "$(grep -n 'engine_run_loop "\${ENVARGS' "$L" | cut -d: -f1)" ]; then
        ok "$os: UA_FIRST_SETUP=1 only after this launcher's first setup, before the game starts"
    else bad "$os: UA_FIRST_SETUP not set as expected"; fi
    # the signal in the shell that runs the loop: SETUP_DONE set -> exported to the engine; not set -> absent
    d="$T/$os-firstsetup"; mkdir -p "$d"; printf '0\n' > "$d/codes"
    grep -F -x -e 'unset UA_FIRST_SETUP' -e '[ -n "$SETUP_DONE" ] && export UA_FIRST_SETUP=1' "$L" > "$d/lines.sh"
    printf '#!/bin/bash\necho "first=${UA_FIRST_SETUP:-none}" >> "$STUBDIR/fs"\n' > "$d/engine"; chmod +x "$d/engine"
    for sd in 1 ""; do
        env -i PATH=/usr/bin:/bin HOME="$T" STUBDIR="$d" ENGINE="$d/engine" UA_FIRST_SETUP=stale SD="$sd" UA_NOTICE_AUTO=later \
            /bin/bash -c '. "$1"; SETUP_DONE="$SD"; . "$2"; engine_run_loop' _ "$ROOT/packaging/$os/downloads.sh" "$d/lines.sh" >/dev/null 2>&1
    done
    if [ "$(wc -l < "$d/lines.sh")" -eq 2 ] && [ "$(tr '\n' ' ' < "$d/fs" 2>/dev/null)" = "first=1 first=none " ]; then
        ok "$os: the engine gets UA_FIRST_SETUP=1 after a setup, nothing otherwise (a stale value is cleared)"
    else bad "$os: first-setup signal" "$d/fs"; fi

    # launcher.sh calls the function (not its own copy of the loop)
    if grep -q 'engine_run_loop "${ENVARGS\[@\]}" "\$@"; else engine_run_loop "\$@"' "$ROOT/packaging/$os/launcher.sh"; then ok "$os: launcher.sh runs the engine through engine_run_loop"
    else bad "$os: launcher.sh does not call engine_run_loop"; fi

    # the log cap: an engine writing 3000 lines with a 20 KB cap; the log keeps at most the cap and one line that says
    # so, the engine runs to its end (its exit code reaches the launcher), a second start appends nothing more
    d="$T/$os-logcap"; mkdir -p "$d"; printf '85\n7\n' > "$d/codes"
    printf '#!/bin/bash\nn=$(( $(cat "$STUBDIR/n" 2>/dev/null || echo 0) + 1 )); echo $n > "$STUBDIR/n"\nfor i in $(seq 1 3000); do echo "engine line $i of start $n with some words"; done\nexit $(sed -n "${n}p" "$STUBDIR/codes")\n' > "$d/engine"
    chmod +x "$d/engine"
    env -i PATH=/usr/bin:/bin HOME="$T" STUBDIR="$d" ENGINE="$d/engine" LOG="$d/launcher.log" UA_LOG_CAP=20000 UA_NOTICE_AUTO=later \
        /bin/bash -c '. "$1"; exec >>"$LOG" 2>&1; engine_run_loop; echo "rc=$rc"' _ "$ROOT/packaging/$os/downloads.sh"
    sz=$(wc -c < "$d/launcher.log" | tr -d ' ')
    if grep -q "rc=7" "$d/launcher.log" && [ "$(cat "$d/n")" = 2 ] && [ "$sz" -le 20000 ] \
       && [ "$(grep -c "this log reached its size limit" "$d/launcher.log")" -eq 1 ] && grep -q "engine line 1 of start 1 " "$d/launcher.log" \
       && ! grep -q "of start 2" "$d/launcher.log"; then
        ok "$os: the game's output stops at the log cap ($sz bytes for a 20000-byte cap, the line that says so inside it, once over two starts), the game runs to its end"
    else bad "$os: log cap ($sz bytes)" "$d/launcher.log"; fi

    # the cap is sticky: once a long line did not fit, no later shorter line is written
    d="$T/$os-sticky"; mkdir -p "$d"; printf '0\n' > "$d/codes"
    printf '#!/bin/bash\nfor i in $(seq 1 30); do echo "short line $i of the start, about fifty bytes long...."; done\nhead -c 1500 /dev/zero | tr "\\0" x; echo\nfor i in $(seq 1 10); do echo "tail $i"; done\n' > "$d/engine"
    chmod +x "$d/engine"
    env -i PATH=/usr/bin:/bin HOME="$T" STUBDIR="$d" ENGINE="$d/engine" LOG="$d/launcher.log" UA_LOG_CAP=2500 UA_NOTICE_AUTO=later \
        /bin/bash -c '. "$1"; exec >>"$LOG" 2>&1; engine_run_loop' _ "$ROOT/packaging/$os/downloads.sh"
    sz=$(wc -c < "$d/launcher.log" | tr -d ' ')
    if grep -q "short line 30 " "$d/launcher.log" && ! grep -q "^tail" "$d/launcher.log" && ! grep -q "xxxx" "$d/launcher.log" \
       && [ "$(grep -c "this log reached its size limit" "$d/launcher.log")" -eq 1 ] && [ "$sz" -le 2500 ]; then
        ok "$os: the log cap is sticky: no shorter line after the one that did not fit ($sz bytes for a 2500-byte cap)"
    else bad "$os: sticky log cap ($sz bytes)" "$d/launcher.log"; fi

    # the launcher's rotation, performed: a launcher.log past half the cap is moved aside, one at half or below is kept
    L="$ROOT/packaging/$os/launcher.sh"
    if [ "$(grep -n 'mv -f "$LOG" "$SUPPORT/launcher.old.log"' "$L" | cut -d: -f1)" -lt "$(grep -n '^exec >>"$LOG" 2>&1$' "$L" | cut -d: -f1)" ]; then
        ok "$os: the launcher.log rotation comes before the launch writes to it"
    else bad "$os: no launcher.log rotation before the launch"; fi
    rot=$(grep 'mv -f "$LOG" "$SUPPORT/launcher.old.log"' "$L")
    for size in 500 501 999 1001; do
        d="$T/$os-rotate-$size"; mkdir -p "$d"; head -c $size /dev/zero > "$d/launcher.log"
        SUPPORT="$d" LOG="$d/launcher.log" UA_LOG_CAP=1000 /bin/bash -c "$rot" 2>/dev/null
        if [ $size -gt 500 ]; then [ -f "$d/launcher.old.log" ] && [ ! -f "$d/launcher.log" ] && r=ok || r=bad
        else [ ! -f "$d/launcher.old.log" ] && [ -f "$d/launcher.log" ] && r=ok || r=bad; fi
        if [ $r = ok ]; then ok "$os: a $size-byte launcher.log with a 1000-byte cap is $([ $size -gt 500 ] && echo moved aside || echo kept)"
        else bad "$os: rotation of a $size-byte log"; fi
    done
done
echo "relaunch_test: $PASS passed, $FAIL failed"
[ $FAIL -eq 0 ]
