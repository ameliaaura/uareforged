#!/bin/bash
# Proves judge.sh fails when any of its checks is not met: on a copy of a passing run's logs, break one check at a
# time and expect FAIL; the unbroken copy must PASS. No game, no test machine.
#   judge-selftest.sh <out dir of a run where every case passed> [play seconds]   (COMBAT_SECS: the combat case's)
set -u
SRC=$1 secs=${2:-60}
here=$(cd "$(dirname "$0")" && pwd)
T=$(mktemp -d "${TMPDIR:-/tmp}/judge-selftest.XXXXXX"); trap 'rm -rf "$T"' EXIT
pass=0 fail=0
fresh() { rm -rf "$T/o"; cp -R "$SRC" "$T/o"; }
del()   { grep -v -- "$2" "$T/o/$1" > "$T/x" || true; mv "$T/x" "$T/o/$1"; }        # remove matching lines
del1()  { awk -v p="$2" 'done || $0 !~ p {print; next} {done=1}' "$T/o/$1" > "$T/x" || { echo "BAD  cannot apply: $2"; fail=$((fail+1)); }; mv "$T/x" "$T/o/$1"; }  # remove the first
add()   { echo "$2" >> "$T/o/$1"; }
setrc() { echo "$2" > "$T/o/$1.rc"; }
sed_stats2() { for n in combat-host.log combat-guest.log; do sed_stats $n "$1" "$2"; done; }
sed_stats() { sed -E "/NET-STATS/s/$2/$3/" "$T/o/$1" > "$T/x"; mv "$T/x" "$T/o/$1"; }
expect() { # <case> <PASS|FAIL> <what was broken>
	local s=$secs; [ "$1" = combat ] && s=${COMBAT_SECS:-$secs}
	local out; out=$("$here/judge.sh" "$T/o" "$1" "$s"); local got=PASS; case "$out" in *" FAIL"*) got=FAIL;; esac
	if [ "$got" = "$2" ]; then pass=$((pass+1)); echo "ok   $1: $3 -> $got"; else fail=$((fail+1)); echo "BAD  $1: $3 -> $got ($out)"; fi
}
for c in pair version started full data; do fresh; expect $c PASS "nothing broken"; done
fresh; expect nosuchcase FAIL "unknown case"

b() { fresh; "$@"; }
b del pair-host.ypa_log.txt "READY TO PLAY";            expect pair FAIL "host never reached the mission"
b del pair-guest.log "UA: quit complete";               expect pair FAIL "guest did not quit cleanly"
b setrc pair-host exit=1;                               expect pair FAIL "host exit code 1"
b setrc pair-guest killed-at-200s;                      expect pair FAIL "guest killed at the limit"
b del pair-host.log "NET-DIGEST";                       expect pair FAIL "host logged no summaries"
b add pair-guest.log "[NET-DIGEST] t=40 from ALPHA (owner 1, #4): x -> OUT OF STEP: units"; expect pair FAIL "a summary out of step"
b add pair-host.log "[NET-GHOST] unknown unit id 0x06010007 from owner 6 at 30 s (1 unknown ids so far)"; expect pair FAIL "an unknown unit id"
b add pair-guest.ypa_log.txt "netlog: Drastic Error: Request Update from ALPHA"; expect pair FAIL "a full-update request"
b add pair-host.log "[NET-UPDATE] restored owner 6 from BRAVO (40 records; restores 1, refused 0)"; expect pair FAIL "a full restore"
b del pair-guest.log "NET-TEST\] sent 5";               expect pair FAIL "guest sent no malformed messages"
b del1 pair-host.log "NET-CHECK\] dropped";             expect pair FAIL "host dropped 4, not 5"
b add pair-host.log "[NET-CHECK] dropped message 1001 from BRAVO: owner out of range (6 dropped so far)"; expect pair FAIL "host dropped 6"
b add pair-guest.log "[NET-CHECK] dropped message 1006 from ALPHA: unknown message id (1 dropped so far)"; expect pair FAIL "guest dropped one"
b add pair-host.log "Segmentation fault: 11";           expect pair FAIL "host crashed"
for c in version started full; do
	case $c in version) j=version-guest h=version-host;; started) j=started-guest2 h=started-host;; full) j=full-guest2 h=full-host;; esac
	b del1 $j.log "MP-AUTO\] refused";                  expect $c FAIL "joiner told only once"
	b del $j.log "retrying once";                       expect $c FAIL "joiner did not retry"
	b del1 $h.log "refused .code";                      expect $c FAIL "host refused only once"
	b setrc $j exit=0;                                  expect $c FAIL "joiner ended before the limit"
	b setrc $h exit=139;                                expect $c FAIL "host ended before the limit"
	b add $h.log "terminate called after throwing";     expect $c FAIL "host crashed"
done
b del started-guest1.ypa_log.txt "READY TO PLAY";       expect started FAIL "the game never started"
b setrc started-guest1 exit=0;                          expect started FAIL "the first guest left"
b add full-host.log "[MP-NET] join from BRAVO refused (code 1)"; expect full FAIL "the first guest was refused"
b del data-host.log "different game data";               expect data FAIL "host not warned"
b del data-guest.log "different game data";              expect data FAIL "guest not warned"
b del data-guest.ypa_log.txt "READY TO PLAY";            expect data FAIL "guest did not play"
b setrc data-host exit=1;                                expect data FAIL "host exit 1"
b add data-guest.log "[MP-NET] refused by the host: reason 4"; expect data FAIL "guest refused"
b add data-guest.log "Abort trap: 6";                    expect data FAIL "guest crashed"
b del full-guest1.log "MP-AUTO\] joined session";       expect full FAIL "first guest never admitted"
if [ -f "$SRC/combat-host.log" ]; then
	fresh; expect combat PASS "nothing broken"
	b del combat-host.ypa_log.txt "READY TO PLAY";       expect combat FAIL "host never reached the mission"
	b del combat-guest.log "played by the computer";     expect combat FAIL "guest not computer-played"
	b setrc combat-guest exit=1;                         expect combat FAIL "guest exit 1"
	b del combat-host.log "NET-DIGEST";                  expect combat FAIL "no summaries"
	b add combat-guest.log "[NET-CHECK] dropped message 1004 from ALPHA: field out of range (1 dropped so far)"; expect combat FAIL "a message dropped"
	b del combat-host.log "NET-STATS";                   expect combat FAIL "no stats line"
	b sed_stats combat-guest.log "weapons [0-9]*" "weapons 0"; expect combat FAIL "no weapons seen"
	b sed_stats2 "deaths [0-9]*" "deaths 0";                  expect combat FAIL "no unit died on either side"
	b add combat-host.log "Segmentation fault: 11";      expect combat FAIL "host crashed"
fi
echo "judge-selftest: $pass as expected, $fail not"
[ $fail -eq 0 ]
