#!/bin/bash
# Tests for the first-start setup and the notices of the launchers (packaging/macos, packaging/linux, packaging/windows):
#  - the same words on Mac, Windows and Linux (every T_ line), and the public sentences exactly as agreed;
#  - the read-me files: the public sentence, LOOK + QUALITY, no stale headers, the steps past the system warnings;
#  - the setup logic of downloads.sh (mac or linux): the time estimate, the one disk-space check before any download,
#    each notice naming its real cause with Get help, the server's trouble told apart from the player's connection;
#  - the launcher order: the new-version notice before the launcher, no launcher right after a finished setup.
# No network, no dialog (ask / dlg are stubs that log), no browser.
#   tests/launcher/launcher_text_test.sh [mac|linux]     Exit 0 = all passed.
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLAT="${1:-mac}"
case "$PLAT" in mac) PK="$ROOT/packaging/macos" ;; linux) PK="$ROOT/packaging/linux" ;; *) echo "mac or linux"; exit 2 ;; esac
T="$(mktemp -d "${TMPDIR:-/tmp}/ua-text-test.XXXXXX")"; trap 'chmod -R u+w "$T" 2>/dev/null; rm -rf "$T"' EXIT
PASS=0; FAIL=0
ok() { PASS=$((PASS + 1)); echo "ok   $1"; }
bad() { FAIL=$((FAIL + 1)); echo "FAIL $1"; [ -n "${2:-}" ] && [ -f "$2" ] && sed 's/^/     | /' "$2"; }

# ---------------------------------------------------------------- the same words everywhere
bash_t() { grep -E '^T_[A-Z_]+="[^"$`\\]*"$' "$1" | sed -E 's/^(T_[A-Z_]+)="(.*)"$/\1\t\2/' | sort; }
ps_t() { grep -E "^\\\$script:T_[A-Z_]+ = '" "$1" | sed -E "s/^\\\$script:(T_[A-Z_]+) = '(.*)'\$/\\1\\t\\2/" | sed "s/''/'/g" | sort; }
bash_t "$ROOT/packaging/macos/downloads.sh" > "$T/mac.t"
bash_t "$ROOT/packaging/linux/downloads.sh" > "$T/linux.t"
ps_t "$ROOT/packaging/windows/launcher/downloads.ps1" > "$T/win.t"
n=$(wc -l < "$T/mac.t" | tr -d ' ')
if [ "$n" -ge 30 ] && diff "$T/mac.t" "$T/linux.t" > "$T/d1" && diff "$T/mac.t" "$T/win.t" > "$T/d2"; then
    ok "the same $n setup and notice texts on Mac, Linux and Windows"
else bad "texts differ between the platforms ($n on the Mac)" "$T/d1"; cat "$T/d2"; fi
tv() { awk -F'\t' -v k="$1" '$1 == k { print $2 }' "$T/mac.t"; }
want() { [ "$(tv "$1")" = "$2" ] && ok "$1 = \"$2\"" || bad "$1 is \"$(tv "$1")\", wanted \"$2\""; }
want T_FREE_LINE "Free. No CD needed: the app gets the game files for you."
want T_SETUP_HEADING "Get Urban Assault and play"
want T_SETUP_CHECK "Include the new look (%PACK%). You can switch to 1998 any time."
want T_BTN_SETUP "Download and play"
want T_BTN_OWN "I already have the game"
want T_BTN_HELP "Get help"
if grep -Eqi 'OpenUA Standalone|by hand|hand-made|handmade|\bAI\b|artificial intelligence' "$T/mac.t"; then bad "setup / notice texts: no jargon file names, no hand-made or AI claims" "$T/mac.t"
else ok "setup / notice texts: no 'OpenUA Standalone Package', no hand-made or AI claims"; fi

# ---------------------------------------------------------------- the read-me files
RM="$ROOT/packaging/macos/README-mac.txt"; RW="$ROOT/packaging/windows/README-Windows.txt"; RL="$ROOT/packaging/linux/README-linux.txt"
for f in "$RM" "$RW" "$RL"; do
    b="$(basename "$f")"; j="$(tr '\n' ' ' < "$f" | tr -s ' ')"
    case "$j" in *"Free. No CD needed: the app gets the game files for you."*) ok "$b: the public sentence" ;; *) bad "$b: the public sentence" ;; esac
    if grep -q 'Look: 1998' "$f" && grep -q 'Quality: Low' "$f" && grep -q 'F10' "$f" && grep -q 'INTERFACE' "$f" &&
       ! grep -Eq 'Original \(the 1998 look\), Low' "$f" && ! grep -q 'Options > Graphics' "$f" && ! grep -q 'Esc menu > LOOK' "$f"; then
        ok "$b: Options = Look + Quality (+ F10, INTERFACE for TVs) as the game names them, not the old preset list"
    else bad "$b: graphics section"; fi
    if grep -Eqi 'NEW in 0\.8\.5|by hand|hand-made|handmade|\bAI\b|OpenUA Standalone Package \(445' "$f"; then bad "$b: no stale header, no hand-made or AI claims, no package file name up front"
    else ok "$b: no stale 'NEW in' header, no hand-made or AI claims"; fi
    grep -q 'Download and play' "$f" && ! grep -q 'Set up everything' "$f" && ok "$b: the button names of 0.8.6" || bad "$b: button names"
