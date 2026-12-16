#!/bin/bash
# Judge one network smoke case from its logs (no game needed: also used on recorded logs by judge-selftest.sh).
#   judge.sh <out dir> <case> [play seconds]      prints one verdict line; exit 0 PASS, 1 FAIL
# Every stated check is a FAIL when it is not met; an unknown case is a FAIL.
set -u
O=$1 c=$2 secs=${3:-60}
fails=()
f()   { fails+=("$1"); }
has() { grep -q -- "$2" "$O/$1" 2>/dev/null; }
cnt() { local n; n=$(grep -c -- "$2" "$O/$1" 2>/dev/null); echo "${n:-0}"; }
rc()  { cat "$O/$1.rc" 2>/dev/null || echo missing; }
nocrash() { for n in "$@"; do [ -f "$O/$n.log" ] || { f "$n-no-log"; continue; }
	grep -qiE "Segmentation|Abort trap|terminate called|Assertion failed|AddressSanitizer" "$O/$n.log" && f "$n-crash"; done; }
alive() { for n in "$@"; do case "$(rc $n)" in killed-at-*) ;; *) f "$n-ended-early($(rc $n))";; esac; done; }  # still running at the case limit

case $c in
pair)
	need=$(( secs / 10 - 2 )); [ $need -lt 4 ] && need=4
	for n in host guest; do
		has pair-$n.ypa_log.txt "READY TO PLAY" || f "$n-no-mission"
		has pair-$n.log "UA: quit complete" || f "$n-no-clean-quit"
		[ "$(rc pair-$n)" = "exit=0" ] || f "$n-$(rc pair-$n)"
		d=$(cnt pair-$n.log "\[NET-DIGEST\].*-> in step"); [ "$d" -ge "$need" ] || f "$n-summaries-in-step-$d-of-$need"
		o=$(cnt pair-$n.log "\[NET-DIGEST\].*OUT OF STEP"); [ "$o" -eq 0 ] || f "$n-out-of-step-$o"
		g=$(cnt pair-$n.log "\[NET-GHOST\]"); [ "$g" -eq 0 ] || f "$n-unknown-ids-$g"
		r=$(cnt pair-$n.ypa_log.txt "Drastic Error"); [ "$r" -eq 0 ] || f "$n-update-requests-$r"
		u=$(cnt pair-$n.log "\[NET-UPDATE\] restored"); [ "$u" -eq 0 ] || f "$n-full-restores-$u"
	done
	nocrash pair-host pair-guest
	has pair-guest.log "\[NET-TEST\] sent 5 malformed messages" || f "guest-did-not-send-malformed"
	dh=$(cnt pair-host.log "\[NET-CHECK\] dropped"); [ "$dh" -eq 5 ] || f "host-dropped-$dh-not-5"
	for why in "unknown message id" "packet ends inside the message" "owner out of range" "level id out of range" "shorter than a message header"; do
		has pair-host.log "\[NET-CHECK\] dropped.*$why" || f "host-did-not-drop:$why"; done
	dg=$(cnt pair-guest.log "\[NET-CHECK\]"); [ "$dg" -eq 0 ] || f "guest-dropped-$dg"
	info="summaries in step host $(cnt pair-host.log '\[NET-DIGEST\].*-> in step') guest $(cnt pair-guest.log '\[NET-DIGEST\].*-> in step'), out of step $(( $(cnt pair-host.log 'OUT OF STEP') + $(cnt pair-guest.log 'OUT OF STEP') )) | dropped host $dh guest $dg | unknown ids $(( $(cnt pair-host.log '\[NET-GHOST\]') + $(cnt pair-guest.log '\[NET-GHOST\]') )) | update requests $(( $(cnt pair-host.ypa_log.txt 'Drastic Error') + $(cnt pair-guest.ypa_log.txt 'Drastic Error') )), full restores $(( $(cnt pair-host.log '\[NET-UPDATE\] restored') + $(cnt pair-guest.log '\[NET-UPDATE\] restored') ))"
	;;
