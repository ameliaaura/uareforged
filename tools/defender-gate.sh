#!/bin/bash
# UA Reforged - check a Windows release with Microsoft Defender on a Windows PC, from a Mac or Linux machine over ssh.
#
#   UA_GATE_PC=<user@windows-host> [UA_GATE_HOP=<ssh host>] [UA_GATE_DIR='C:\UA-Defender-Gate'] \
#     tools/defender-gate.sh <UA-Reforged-<v>-Windows-Setup.exe> <UA-Reforged-<v>-Windows-x64.zip>
#   ... tools/defender-gate.sh --prepared <folder made by tools/defender-gate-prepare.py>
#
#  1. tools/defender-gate-prepare.py (here, before anything is copied): checks every path, unpacks the zip and the
#     installer's own files, writes manifest.tsv with every file's SHA-256. Needs python3 and 7-Zip (7zz or 7z).
#  2. On the PC: a new run folder <UA_GATE_DIR>\run-<UTC time>-<random> (refused if it exists); the prepared folder
#     and tools/defender-gate.ps1 are copied into it; the gate script's SHA-256 is checked there.
#  3. The gate runs in the ssh session (nothing appears on the PC's screen). Its report is printed; it must end with
#     "GATE-RESULT: <verdict> run=<this run> exit=<code>", agree with its exit code and with <run>\gate.result.
#  4. PASS: the run folder is removed. FAIL or ERROR: it is kept as it is and its path printed.
# Nothing is installed or run on the PC; nothing outside the run folder is written or deleted.
# Exit: 0 PASS · 1 FAIL (Defender flagged a file) · 2 ERROR (anything else: refused input, copy, connection, no
# complete report, cleanup). The PC account must be an administrator (MpCmdRun's cloud check). UA_GATE_HOP: the PC
# is reached through that machine ("ssh HOP ssh PC"; files are staged in a private /tmp folder there and removed).
# UA_GATE_DIR: a drive path of letters, digits, \ _ - only.
# Example: UA_GATE_PC=player@192.168.1.20 tools/defender-gate.sh build/windows/UA-Reforged-0.8.6-Windows-Setup.exe \
#            build/windows/UA-Reforged-0.8.6-Windows-x64.zip
set -euo pipefail
fail() { echo "GATE WRAPPER: ERROR: $*" >&2; exit 2; }
PC="${UA_GATE_PC:-}"; HOP="${UA_GATE_HOP:-}"; BASE="${UA_GATE_DIR:-C:\\UA-Defender-Gate}"
[[ "$PC" =~ ^[A-Za-z0-9._-]+@[A-Za-z0-9._-]+$ ]] || fail "set UA_GATE_PC=user@windows-host"
[ -z "$HOP" ] || [[ "$HOP" =~ ^[A-Za-z0-9._@-]+$ ]] || fail "bad UA_GATE_HOP"
[[ "$BASE" =~ ^[A-Za-z]:(\\[A-Za-z0-9_-]+)+$ ]] || fail "UA_GATE_DIR must look like C:\\Some-Folder"
HERE="$(cd "$(dirname "$0")" && pwd)"
TMP="$(mktemp -d)"; HSTAGE=""
cleanup() { rm -rf "$TMP"; if [ -n "$HSTAGE" ]; then ssh "$HOP" "rm -rf '$HSTAGE'" || echo "GATE WRAPPER: could not remove $HOP:$HSTAGE" >&2; fi; }
trap cleanup EXIT