done
head -12 "$RM" | grep -q 'Privacy & Security' && head -12 "$RM" | grep -q 'Open Anyway' && ok "Mac read-me: the 3 steps past the macOS warning are on top" || bad "Mac read-me: steps on top"
grep -q '"READ ME FIRST - how to open on a Mac.txt"' "$ROOT/packaging/macos/build-mac.sh" && grep -q -- '--first' "$ROOT/packaging/macos/build-mac.sh" \
    && ok "Mac zip: the read-me is 'READ ME FIRST - how to open on a Mac.txt', the zip's first file" || bad "Mac zip: read-me name / first"
grep -q 'Run anyway' "$RW" && grep -q 'Protection history' "$RW" && grep -q 'Restore' "$RW" && ok "Windows read-me: SmartScreen and the Windows Security restore steps" || bad "Windows read-me: security steps"
grep -q 'chmod +x' "$RL" && grep -qi 'Allow executing' "$RL" && ok "Linux read-me: the AppImage permission steps" || bad "Linux read-me: chmod / permission steps"
python3 -I - "$ROOT/packaging/macos/mkzip.py" "$T" <<'EOF' && ok "mkzip.py --first puts the read-me right after the folder" || bad "mkzip.py --first"
import os, subprocess, sys, zipfile
mk, t = sys.argv[1], sys.argv[2]
d = os.path.join(t, 'z', 'UA Reforged'); os.makedirs(os.path.join(d, 'UA Reforged.app'))
for n in ('LICENSE-engine-GPL-2.0.txt', 'READ ME FIRST - how to open on a Mac.txt', 'SOURCE.txt'):
    open(os.path.join(d, n), 'w').write('x')
z = os.path.join(t, 'z.zip')
subprocess.run([sys.executable, '-I', mk, '--first', 'READ ME FIRST - how to open on a Mac.txt', z, d], check=True, stdout=subprocess.DEVNULL)
names = zipfile.ZipFile(z).namelist()
assert names[:2] == ['UA Reforged/', 'UA Reforged/READ ME FIRST - how to open on a Mac.txt'], names
assert sorted(names) == sorted(set(names)) and len(names) == 5, names
EOF

# ---------------------------------------------------------------- the launcher order (static)
L="$PK/launcher.sh"
uc=$(grep -n '^update_check early$' "$L" | cut -d: -f1); pm=$(grep -n '\[ -n "\$campaign" \] || play_menu' "$L" | cut -d: -f1)
ul=$(grep -n '^update_check_late$' "$L" | cut -d: -f1); pl=$(grep -n '^pack_locks_done$' "$L" | cut -d: -f1)
[ -n "$uc" ] && [ -n "$pm" ] && [ "$uc" -lt "$pm" ] && [ -n "$ul" ] && [ -n "$pl" ] && [ "$ul" -lt "$pl" ] && [ "$ul" -gt "$pm" ] && ! grep -q '^update_check$' "$L" \
    && ok "launcher.sh: the new-version notice before the launcher, or just before the game when links.json is late" || bad "launcher.sh: update_check order"
grep -q 'if \[ -z "\$campaign" \] && \[ -n "\$SETUP_DONE" \]; then' "$L" && ok "launcher.sh: no launcher right after a finished setup" || bad "launcher.sh: setup skip"
W="$ROOT/packaging/windows/launcher/UA-Reforged.ps1"
wu=$(grep -n "try { Update-Check 'early' }" "$W" | cut -d: -f1); wp=$(grep -n '\$campaign = Play-Menu' "$W" | cut -d: -f1); wl=$(grep -n 'try { Update-CheckLate }' "$W" | cut -d: -f1)
[ -n "$wu" ] && [ -n "$wp" ] && [ "$wu" -lt "$wp" ] && [ -n "$wl" ] && [ "$wl" -gt "$wp" ] && ok "UA-Reforged.ps1: the new-version notice before the launcher, or late when links.json is late" || bad "UA-Reforged.ps1: Update-Check order"
grep -q 'SETUP_DONE' "$W" && grep -q 'function Engine-Check' "$W" && ok "UA-Reforged.ps1: setup skip + the missing/blocked game file check" || bad "UA-Reforged.ps1: setup skip / Engine-Check"
! grep -q 'MUI_PAGE_COMPONENTS' "$ROOT/packaging/windows/installer.nsi" \
    && ok "installer.nsi: no components page" || bad "installer.nsi: components page still there"

