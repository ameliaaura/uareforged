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
done
echo "relaunch_test: $PASS passed, $FAIL failed"
[ $FAIL -eq 0 ]