version|started|full)
	case $c in version) j=version-guest h=version-host why=3 code=4 others="";;
	           started) j=started-guest2 h=started-host why=1 code=3 others=started-guest1;;
	           full)    j=full-guest2 h=full-host why=2 code=1 others=full-guest1;; esac
	n=$(cnt $j.log "\[MP-AUTO\] refused (reason $why)"); [ "$n" -ge 2 ] || f "joiner-told-$n-times-not-2(refusal,retry)"
	has $j.log "\[MP-AUTO\] retrying once after the refusal" || f "joiner-did-not-retry"
	m=$(cnt $h.log "join from [A-Z]* refused (code $code)"); [ "$m" -ge 2 ] || f "host-refused-$m-times-not-2"
	nocrash $j $h $others; alive $j $h $others
	[ $c = started ] && { has started-guest1.ypa_log.txt "READY TO PLAY" || f "game-did-not-start"; }
	[ $c = full ] && { has full-host.log "join from BRAVO refused" && f "first-guest-refused"
	                   has full-guest1.log "\[MP-AUTO\] joined session" || f "first-guest-not-admitted"; }
	info="joiner: $(grep -m1 '\[MP-AUTO\] refused' "$O/$j.log" | cut -c1-150)"
	;;
data)
	# different game data is a warning: both sides are told, the game starts and both quit cleanly
	for n in host guest; do
		has data-$n.log "\[MP-NET\] different game data:" || f "$n-not-warned"
		has data-$n.ypa_log.txt "READY TO PLAY" || f "$n-did-not-play"
		has data-$n.log "UA: quit complete" || f "$n-no-clean-quit"
		[ "$(rc data-$n)" = "exit=0" ] || f "$n-$(rc data-$n)"
	done
	has data-guest.log "refused by the host" && f "guest-refused"
	nocrash data-host data-guest
	info="host: $(grep -m1 'different game data' "$O/data-host.log" | cut -c1-110)"
	;;
combat)
	# both stations played by the computer commander for the whole mission: real fighting, nothing dropped
	need=$(( secs / 10 - 2 )); [ $need -lt 4 ] && need=4
	for n in host guest; do
		has combat-$n.ypa_log.txt "READY TO PLAY" || f "$n-no-mission"
		has combat-$n.log "\[NET-TEST\] my station (owner [0-9]) is played by the computer" || f "$n-not-computer-played"
		has combat-$n.log "UA: quit complete" || f "$n-no-clean-quit"
		[ "$(rc combat-$n)" = "exit=0" ] || f "$n-$(rc combat-$n)"
		d=$(cnt combat-$n.log "\[NET-DIGEST\]"); [ "$d" -ge "$need" ] || f "$n-summaries-$d-of-$need"
		x=$(cnt combat-$n.log "\[NET-CHECK\]"); [ "$x" -eq 0 ] || f "$n-dropped-$x"
		st=$(grep -m1 "\[NET-STATS\]" "$O/combat-$n.log")
		[ -n "$st" ] || f "$n-no-stats"
		w=$(echo "$st" | sed -n 's/.*weapons \([0-9]*\).*/\1/p'); [ "${w:-0}" -gt 0 ] || f "$n-no-weapons-seen(no-combat)"
		k=$(echo "$st" | sed -n 's/.*, deaths \([0-9]*\),.*/\1/p'); deaths=$(( ${deaths:-0} + ${k:-0} ))
	done
	[ "${deaths:-0}" -gt 0 ] || f "no-unit-died-on-either-side(no-combat)"   # one side may lose every unit lost
	nocrash combat-host combat-guest
	info="host: $(grep -m1 '\[NET-STATS\]' "$O/combat-host.log" | cut -c14-) || guest: $(grep -m1 '\[NET-STATS\]' "$O/combat-guest.log" | cut -c14-) || summaries in step $(( $(cnt combat-host.log '-> in step') + $(cnt combat-guest.log '-> in step') )), out of step $(( $(cnt combat-host.log 'OUT OF STEP') + $(cnt combat-guest.log 'OUT OF STEP') )) | unknown ids $(( $(cnt combat-host.log '\[NET-GHOST\]') + $(cnt combat-guest.log '\[NET-GHOST\]') )) | update requests $(( $(cnt combat-host.ypa_log.txt 'Drastic Error') + $(cnt combat-guest.ypa_log.txt 'Drastic Error') )), restores $(( $(cnt combat-host.log '\[NET-UPDATE\] restored') + $(cnt combat-guest.log '\[NET-UPDATE\] restored') )), failed restores $(( $(cnt combat-host.log 'FAILED part way') + $(cnt combat-guest.log 'FAILED part way') ))"
	;;
*)
	f "unknown-case"; info="";;
esac

if [ ${#fails[@]} -eq 0 ]; then echo "$c PASS | $info"; exit 0; fi
echo "$c FAIL (${fails[*]}) | $info"; exit 1