# ---------------------------------------------------------------- the setup logic of downloads.sh
mkdir -p "$T/app/Contents/Resources" "$T/share"
if [ "$PLAT" = mac ]; then cp "$PK/downloads.sh" "$PK/links.js" "$T/app/Contents/Resources/"; cp "$ROOT/packaging/macos/downloads.txt" "$T/app/Contents/Resources/"
else cp "$PK/downloads.sh" "$PK/links.py" "$T/share/"; cp "$ROOT/packaging/macos/downloads.txt" "$T/share/"; fi
printf '{"help_url": "https://uareforged.pages.dev/downloads/#nogame-h"}\n' > "$T/links.json"
# rn <name> <script> [env...]: the script runs with downloads.sh sourced; ask/dlg/open_help/game_get are stubs
rn() {
    local name=$1 code=$2; shift 2; mkdir -p "$T/sup-$name"
    env -i PATH=/usr/bin:/bin:/usr/sbin:/sbin HOME="$T" PLAT="$PLAT" UA_LINKS_FILE="$T/links.json" "$@" /bin/bash -c '
        CONTENTS="$1/app/Contents"; HERE="$1"; SHARE="$1/share"; SUPPORT="$2"; PACK="$SUPPORT/reforge-pack"; GAME=""; DIALOG=/bin/false
        is_game_dir() { [ -d "$1/DATA" ] && [ -d "$1/LEVELS" ]; }
        q_usb_seen() { return 1; }
        if [ -f "$CONTENTS/Resources/downloads.sh" ]; then . "$CONTENTS/Resources/downloads.sh"; else . "$SHARE/downloads.sh"; fi
        ask() { echo "NOTICE [$1] buttons [${*:3}] default [$2]" >&2; printf "%s" "${ASK_ANSWER:-}"; }
        dlg() { local b; if [ "$PLAT" = mac ]; then b="${*:8}"; else b="${*:6}"; fi
                { echo "DIALOG [$1] [$2] check [$3] buttons [$b]" | tr "\n" " "; echo; } >&2; printf "%s\t1\t0" "${DLG_ANSWER:-}"; }
        open_help() { echo "HELP $1" >&2; }
        game_pick() { echo "FOLDER PICKER"; return 1; }
        stats_error() { :; }
        eval "$3"
    ' _ "$T" "$T/sup-$name" "$code" > "$T/$name.log" 2>&1
}
has() { grep -qF -- "$2" "$T/$1.log"; }

rn minutes 'for b in 445036699 2058715977 1000000; do echo "MIN $b $(setup_minutes $b)"; done'
has minutes "MIN 445036699 4" && has minutes "MIN 2058715977 10" && has minutes "MIN 1000000 2" && ok "time estimate at 30 Mbit/s: 445 MB about 4 min, 2.1 GB about 10 min" || bad "time estimate" "$T/minutes.log"
rn need 'links_load >/dev/null; echo "NEED get1 $(setup_need get 1) get0 $(setup_need get 0) folder1 $(setup_need folder 1) folder0 $(setup_need folder 0)"'
has need "NEED get1 5193302258 get0 1500000000 folder1 4518302258 folder0 0" && ok "disk need: game + pack 5.2 GB, game 1.5 GB, pack alone 4.5 GB" || bad "disk need" "$T/need.log"

# the setup dialog: words, sizes, buttons (no Quest button without a headset on the Mac)
rn dialog 'links_load >/dev/null; setup_first' DLG_ANSWER=Quit
if has dialog 'DIALOG [Get Urban Assault and play] [Free. No CD needed: the app gets the game files for you. It downloads the original 1998 game with its Metropolis Dawn add-on, and the new look.' \
   && has dialog '2.1 GB download: about 10 minutes in all at 30 Mbit/s, longer on slower connections. It needs 5.2 GB of free disk space.' \
   && has dialog 'check [Include the new look (1.6 GB). You can switch to 1998 any time.]' \
   && has dialog 'buttons [Download and play I already have the game Meta Quest… Quit]' && ! has dialog 'OpenUA Standalone' && has dialog 'stopped at the first-launch choice'; then
    ok "setup dialog: one dialog, plain title, total size + time + free space, the new-look checkbox, Download and play"
else bad "setup dialog" "$T/dialog.log"; fi
if [ "$PLAT" = mac ]; then
    rn dialogq 'links_load >/dev/null; q_usb_seen() { return 0; }; setup_first' DLG_ANSWER=Quit
    has dialogq 'buttons [Download and play I already have the game Install on my Quest… Quit]' && has dialogq 'A Meta Quest is plugged in' && ok "setup dialog: Install on my Quest… only with a headset plugged in" || bad "setup dialog with a headset" "$T/dialogq.log"
    rn dialogo 'links_load >/dev/null; QUEST_ASKED=1; setup_first' DLG_ANSWER=Quit
    has dialogo 'Install on my Quest…' && ! has dialogo 'Meta Quest… Quit' && ! has dialogo 'A Meta Quest is plugged in' && ok "setup dialog: the Option key / --quest still shows Install on my Quest…" || bad "setup dialog with --quest" "$T/dialogo.log"