if [ "${1:-}" = "--prepared" ]; then
    [ $# -eq 2 ] && [ -f "$2/manifest.tsv" ] || fail "usage: $0 --prepared <folder>"
    cp -R "$2" "$TMP/run" || fail "cannot copy $2"
else
    [ $# -eq 2 ] || fail "usage: $0 <Setup.exe> <zip>   (a release check is exactly these two files)"
    python3 -I "$HERE/defender-gate-prepare.py" --out "$TMP/run" "$1" "$2" || fail "prepare refused the files (see above)"
fi
cp "$HERE/defender-gate.ps1" "$TMP/run/defender-gate.ps1" || fail "cannot copy the gate script"
GSHA="$(shasum -a 256 "$TMP/run/defender-gate.ps1" | cut -d' ' -f1)"
grep '^input' "$TMP/run/manifest.tsv" | cut -f2,3 | sed 's/^/  /'
ID="run-$(date -u +%Y%m%d-%H%M%S)-$(od -An -N3 -tx1 /dev/urandom | tr -d ' \n')"
RUN="$BASE\\$ID"; RUNF="${RUN//\\//}"

pcps() { # PowerShell read from stdin, on the PC; returns ssh's status
    if [ -n "$HOP" ]; then ssh "$HOP" "ssh $PC 'powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command -'"
    else ssh "$PC" 'powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command -'; fi
}

# 1. the run folder (new; refused if it exists)
out="$(printf '%s\n' "\$b = '$BASE'; \$r = '$RUN'; if (Test-Path -LiteralPath \$r) { 'EXISTS' } else { if (-not (Test-Path -LiteralPath \$b)) { New-Item -ItemType Directory -Path \$b -ErrorAction Stop | Out-Null }; New-Item -ItemType Directory -Path \$r -ErrorAction Stop | Out-Null; 'CREATED' }" | pcps 2>&1 | tr -d '\r\0')" \
    || fail "could not reach $PC${HOP:+ via $HOP}: $out"
case "$out" in *CREATED*) ;; *EXISTS*) fail "run folder already exists: $RUN" ;; *) fail "could not make the run folder: $out" ;; esac
echo "run folder on the PC: $RUN"
kept() { echo "GATE WRAPPER: run folder KEPT on the PC: $RUN" >&2; }

# 2. copy (every step checked)
if [ -n "$HOP" ]; then
    HSTAGE="$(ssh "$HOP" 'mktemp -d /tmp/uagate.XXXXXX')" || { kept; fail "no temp folder on $HOP"; }
    [[ "$HSTAGE" =~ ^/tmp/uagate\.[A-Za-z0-9]+$ ]] || { kept; fail "bad temp folder on $HOP: $HSTAGE"; }
    rsync -a -z --timeout=120 "$TMP/run/" "$HOP:$HSTAGE/" || { kept; fail "copy to $HOP failed"; }
    ssh "$HOP" "cd '$HSTAGE' && scp -q -r ./* '$PC:$RUNF/'" || { kept; fail "copy from $HOP to the PC failed"; }
else
    ( cd "$TMP/run" && scp -q -r ./* "$PC:$RUNF/" ) || { kept; fail "copy to the PC failed"; }
fi
got="$(printf '%s\n' "(Get-FileHash -LiteralPath '$RUN\\defender-gate.ps1' -Algorithm SHA256 -ErrorAction Stop).Hash.ToLower()" | pcps 2>&1 | tr -d '\r\0 \n')" || { kept; fail "cannot read the gate script on the PC"; }
[ "$got" = "$GSHA" ] || { kept; fail "the gate script on the PC is not the one sent ($got)"; }

# 3. the gate, in this session
set +e
printf '%s\n' "& powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File '$RUN\\defender-gate.ps1' -Work '$RUN'; exit \$LASTEXITCODE" | pcps > "$TMP/gate.out" 2>&1
rc=$?
set -e
tr -d '\r\0' < "$TMP/gate.out" | tee "$TMP/gate.txt"
last="$(grep -v '^[[:space:]]*$' "$TMP/gate.txt" | tail -1)"
case "$rc" in 0) want=PASS ;; 1) want=FAIL ;; 2) want=ERROR ;; *) kept; fail "the gate ended with exit $rc (no complete report)" ;; esac
[ "$last" = "GATE-RESULT: $want run=$ID exit=$rc" ] || { kept; fail "the report's last line does not match exit $rc: '$last'"; }
res="$(printf '%s\n' "Get-Content -LiteralPath '$RUN\\gate.result' -Raw -ErrorAction Stop" | pcps 2>&1 | tr -d '\r\0')" || { kept; fail "cannot read gate.result"; }
[ "$(echo "$res" | grep -v '^[[:space:]]*$' | tail -1)" = "$last" ] || { kept; fail "gate.result does not match the report: '$res'"; }

# 4. PASS: remove the run folder; otherwise keep it
if [ "$rc" -eq 0 ]; then
    gone="$(printf '%s\n' "Remove-Item -LiteralPath '$RUN' -Recurse -Force -ErrorAction Stop; -not (Test-Path -LiteralPath '$RUN')" | pcps 2>&1 | tr -d '\r\0 \n')" || true
    [ "$gone" = "True" ] || { kept; fail "PASS, but the run folder could not be removed: $gone"; }
    echo "run folder removed"
else
    kept
fi
echo "gate exit code $rc"
exit "$rc"