fi

# the one disk-space check
rn sp_ok 'links_load >/dev/null; setup_space get 1; echo "RC $? PACK $SETUP_PACK"' UA_TEST_FREE_BYTES=9000000000
has sp_ok "RC 0 PACK 1" && ! has sp_ok DIALOG && ok "disk space: enough -> no question" || bad "disk space ok" "$T/sp_ok.log"
rn sp_solo 'links_load >/dev/null; setup_space get 1; echo "RC $? PACK $SETUP_PACK"' UA_TEST_FREE_BYTES=3000000000 DLG_ANSWER="Continue without the new look"
if has sp_solo 'DIALOG [Not enough free disk space] [There is not enough room for the new look: this needs about 5.2 GB of free disk space, and this computer has 3.0 GB.' \
   && has sp_solo 'buttons [Continue without the new look Try again Get help Quit]' && has sp_solo "RC 0 PACK 0"; then
    ok "disk space: room for the game only -> Continue without the new look (the setup goes on without the pack)"
else bad "disk space: game only" "$T/sp_solo.log"; fi
rn sp_none 'links_load >/dev/null; setup_space get 0; echo "RC $?"' UA_TEST_FREE_BYTES=1000000000 UA_SPACE_AUTO=again
[ "$(grep -c 'not enough disk space (1.0 GB free, 1.5 GB needed)' "$T/sp_none.log")" = 2 ] && has sp_none "RC 1" && has sp_none 'Free some space, then press Try again.' \
    && ok "disk space: no room even for the game -> Try again checks again, Quit stops (nothing downloaded)" || bad "disk space: none" "$T/sp_none.log"
rn sp_help2 'links_load >/dev/null; dlg() { echo DIALOG >&2; echo x >> "$SUPPORT/n"; if [ "$(wc -l < "$SUPPORT/n")" -eq 1 ]; then printf "Get help\t0\t0"; else printf "Quit\t0\t0"; fi; }; setup_space get 0; echo "RC $?"' UA_TEST_FREE_BYTES=1000000000
has sp_help2 "HELP https://uareforged.pages.dev/faq/" && [ "$(grep -c '^DIALOG' "$T/sp_help2.log")" = 2 ] && has sp_help2 "RC 1" && ok "disk space: Get help opens the FAQ (it links the Discord) and asks again" || bad "disk space: Get help" "$T/sp_help2.log"

# notices name the real cause
GB() { rn "gb_$1" "links_load >/dev/null; game_broken '$2' $3 $4; echo \"RC \$?\"" ASK_ANSWER="$5" UA_TEST_FREE_BYTES=1000000000; }
GB link "the server answered HTTP 404 instead of the file" link 0 "Get help"
has gb_link "The game download link isn't working right now (a fan community hosts it)." && has gb_link "buttons [Choose a folder instead Get help] default [Get help]" \
    && has gb_link "HELP https://uareforged.pages.dev/downloads/#nogame-h" && has gb_link "RC 2" && ok "game notice, link: blames the link, Get help -> the other ways to get the game" || bad "game notice: link" "$T/gb_link.log"
GB space "there is not enough free disk space (it needs about 1.5 GB)" space 1500000000 "Try again"
has gb_space "There is not enough free disk space for the game: it needs about 1.5 GB, and this computer has 1.0 GB." && ! has gb_space "isn't working" \
    && has gb_space "buttons [Get help Quit Try again] default [Try again]" && has gb_space "RC 4" && ok "game notice, disk full: says so (no word about the link), Try again" || bad "game notice: space" "$T/gb_space.log"
GB damaged "the downloaded file is damaged (it does not unpack)" damaged 0 "Get help"
has gb_damaged "The game download arrived damaged" && has gb_damaged "HELP https://uareforged.pages.dev/faq/" && has gb_damaged "RC 2" && ok "game notice, damaged download: says so, Get help -> the FAQ" || bad "game notice: damaged" "$T/gb_damaged.log"
GB local "the game folder could not be created" local 0 "Quit"
has gb_local "could not save the game files on this computer" && has gb_local "RC 1" && ok "game notice, folder not writable: says so, Quit goes back" || bad "game notice: local" "$T/gb_local.log"
PBK() { rn "pb_$1" "links_load >/dev/null; PB_NEED=4518302258; pack_broken '$2'; echo \"RC \$?\"" ASK_ANSWER="Get help" UA_TEST_FREE_BYTES=1000000000; }
PBK space "there is not enough free disk space (it needs about 4.5 GB)"
PBK damaged "a downloaded file is damaged or not the expected file (part1.zip)"
PBK link "the server answered HTTP 404 instead of the file"
PBK busy "another copy of UA Reforged is running"
has pb_space "There is not enough free disk space for the Reforge pack: it needs about 4.5 GB, and this computer has 1.0 GB." && has pb_damaged "The Reforge pack download arrived damaged" \
  && has pb_link "The Reforge pack download isn't working right now." && has pb_link "HELP https://uareforged.pages.dev/downloads/#install-h" \
  && has pb_busy "Another copy of UA Reforged is running" && has pb_space "HELP https://uareforged.pages.dev/faq/" \
  && grep -q "RC 1" "$T/pb_space.log" && ok "pack notices: disk full / damaged / link / another copy each said as it is; the game still starts" || { bad "pack notices"; cat "$T"/pb_*.log; }
DA() { rn "da_$1" "links_load >/dev/null; ${3:-} dl_again '$2' 0 0; echo \"AGAIN \$DL_AGAIN\"" ASK_ANSWER="Get help"; }
DA http "the server answered HTTP 503 instead of the file"
DA conn "the connection dropped during the download"
DA dns "the server could not be reached"
DA dnsnet "the server could not be reached" "LINKS_NET_OK=1;"
has da_http "The download server is having trouble right now; your internet connection works." && has da_conn "Check your connection and press Try again" \
  && has da_dns "Check your connection" && has da_dnsnet "your internet connection works" && has da_http "buttons [Not now Get help Try again]" && has da_http "AGAIN help" \
  && ok "connection notice: the server's trouble (HTTP 5xx, or out of reach while the site answered) told apart from no internet; Get help" || { bad "connection notice"; cat "$T"/da_*.log; }

# ---------------------------------------------------------------- flows: resume, late links.json, disk / folder trouble
# a small local server: /<file> from $T/srv, /slow<N>/<file> after N seconds
mkdir -p "$T/srv"
cat > "$T/srv.py" <<'PY'
import http.server, os, sys, time
D = sys.argv[1]
class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def do_GET(self):
        p = self.path.split('?')[0].strip('/').split('/')
        if p[0].startswith('slow'): time.sleep(int(p[0][4:])); p = p[1:]
        f = os.path.join(D, '/'.join(p))
        if not os.path.isfile(f): self.send_error(404); return
        b = open(f, 'rb').read(); r = self.headers.get('Range', '')
        if r.startswith('bytes='):
            a, _, z = r[6:].partition('-'); a = int(a); z = min(int(z) if z else len(b) - 1, len(b) - 1)
            self.send_response(206); self.send_header('Content-Range', 'bytes %d-%d/%d' % (a, z, len(b))); b = b[a:z + 1]
        else: self.send_response(200)
        self.send_header('Content-Length', str(len(b))); self.send_header('Content-Type', 'application/octet-stream'); self.end_headers(); self.wfile.write(b)
s = http.server.ThreadingHTTPServer(('127.0.0.1', 0), H); print(s.server_address[1], flush=True); s.serve_forever()
PY
python3 -I "$T/srv.py" "$T/srv" > "$T/srv.port" 2>/dev/null & SRVPID=$!
for i in 1 2 3 4 5 6 7 8 9 10; do [ -s "$T/srv.port" ] && break; sleep 0.3; done; PORT="$(head -1 "$T/srv.port")"
trap 'kill $SRVPID 2>/dev/null; chmod -R u+w "$T" 2>/dev/null; rm -rf "$T"' EXIT
# two small pack parts (a real zip), named and summed in links.json
mkp() { python3 -I - "$1" "$2" <<'PY'
import os, sys, zipfile
z = zipfile.ZipFile(sys.argv[1], 'w'); z.writestr('reforge-pack/hd-models/x' + sys.argv[2], os.urandom(300000)); z.close()
PY
}
mkp "$T/srv/UA-Reforged-pack-0.8.0-1of2.zip" 1; mkp "$T/srv/UA-Reforged-pack-0.8.0-2of2.zip" 2
sz() { wc -c < "$1" | tr -d ' '; }; shs() { if command -v shasum >/dev/null 2>&1; then shasum -a 256 "$1"; else sha256sum "$1"; fi | cut -d' ' -f1; }
P1="$T/srv/UA-Reforged-pack-0.8.0-1of2.zip"; P2="$T/srv/UA-Reforged-pack-0.8.0-2of2.zip"
PJ="\"pack_url\": \"http://127.0.0.1:$PORT/\", \"pack_parts\": [{\"name\": \"UA-Reforged-pack-0.8.0-1of2.zip\", \"bytes\": $(sz "$P1"), \"sha256\": \"$(shs "$P1")\"}, {\"name\": \"UA-Reforged-pack-0.8.0-2of2.zip\", \"bytes\": $(sz "$P2"), \"sha256\": \"$(shs "$P2")\"}]"
printf '{ %s }\n' "$PJ" > "$T/links-pack.json"
# seed: part 1 downloaded and checked, part 2 half downloaded (a partial made for this very file)
seed() { local sup="$T/sup-$1"; mkdir -p "$sup/reforge-pack-download" "$sup/partial-downloads"
    cp "$P1" "$sup/reforge-pack-download/"; : > "$sup/reforge-pack-download/UA-Reforged-pack-0.8.0-1of2.zip.ok"
    head -c 150000 "$P2" > "$sup/partial-downloads/UA-Reforged-pack-0.8.0-2of2.zip.part"
    printf 'bytes=%s sha256=%s tag=-\n' "$(sz "$P2")" "$(shs "$P2")" > "$sup/partial-downloads/UA-Reforged-pack-0.8.0-2of2.zip.part.id"; }
TOT=$(( $(sz "$P1") + $(sz "$P2") )); REUSE=$(( $(sz "$P1") + 150000 )); NEED=$(( TOT * 28 / 10 - REUSE ))
seed resume; FREE=$(( NEED + 1000 ))
rn resume 'links_load >/dev/null; echo "NEED setup=$(setup_need folder 1) pack=$(pack_need) reuse=$(pack_reusable)"; setup_space folder 1 && echo SPACE-OK; pack_download; echo "PD $?"' \
    UA_LINKS_FILE="$T/links-pack.json" UA_LINKS_ALLOW_LOCAL=1 UA_PACK_NOUI=1 UA_TEST_FREE_BYTES=$FREE UA_NOTICE_AUTO=later
if has resume "NEED setup=$NEED pack=$NEED reuse=$REUSE" && has resume SPACE-OK && ! has resume "not enough free disk space" && has resume "carrying on from" \
   && has resume "reforge pack: downloading http://127.0.0.1:$PORT/UA-Reforged-pack-0.8.0-2of2.zip" && ! has resume "downloading http://127.0.0.1:$PORT/UA-Reforged-pack-0.8.0-1of2.zip"; then
    ok "resume: the setup's check and the pack download use the same remaining space (checked part + partial counted); the download carries on"
else bad "resume: space figures / carrying on" "$T/resume.log"; fi
seed tight
rn tight 'links_load >/dev/null; pack_download; echo "PD $?"; ls "$SUPPORT/reforge-pack-download" "$SUPPORT/partial-downloads"' \
    UA_LINKS_FILE="$T/links-pack.json" UA_LINKS_ALLOW_LOCAL=1 UA_PACK_NOUI=1 UA_TEST_FREE_BYTES=$(( NEED - 1000 )) UA_NOTICE_AUTO=later
has tight "broken (space)" && has tight "UA-Reforged-pack-0.8.0-1of2.zip.ok" && has tight "UA-Reforged-pack-0.8.0-2of2.zip.part" \
    && ok "pack, not enough space: the space notice; the checked part and the partial download are kept" || bad "pack space failure keeps parts" "$T/tight.log"
# curl cannot write (the partial-downloads folder is read-only): this computer's trouble, not the connection; nothing retried
if [ "$(id -u)" != 0 ]; then
    mkdir -p "$T/sup-ro/partial-downloads" "$T/sup-ro/reforge-pack-download"; chmod 555 "$T/sup-ro/partial-downloads"
    rn ro 'links_load >/dev/null; pack_download; echo "PD $?"' UA_LINKS_FILE="$T/links-pack.json" UA_LINKS_ALLOW_LOCAL=1 UA_PACK_NOUI=1 UA_NOTICE_AUTO=later UA_DL_WAITS="0 0 0 0"
    chmod 755 "$T/sup-ro/partial-downloads"
    has ro "broken (local)" && ! has ro "again:" && ! has ro "(try 2)" && ! has ro "isn't working" \
        && ok "download that cannot be written: said as this computer's trouble (not the connection), no retries" || bad "curl write failure" "$T/ro.log"
    # unpack into a folder that cannot be written: local, the zip kept; a bad zip: damaged
    mkdir -p "$T/sup-unp/x"; cp "$P1" "$T/sup-unp/x/p.zip"; mkdir -p "$T/sup-unp/x/unpack"; chmod 555 "$T/sup-unp/x/unpack"
    rn unp 'd="$SUPPORT/x"; if [ "$PLAT" = mac ]; then /usr/bin/ditto -x -k "$d/p.zip" "$d/unpack" 2>"$d/e"; else unzip_to "$d/p.zip" "$d/unpack" >"$d/e" 2>&1; fi; echo "UNZIP $?"; unpack_why "$d/unpack" "$d/e" "$d/p.zip"; echo "UW $UW"'
    chmod 755 "$T/sup-unp/x/unpack"
    has unp "UW local" && ok "unpack into a folder that cannot be written: local (not a damaged download)" || bad "unpack, read-only target" "$T/unp.log"
else echo "skip: read-only folder tests (running as root)"; fi
head -c 2000 /dev/urandom > "$T/bad.zip"
rn badzip 'mkdir -p "$SUPPORT/u"; unpack_why "$SUPPORT/u" /dev/null "$1/bad.zip"; echo "UW $UW"; UA_TEST_WRITE_FAIL=space unpack_why "$SUPPORT/u" /dev/null "$1/bad.zip"; echo "UW2 $UW"' 
has badzip "UW damaged" && has badzip "UW2 space" && ok "unpack: a truly bad zip is damaged; a full disk is space" || bad "unpack_why" "$T/badzip.log"
rn keep 'mkdir -p "$SUPPORT/game-download"; echo z > "$SUPPORT/game-download/openua-package.zip"; game_broken "x" space 1500000000 >/dev/null; [ -f "$SUPPORT/game-download/openua-package.zip" ] && echo KEPT1
         game_broken "x" local >/dev/null; [ -f "$SUPPORT/game-download/openua-package.zip" ] && echo KEPT2; game_broken "x" damaged >/dev/null; [ -f "$SUPPORT/game-download/openua-package.zip" ] || echo GONE' UA_NOTICE_AUTO=later
has keep KEPT1 && has keep KEPT2 && has keep GONE && ok "game: the download is kept on disk-space / folder trouble, removed only when it is damaged" || bad "game download kept" "$T/keep.log"
rn unknown 'links_load >/dev/null; free_bytes() { echo -1; }; setup_space get 1; echo "RC $?"'
has unknown "free disk space unknown; not checked" && has unknown "RC 0" && ok "free space unknown: the setup is not stopped" || bad "unknown free space" "$T/unknown.log"
# the folder fallback after a broken link: Quit at the disk-space notice stops (the game does not start)
mkdir -p "$T/fakegame/DATA" "$T/fakegame/LEVELS"
rn fbquit 'links_load >/dev/null; setup_run() { [ "$1" = get ] && { echo "SETUP_RUN get: the link is broken, Choose a folder instead"; return 3; }; echo "SETUP_RUN $*"; return 0; }
           game_pick() { GAME="$1/fakegame"; echo "PICKED"; return 0; }
           eval "$(declare -f setup_space | sed "1s/setup_space/setup_space_real/")"
           setup_space() { if [ "$1" = get ]; then SETUP_PACK=$2; echo "SPACE get ok"; return 0; fi; setup_space_real "$@"; }
           ( setup_first; echo "SETUP_DONE=$SETUP_DONE" )' UA_SETUP_AUTO=everything UA_TEST_FREE_BYTES=1000 UA_SPACE_AUTO=quit
has fbquit "SPACE get ok" && has fbquit "PICKED" && has fbquit "stopped at the disk-space notice" && ! has fbquit "SETUP_DONE=1" && ! has fbquit "SETUP_RUN folder" && ok "broken link -> Choose a folder -> Quit at the disk-space notice: stops, no game" || bad "folder fallback Quit" "$T/fbquit.log"
# ---------------------------------------------------------------- rarer local failures
# a pack part whose install-links.sh fails like a write failure, or like a wrong file
mkpk() { python3 -I - "$1" "$2" <<'PY'
import sys, zipfile
z = zipfile.ZipFile(sys.argv[1], 'w')
z.writestr('reforge-pack/install-links.sh', '#!/bin/sh\necho "%s" >&2\nexit 1\n' % sys.argv[2]); z.writestr('reforge-pack/hd-models/a', 'x'); z.close()
PY
}
mkpk "$T/srv/UA-Reforged-pack-0.8.0-1of1.zip" "could not create hd-textures/l1/a.png"
mkpk "$T/srv/UA-Reforged-pack-0.8.1-1of1.zip" "checksum mismatch: hd-textures/l1/a.png"
pj() { printf '{"pack_url": "http://127.0.0.1:%s/", "pack_parts": [{"name": "%s", "bytes": %s, "sha256": "%s"}]}\n' "$PORT" "$1" "$(sz "$T/srv/$1")" "$(shs "$T/srv/$1")" > "$T/links-$2.json"; }
pj UA-Reforged-pack-0.8.0-1of1.zip lnw; pj UA-Reforged-pack-0.8.1-1of1.zip lnd
rn lnw 'links_load >/dev/null; pack_download; echo "PD $?"; ls "$SUPPORT/reforge-pack-download"' UA_LINKS_FILE="$T/links-lnw.json" UA_LINKS_ALLOW_LOCAL=1 UA_PACK_NOUI=1 UA_NOTICE_AUTO=later
has lnw "broken (local)" && has lnw "UA-Reforged-pack-0.8.0-1of1.zip.ok" && ! has lnw "did not check out" \
    && ok "pack setup that cannot write a link or copy: this computer's trouble; the checked part stays (the game starts, 1998 look)" || bad "pack setup write failure" "$T/lnw.log"
rn lnd 'links_load >/dev/null; pack_download; echo "PD $?"; ls "$SUPPORT/reforge-pack-download" 2>&1' UA_LINKS_FILE="$T/links-lnd.json" UA_LINKS_ALLOW_LOCAL=1 UA_PACK_NOUI=1 UA_NOTICE_AUTO=later
has lnd "broken (damaged)" && has lnd "did not check out" && ! has lnd "1of1.zip.ok" && ok "pack setup that finds a wrong file: damaged, the download goes (as before)" || bad "pack setup integrity failure" "$T/lnd.log"
# the .ok mark cannot be written (a folder stands in its place): local, the part stays
mkdir -p "$T/sup-okd/reforge-pack-download/UA-Reforged-pack-0.8.0-1of1.zip.ok.x"
rn okd 'links_load >/dev/null; mkdir -p "$PACK_DL/UA-Reforged-pack-0.8.0-1of1.zip.ok"; pack_download; echo "PD $?"; ls "$PACK_DL" "$DL_PARTS" 2>&1' UA_LINKS_FILE="$T/links-lnw.json" UA_LINKS_ALLOW_LOCAL=1 UA_PACK_NOUI=1 UA_NOTICE_AUTO=later
has okd "broken (local)" && has okd "UA-Reforged-pack-0.8.0-1of1.zip" && ok "pack part checked but its mark cannot be written: local, the part stays" || bad ".ok write failure" "$T/okd.log"
# no zip verifier: an unpack failure of unknown cause keeps the archive (no deletion without proof)
rn unk 'mkdir -p "$SUPPORT/u"; unpack_why "$SUPPORT/u" /dev/null "$1/bad.zip"; echo "UW $UW"
        mkdir -p "$SUPPORT/game-download"; echo z > "$SUPPORT/game-download/openua-package.zip"; game_broken "the game could not be unpacked on this computer" unpack; [ -f "$SUPPORT/game-download/openua-package.zip" ] && echo KEPT' UA_TEST_ZIPCHECK=none UA_NOTICE_AUTO=later
has unk "UW unknown" && has unk KEPT && has unk "could not unpack the game files on this computer" && ok "unpack failure, cause unknown (no verifier): the archive is kept, the general unpack notice with Get help" || bad "unknown unpack" "$T/unk.log"
# the link check cannot write its small files: local (not the connection), a finished game download stays
if [ "$(id -u)" != 0 ]; then
    mkdir -p "$T/sup-pcl/game-download"; echo z > "$T/sup-pcl/game-download/openua-package.zip"; chmod 555 "$T/sup-pcl/game-download"
    rn pcl 'links_load >/dev/null; L_GAME_URL="http://127.0.0.1:'"$PORT"'/UA-Reforged-pack-0.8.0-1of2.zip"; L_GAME_MIN=1; game_get; echo "GG $?"; ls "$SUPPORT/game-download"' UA_NOTICE_AUTO=later UA_SETUP_AUTO=everything UA_PACK_NOUI=1
    chmod 755 "$T/sup-pcl/game-download"
    has pcl "its small files" && has pcl "broken (local)" && has pcl "openua-package.zip" && ! has pcl "connection" \
        && ok "link check that cannot write its small files: this computer's trouble; the download kept" || bad "link check temporary files" "$T/pcl.log"
fi
# links.json late (3 s): the early notice does not stop the read; the pack update check gets it; the notice comes late
if [ "$PLAT" = mac ]; then cp "$ROOT/packaging/macos/downloads.txt" "$T/app/Contents/Resources/downloads.txt"; printf 'app_version\t0.8.6\n' >> "$T/app/Contents/Resources/downloads.txt"; LP=mac
else cp "$ROOT/packaging/macos/downloads.txt" "$T/share/downloads.txt"; printf 'app_version\t0.8.6\n' >> "$T/share/downloads.txt"; LP=linux; fi
printf '{"latest": {"%s": {"version": "0.8.7", "url": "https://uareforged.pages.dev/downloads/"}}}\n' "$LP" > "$T/srv/links.json"
rn late 'unset UA_LINKS_FILE; GAME="$1/fakegame"; mkdir -p "$PACK/hd-models"; links_prefetch; update_check early; echo "AFTER-EARLY pid alive: $(kill -0 "$LINKS_PRE_PID" 2>/dev/null && echo yes || echo no)"
         sleep 1.5; links_wait_short "pack patch" && echo PATCH-GOT-IT; [ -n "${LINKS_DONE:-}" ] || links_load; update_check_late' \
    UA_LINKS_URL="http://127.0.0.1:$PORT/slow3/links.json" UA_LINKS_ALLOW_LOCAL=1 UA_UPDATE_AUTO=later
if has late "update check: links.json is not in yet; asked again later" && has late "AFTER-EARLY pid alive: yes" && has late PATCH-GOT-IT \
   && has late "update check: 0.8.7 is out (this app 0.8.6); test answer later" && ! has late "slow to answer"; then
    ok "links.json late: the early notice leaves the read running; the pack update check gets it; the notice comes just before the game"
else bad "late links.json" "$T/late.log"; fi
if [ "$PLAT" = mac ]; then cp "$ROOT/packaging/macos/downloads.txt" "$T/app/Contents/Resources/downloads.txt"; else cp "$ROOT/packaging/macos/downloads.txt" "$T/share/downloads.txt"; fi

echo "launcher_text_test ($PLAT): $PASS passed, $FAIL failed"
[ $FAIL = 0 ]
