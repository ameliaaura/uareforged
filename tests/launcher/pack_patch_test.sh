#!/bin/bash
# Tests for the Reforge pack updates (links.json "pack_patches"; pack_patch_check in packaging/macos/downloads.sh and
# packaging/linux/downloads.sh, links.js / links.py, tools/make-pack-patch.py + tools/sign-pack-patch.sh).
# Two small packs (0.8.0, 0.8.1, 0.8.2) with shared (hard-linked) files are made here, the patches between them are made
# and signed with a key this test makes (never the release key), and served by the local test server (dl_test_server.py).
# No network beyond 127.0.0.1, no dialog (ask is a stub that logs), no browser.
#   tests/launcher/pack_patch_test.sh [mac|linux] [--old <dir with links-<version>.js / links-<version>.py>]
#   tests/launcher/pack_patch_test.sh --fixtures <dir>     (the same packs + signed patches for pack_patch_test.ps1)
# Without --old the released validators are taken from the git tags v0.8.0, v0.8.3, v0.8.4, v0.8.5 when present.
# Needs bash, python3, curl, openssl (Linux: coreutils; on a Mac the Linux run needs gstat + gsha256sum).
# Exit 0 = all passed.
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLAT="$(case "$(uname -s)" in Darwin) echo mac ;; *) echo linux ;; esac)"; OLD=""; FIXT=""
while [ $# -gt 0 ]; do case "$1" in mac|linux) PLAT="$1" ;; --old) OLD="$2"; shift ;; --fixtures) FIXT="$2"; shift ;; esac; shift; done
# --fixtures <dir>: only make the packs, the patches and the signed entries (for pack_patch_test.ps1) and stop
T="$(mktemp -d "${TMPDIR:-/tmp}/ua-pp-test.XXXXXX")"; SRV=""
trap 'kill $SRV 2>/dev/null; chmod -R u+w "$T" 2>/dev/null; [ -n "${DMG_MNT:-}" ] && hdiutil detach -quiet "$DMG_MNT" 2>/dev/null; rm -rf "$T"' EXIT
PASS=0; FAIL=0
ok() { PASS=$((PASS + 1)); echo "ok   $1"; }
bad() { FAIL=$((FAIL + 1)); echo "FAIL $1"; [ -n "${2:-}" ] && [ -f "$2" ] && sed 's/^/     | /' "$2" | tail -30; }
OSSL=/usr/bin/openssl; [ -x "$OSSL" ] || OSSL=openssl

if [ "$PLAT" = mac ]; then
    APP="$T/app/Contents"; mkdir -p "$APP/Resources"; R="$APP/Resources"
    cp "$ROOT/packaging/macos/"{downloads.sh,downloads.txt,links.js,progress.js} "$R/"
    SRC='CONTENTS="$APP"; . "$CONTENTS/Resources/downloads.sh"'
    TPATH=/usr/bin:/bin:/usr/sbin:/sbin
    validate() { /usr/bin/osascript -l JavaScript "$1" "$2" "$3" "$4" 2>&1; }
    NEWV="$R/links.js"; EXT=js; VPATH=packaging/macos/links.js
else
    APP="$T/app"; R="$APP/usr/share/ua-reforged"; mkdir -p "$R"
    cp "$ROOT/packaging/linux/"{downloads.sh,links.py} "$R/"; cp "$ROOT/packaging/macos/downloads.txt" "$R/"
    SRC='HERE="$APP"; SHARE="$HERE/usr/share/ua-reforged"; DIALOG=/bin/false; . "$SHARE/downloads.sh"'
    TPATH=/usr/local/bin:/usr/bin:/bin
    if [ "$(uname -s)" = Darwin ]; then
        mkdir -p "$T/gnu"; ln -s "$(command -v gstat)" "$T/gnu/stat"; ln -s "$(command -v gsha256sum)" "$T/gnu/sha256sum"; ln -s "$(command -v gsync)" "$T/gnu/sync"
        # flock(1) as util-linux has it (-n -E <code> -s|-x <fd>, -u <fd>), for the Linux code on a Mac
        printf '%s\n' '#!/usr/bin/perl' 'use Fcntl qw(:flock); my ($m, $e, $fd) = (LOCK_EX, 1, undef);' \
            'while (@ARGV) { my $a = shift; if ($a eq "-s") { $m = LOCK_SH } elsif ($a eq "-x") { $m = LOCK_EX } elsif ($a eq "-u") { $m = LOCK_UN } elsif ($a eq "-E") { $e = shift } elsif ($a eq "-n") { } else { $fd = $a } }' \
            'open(F, "+<&=", $fd) or exit 64; exit 0 if flock(F, $m | LOCK_NB); exit $e;' > "$T/gnu/flock"; chmod +x "$T/gnu/flock"
        TPATH="$T/gnu:/usr/bin:/bin:/usr/sbin:/sbin"
    fi
    validate() { python3 -I "$1" "$2" "$3" "$4" 2>&1; }
    NEWV="$R/links.py"; EXT=py; VPATH=packaging/linux/links.py
fi
ALLOW="$(awk -F'\t' '$1 == "allow_host" { print $2 }' "$R/downloads.txt" | tr '\n' ' ')"

# a test key pair (this test's own) as update_key_test, like a test-hook build
$OSSL ecparam -name prime256v1 -genkey -noout 2>/dev/null | $OSSL pkcs8 -topk8 -nocrypt -out "$T/key.pem"
printf 'update_key_test\t%s\n' "$($OSSL pkey -in "$T/key.pem" -pubout | grep -v -- ----- | tr -d '\n')" >> "$R/downloads.txt"
$OSSL ecparam -name prime256v1 -genkey -noout 2>/dev/null | $OSSL pkcs8 -topk8 -nocrypt -out "$T/other.pem"

# --- small pack versions: stored files, shared files (LINKS.tsv), a changed atlas shared by two models. Written as
# bytes (the same on every system: no CRLF from a Windows Python)
python3 -I - "$T" <<'PY'
import hashlib, os, sys, shutil
T = sys.argv[1]
def h(b): return hashlib.sha256(b).hexdigest()
def wr(path, data):
    with open(path, 'wb') as f: f.write(data if isinstance(data, bytes) else data.encode())
def pack(d, ver, files, links):
    rows = []
    for p, b in sorted(files.items()):
        os.makedirs(os.path.dirname(os.path.join(d, p)) or d, exist_ok=True)
        wr(os.path.join(d, p), b); rows.append((p, len(b), h(b), 'file'))
    for p, t in sorted(links.items()):
        os.makedirs(os.path.dirname(os.path.join(d, p)), exist_ok=True)
        os.link(os.path.join(d, t), os.path.join(d, p)); rows.append((p, len(files[t]), h(files[t]), 'link:' + t))
    wr(os.path.join(d, 'MANIFEST.tsv'), 'path\tbytes\tsha256\tclass\tgroup\tstored\tsource\n' +
       ''.join('%s\t%d\t%s\tx\tg\t%s\ts\n' % r for r in sorted(rows)))
    wr(os.path.join(d, 'LINKS.tsv'), '# link\ttarget\tsha256\n' + ''.join('%s\t%s\t%s\n' % (p, t, h(files[t])) for p, t in sorted(links.items())))
    wr(os.path.join(d, 'README.md'), 'pack ' + ver + '\n')
    wr(os.path.join(d, 'PACK-VERSION'), ver + ' (2026-11-0%s)\n' % ver[-1])
base = {'hd-models/A.obj': b'a1' * 3000, 'hd-models/A.mtl': b'mtl a v1\n', 'hd-models/atlas.png': os.urandom(9000),
        'hd-models/keep.png': os.urandom(5000), 'hd-textures/set1/old.png': os.urandom(800),
        'hd-models/sub/deep.obj': b'deep v1\n', 'ui/menu.png': os.urandom(700)}
links = {'hd-models/B_atlas.png': 'hd-models/atlas.png', 'hd-models/Af.mtl': 'hd-models/A.mtl',
         'hd-textures/set2/keep.png': 'hd-models/keep.png'}
pack(T + '/p080', '0.8.0', base, links)
v1 = dict(base); v1['hd-models/A.obj'] = b'a2' * 3100; v1['hd-models/A.mtl'] = b'mtl a v2 ua_flipbook\n'
v1['hd-models/atlas.png'] = os.urandom(9000); v1['hd-models/sub/deep.obj'] = b'deep v2\n'
v1['hd-models/new.obj'] = b'brand new\n' * 50; del v1['hd-textures/set1/old.png']
pack(T + '/p081', '0.8.1', v1, links)
v2 = dict(v1); v2['ui/menu.png'] = os.urandom(700)
pack(T + '/p082', '0.8.2', v2, links)
# a big patch for the cut-off tests: one 1.5 MB file that does not compress
v3 = dict(base); v3['hd-fmv/intro.bin'] = os.urandom(1500000)
pack(T + '/p090', '0.9.0', v3, links)
# link topology: the canonical atlas moves to a new path with the same bytes; its alias now points there
vm = dict(base); vm['hd-models/atlas2.png'] = vm.pop('hd-models/atlas.png')
lm = dict(links); lm['hd-models/B_atlas.png'] = 'hd-models/atlas2.png'
pack(T + '/p083', '0.8.3', vm, lm)
# a case-only rename (the builder must refuse it)
vc = dict(base); vc['hd-models/Keep.png'] = vc.pop('hd-models/keep.png')
lc = dict(links); lc['hd-textures/set2/keep.png'] = 'hd-models/Keep.png'
pack(T + '/p08c', '0.8.4', vc, lc)
# a Windows device name (the builder must refuse it)
vd = dict(base); vd['hd-models/aux.obj'] = b'device\n'
pack(T + '/p08d', '0.8.5', vd, links)
PY
mkdir -p "$T/srv"
mkpatch() { python3 -I "$ROOT/tools/make-pack-patch.py" "$T/$1" "$T/$2" "$T/srv" --from "$3" --to "$4" --label "$4 (2026-11-0${4: -1})" >/dev/null; }
mkpatch p080 p081 0.8.0 0.8.1 && mkpatch p081 p082 0.8.1 0.8.2 && mkpatch p080 p090 0.8.0 0.9.0 && mkpatch p080 p083 0.8.0 0.8.3 && mkpatch p080 p08c 0.8.0 0.8.4 \
    || { echo "could not make the patches"; exit 1; }
Z1=UA-Reforged-pack-patch-0.8.0-to-0.8.1.zip; Z2=UA-Reforged-pack-patch-0.8.1-to-0.8.2.zip; Z9=UA-Reforged-pack-patch-0.8.0-to-0.9.0.zip
Z3=UA-Reforged-pack-patch-0.8.0-to-0.8.3.zip; Z4=UA-Reforged-pack-patch-0.8.0-to-0.8.4.zip
# hand-made patches for p080 (well formed, right base), each with one trick: a ../ step, a link member, an extra member
mkevil() {
    python3 -I - "$T/srv" "$T/p080/MANIFEST.tsv" <<'PY'
import hashlib, sys, zipfile
srv, man = sys.argv[1], sys.argv[2]
base = hashlib.sha256(open(man, 'rb').read()).hexdigest()
head = 'UA Reforged pack patch 3\nfrom\t0.8.0\nto\t%s\nversion\t%s\nbase_manifest\t' + base + '\ntarget_manifest\t' + 'f' * 64 + '\n'
def zz(to, patch, members):
    z = zipfile.ZipFile('%s/UA-Reforged-pack-patch-0.8.0-to-%s.zip' % (srv, to), 'w')
    z.writestr(zipfile.ZipInfo('PATCH.tsv'), (head % (to, to)) + patch)
    for name, data, mode in members:
        i = zipfile.ZipInfo(name); i.create_system = 3; i.external_attr = mode << 16; z.writestr(i, data)
    z.close()
s3 = hashlib.sha256(b'bad').hexdigest()
zz('0.8.5', 'put\t../escape.txt\t3\t%s\n' % s3, [('files/../escape.txt', b'bad', 0o100644)])
zz('0.8.6', 'put\thd-models/ln.obj\t3\t%s\n' % s3, [('files/hd-models/ln.obj', b'bad', 0o120777)])
zz('0.8.7', 'put\thd-models/x.obj\t3\t%s\n' % s3, [('files/hd-models/x.obj', b'bad', 0o100644), ('/tmp/ua-escape.txt', b'bad', 0o100644)])
zz('0.8.8', 'put\thd-models/con.obj\t3\t%s\n' % s3, [('files/hd-models/con.obj', b'bad', 0o100644)])
PY
}
sign() { UA_SIGN_ANY_KEY=1 bash "$ROOT/tools/sign-pack-patch.sh" --key-cmd "cat '${5:-$T/key.pem}'" "$T/srv/$1" "$2" "$3" "$U/$4/$1" 2>/dev/null; }
if [ -n "$FIXT" ]; then
    U="http://127.0.0.1:65000"; mkevil; mkdir -p "$FIXT/entries"
    sign $Z1 0.8.0 0.8.1 ok > "$FIXT/entries/e1.json"; sign $Z2 0.8.1 0.8.2 ok > "$FIXT/entries/e2.json"
    sign $Z9 0.8.0 0.9.0 ok > "$FIXT/entries/e9.json"; sign $Z1 0.8.0 0.8.1 ok "$T/other.pem" > "$FIXT/entries/e1-other.json"
    sign $Z3 0.8.0 0.8.3 ok > "$FIXT/entries/e3.json"
    sign $Z4 0.8.0 0.8.4 ok > "$FIXT/entries/e4.json"
    for v in 5 6 7 8; do sign UA-Reforged-pack-patch-0.8.0-to-0.8.$v.zip 0.8.0 0.8.$v ok > "$FIXT/entries/evil$v.json"; done
    for d in p080 p081 p082 p083 p08c p090 srv; do cp -R "$T/$d" "$FIXT/"; done
    grep '^update_key_test' "$R/downloads.txt" > "$FIXT/update_key_test.txt"
    echo "fixtures in $FIXT"; exit 0
fi
PORT=$(python3 -I -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])')
U="http://127.0.0.1:$PORT"
python3 -I "$ROOT/tests/launcher/dl_test_server.py" "$T/srv" "$PORT" "$T/server.log" 2>"$T/server.err" & SRV=$!
for i in $(seq 50); do curl -s -o /dev/null "$U/ok/$Z1" -r 0-1023 && break; sleep 0.1; done
: > "$T/server.log"
# sign <zip> <from> <to> <mode> [key] (above): the pack_patches entry (JSON) for the file served in that mode
E1="$(sign $Z1 0.8.0 0.8.1 ok)"; E2="$(sign $Z2 0.8.1 0.8.2 ok)"
[ -n "$E1" ] && [ -n "$E2" ] && ok "patches made and signed ($(wc -c < "$T/srv/$Z1" | tr -d ' ') + $(wc -c < "$T/srv/$Z2" | tr -d ' ') bytes)" || bad "make + sign"
links() { printf '{"message": "", "pack_patches": [%s]}\n' "$(IFS=,; echo "$*")" > "$T/links-$CASE.json"; }

cpk() { mkdir -p "$2" && (cd "$1" && tar cf - .) | (cd "$2" && tar xpf -); }   # a copy that keeps hard links
# run <case> <pack dir to start from or -> [env ...]: one launcher start (pack_patch_check) with its own support folder
# (kept between runs of the same case: a restart); the links.json is $T/links-<case>.json
run() {
    local c=$1 from=$2; shift 2
    local sup="${SUPOVR:-$T/sup-$c}"
    mkdir -p "$sup"
    if [ "$from" != - ]; then rm -rf "$sup/reforge-pack"; cpk "$T/$from" "$sup/reforge-pack"; fi
    env -i PATH="$TPATH" HOME="$T" APP="$APP" UA_PACK_NOUI=1 UA_DL_WAITS="0 0 0 0" UA_DL_STALL_SECS=3 UA_LINKS_ALLOW_LOCAL=1 \
        UA_LINKS_FILE="$T/links-$c.json" UA_PACKPATCH_AUTO=update "$@" /bin/bash -c "
        SUPPORT=\"\$1\"; PACK=\"\$SUPPORT/reforge-pack\"; GAME=''
        $SRC
        ask() { echo \"ASK: \$1\" | tr '\n' ' '; echo; }
        stats_error() { :; }
        pack_locks_open; pack_patch_check; pack_locks_done
        echo \"RESULT pack=\$(pack_version) unsafe=\${PP_UNSAFE:-0} left=\$(cd \"\$SUPPORT\" && ls -d reforge-pack.next reforge-pack.prev reforge-pack.tmp reforge-pack.switch 2>/dev/null | tr '\\n' ' ')\"
    " _ "$sup" >> "$T/$c.log" 2>&1
}
# same <dir> <pack>: every file of <pack>'s MANIFEST + top files are in <dir> with the right content; shared files are
# hard links of their target (same file) where the pack has them
same() {
    python3 -I - "$1" "$T/$2" <<'PY'
import hashlib, os, sys
d, p = sys.argv[1], sys.argv[2]
def h(f): return hashlib.sha256(open(f, 'rb').read()).hexdigest()
bad = []
for line in list(open(os.path.join(p, 'MANIFEST.tsv')))[1:]:
    path, b, s, _, _, st, _ = line.rstrip('\n').split('\t')
    f = os.path.join(d, path)
    if not os.path.isfile(f) or h(f) != s: bad.append(path); continue
    if st.startswith('link:') and os.stat(f).st_ino != os.stat(os.path.join(d, st[5:])).st_ino: bad.append(path + ' (not shared)')
want = set(l.split('\t')[0] for l in list(open(os.path.join(p, 'MANIFEST.tsv')))[1:])
for root, dirs, files in os.walk(d):
    for n in files:
        r = os.path.relpath(os.path.join(root, n), d)
        if '/' in r and r not in want: bad.append(r + ' (extra)')
for n in ('MANIFEST.tsv', 'LINKS.tsv', 'README.md', 'PACK-VERSION'):
    if h(os.path.join(d, n)) != h(os.path.join(p, n)): bad.append(n)
for n in os.listdir(d):
    if n.startswith('.') and n != '.links-done': bad.append(n + ' (left over)')
print('\n'.join(bad)); sys.exit(1 if bad else 0)
PY
}
reqs() { grep -c " $1 " "$T/server.log" 2>/dev/null; }
P() { echo "$T/sup-$1/reforge-pack"; }

clean() { grep -q 'left= *$' <(grep 'RESULT' "$T/$1.log" | tail -1) && [ ! -e "$T/sup-$1/pack-patch-download/$Z1" ]; }   # no work folders left
# holder <lock file> sh|ex: a background process holding that lock (as another launcher or its game would); prints its pid
# kill_tree <pid> [pattern]: a launcher killed half way. Every process under <pid> (and any matching <pattern>) is
# listed before any of them is killed, then all are killed together, and this returns only once none of them runs any
# more. The pack download is curl | head >> .part: head is not under the launcher's name, and after curl dies it can
# still write what is left in the pipe, so the size must not be read while it runs.
kill_tree() {
    local all="$1" new="$1" i
    while [ -n "$new" ]; do
        new="$(ps -A -o pid= -o ppid= | awk -v s=" $new " 'index(s, " " $2 " ") { printf "%s ", $1 }')"; all="$all $new"
    done
    [ -n "${2:-}" ] && all="$all $(pgrep -f "$2" | tr '\n' ' ')"
    kill -TERM $all 2>/dev/null
    for i in $(seq 50); do
        ps -A -o pid= -o stat= | awk -v s=" $all " 'index(s, " " $1 " ") && $2 !~ /^Z/ { f = 1 } END { exit !f }' || return 0
        [ "$i" = 20 ] && kill -KILL $all 2>/dev/null; sleep 0.1
    done
    echo "kill_tree: still running after 5 s:$all"; return 1
}
holder() { /usr/bin/perl -MFcntl=:flock -e 'open(F, ">>", $ARGV[0]) or die; flock(F, $ARGV[1] eq "sh" ? LOCK_SH : LOCK_EX) or die; sleep 120' "$1" "$2" </dev/null >/dev/null 2>&1 & local hp=$!; sleep 0.3; echo $hp; }

# --- 1. installed 0.8.0, patch 0.8.0 -> 0.8.1: built next to the live pack, every file checked, switched
CASE=match; links "$E1"; run match p080
if same "$(P match)" p081 > "$T/match.diff" && grep -q 'RESULT pack=0.8.1 unsafe=0' "$T/match.log" && clean match && grep -q 'installed (0.8.1 (2026-11-01))' "$T/match.log"; then
    ok "0.8.0 -> 0.8.1: new pack built beside the live one, every file checked, switched; shared files are hard links; no work folders left"
else bad "0.8.0 -> 0.8.1" "$T/match.log"; cat "$T/match.diff"; fi
n0=$(reqs $Z1); run match -
grep -q 'pack patch: pack 0.8.1 is up to date' "$T/match.log" && [ "$(reqs $Z1)" = "$n0" ] && ok "next start: pack 0.8.1 is up to date, no request" || bad "next start" "$T/match.log"
# --- 2. matched by the installed MANIFEST.tsv, not the label
CASE=nomatch; links "$E1"; cpk "$T/p090" "$(P nomatch)"; printf '0.8.0 (2026-11-00)\n' > "$(P nomatch)/PACK-VERSION"; run nomatch -
CASE=label; links "$E1"; cpk "$T/p080" "$(P label)"; printf '0.7.9 (2026-10-01)\n' > "$(P label)/PACK-VERSION"; run label -
grep -q 'is up to date' "$T/nomatch.log" && ! grep -q 'test answer' "$T/nomatch.log" && same "$(P label)" p081 >/dev/null \
    && ok "another pack labelled 0.8.0: nothing offered; a 0.8.0 pack labelled 0.7.9: recognised and updated" || bad "no match / wrong label" "$T/label.log"
CASE=idem; links "$E1"; cpk "$T/p081" "$(P idem)"; printf '0.8.0 (2026-11-00)\n' > "$(P idem)/PACK-VERSION"; n0=$(reqs $Z1); run idem -
grep -q 'the installed pack is 0.8.1 (its label said 0.8.0); label corrected' "$T/idem.log" && grep -q 'RESULT pack=0.8.1' "$T/idem.log" && [ "$(reqs $Z1)" = "$n0" ] \
    && ok "pack already 0.8.1 inside but labelled 0.8.0: recognised, label corrected, no download" || bad "relabel" "$T/idem.log"
CASE=newer; links "$E1"; cpk "$T/p082" "$(P newer)"; printf '0.8.0 (2026-11-00)\n' > "$(P newer)/PACK-VERSION"; n0=$(reqs $Z1); run newer -
grep -q 'is up to date' "$T/newer.log" && [ "$(reqs $Z1)" = "$n0" ] && cmp -s "$(P newer)/MANIFEST.tsv" "$T/p082/MANIFEST.tsv" && ok "a newer pack labelled 0.8.0: the old patch is not offered" || bad "newer pack" "$T/newer.log"
# --- 3. chain
CASE=chain; links "$E2" "$E1"; run chain p080
same "$(P chain)" p082 >/dev/null && [ "$(grep -c 'test answer' "$T/chain.log")" = 1 ] && grep -q 'pack patch: the pack is now 0.8.2' "$T/chain.log" && clean chain \
    && ok "chain 0.8.0 -> 0.8.1 -> 0.8.2 in one start, one question" || bad "chain" "$T/chain.log"
# --- 4. refused before anything is built
CASE=badsha; links "$(sed -E 's/"sha256": "[0-9a-f]{4}/"sha256": "0000/' <<< "$E1")"; n0=$(reqs $Z1); run badsha p080
same "$(P badsha)" p080 >/dev/null && grep -q 'refused - the pack update does not match its signed manifest' "$T/badsha.log" && [ "$(reqs $Z1)" = "$n0" ] && ok "sha256 in links.json not the signed one: refused, no download" || bad "bad sha" "$T/badsha.log"
CASE=badsig; links "$(sign $Z1 0.8.0 0.8.1 ok "$T/other.pem")"; run badsig p080
same "$(P badsig)" p080 >/dev/null && grep -q "refused - the pack update's signature is not valid" "$T/badsig.log" && ok "signed with an unknown key: refused" || bad "bad signature" "$T/badsig.log"
CASE=tamper; links "$(sign $Z1 0.8.0 0.8.1 bad)"; run tamper p080
same "$(P tamper)" p080 >/dev/null && grep -q 'not installed - a downloaded file is damaged' "$T/tamper.log" && clean tamper && ok "damaged download (right size, wrong SHA-256): refused after one more try" || bad "tamper" "$T/tamper.log"
# --- 5. download: drops carry on; a launcher killed half way carries on from that byte
CASE=drop; links "$(sign $Z9 0.8.0 0.9.0 drop)"; run drop p080
same "$(P drop)" p090 >/dev/null && [ "$(grep -c "^drop $Z9 range=[1-9]" "$T/server.log")" -ge 3 ] && ok "drops every 30 %: carried on $(grep -c "^drop $Z9 range=[1-9]" "$T/server.log") times, installed 0.9.0" || bad "drop" "$T/drop.log"
CASE=cut; links "$(sign $Z9 0.8.0 0.9.0 slow)"
( run cut p080 ) & rp=$!
for i in $(seq 100); do [ "$( (wc -c < "$T/sup-cut/partial-downloads/$Z9.part") 2>/dev/null || echo 0)" -gt 300000 ] && break; sleep 0.1; done
kill_tree $rp sup-cut; wait $rp 2>/dev/null
have=$(wc -c < "$T/sup-cut/partial-downloads/$Z9.part" 2>/dev/null | tr -d ' '); same "$(P cut)" p080 >/dev/null && pack_ok=1 || pack_ok=0
links "$(sign $Z9 0.8.0 0.9.0 ok)"; run cut -
r="$(grep "^ok $Z9 range=[0-9]" "$T/server.log" | tail -1 | awk '{print $3}')"
[ "$pack_ok" = 1 ] && [ "${have:-0}" -gt 0 ] && [ "$r" = "range=$have" ] && same "$(P cut)" p090 >/dev/null && ok "killed at $have bytes: pack untouched, next start carried on from that byte and installed" || bad "cut + resume (size after the kill $have, resumed from $r, pack untouched $pack_ok; requests: $(grep " $Z9 " "$T/server.log" | tr '\n' ';'))" "$T/cut.log"
# --- 6. a killed launcher at every point of build, check and switch; the next start finishes or undoes it
CASE=crash; links "$E1"; cbad=""; n=0
for pt in download copy clone apply verify marker prev switch switched cleanup; do
    rm -rf "$T/sup-crash" "$T/crash.log"; run crash p080 UA_PACKPATCH_CRASH=$pt
    grep -q "test crash at $pt" "$T/crash.log" || { cbad="$cbad $pt:nocrash"; continue; }; n=$((n + 1))
    run crash - UA_PACKPATCH_AUTO=later
    case $pt in prev|switch|switched|cleanup) want=p081 ;; *) want=p080 ;; esac
    same "$(P crash)" $want >/dev/null && grep -q 'unsafe=0 left= *$' <(grep RESULT "$T/crash.log" | tail -1) || cbad="$cbad $pt"
done
[ -z "$cbad" ] && [ $n = 10 ] && ok "killed at each of 10 points (download, copy, clone, apply, verify, marker, prev, switch, switched, cleanup): next start has exactly 0.8.0 (before the switch) or 0.8.1 (from the first rename on), no leftovers" || bad "crash points:$cbad (n=$n)" "$T/crash.log"
CASE=crash2; links "$E1"; run crash2 p080 UA_PACKPATCH_CRASH=prev; rm -f "$T/sup-crash2/reforge-pack.switch"; run crash2 - UA_PACKPATCH_AUTO=later
same "$(P crash2)" p080 >/dev/null && grep -q 'previous pack was put back' "$T/crash2.log" && clean crash2 && ok "killed between the renames with no checked mark: the previous pack goes back" || bad "put back" "$T/crash2.log"
CASE=again; links "$E1"; run again p080 UA_PACKPATCH_CRASH=verify; run again -
same "$(P again)" p081 >/dev/null && clean again && ok "after a kill during the check: the next start offers it again and installs it" || bad "again after crash" "$T/again.log"
# --- 7. locks
CASE=lk1; links "$E1"; cpk "$T/p080" "$(P lk1)"; hp=$(holder "$T/sup-lk1/reforge-pack.use.lock" sh)
run lk1 -; kill $hp 2>/dev/null
same "$(P lk1)" p080 >/dev/null && grep -q 'another copy of UA Reforged is running; not now' "$T/lk1.log" && clean lk1 \
    && ok "another copy is playing (use lock shared): new pack built and checked, not switched, deleted; live pack untouched" || bad "playing copy" "$T/lk1.log"
CASE=lk2; links "$E1"; cpk "$T/p080" "$(P lk2)"; hp=$(holder "$T/sup-lk2/reforge-pack.update.lock" ex); n0=$(reqs $Z1)
run lk2 -; kill $hp 2>/dev/null
same "$(P lk2)" p080 >/dev/null && grep -q 'holds the pack; no update this start' "$T/lk2.log" && [ "$(reqs $Z1)" = "$n0" ] && grep -q 'unsafe=0' "$T/lk2.log" && ok "another copy holds the update lock: no update, no request, pack used" || bad "update lock busy" "$T/lk2.log"
CASE=lk3; links "$E1"; cpk "$T/p080" "$(P lk3)"; hp=$(holder "$T/sup-lk3/reforge-pack.use.lock" ex)
run lk3 -; kill $hp 2>/dev/null
grep -q 'switching the pack; not used this start' "$T/lk3.log" && grep -q 'unsafe=1' "$T/lk3.log" && same "$(P lk3)" p080 >/dev/null && ok "another copy is switching the pack: this start does not use it, changes nothing" || bad "switch in progress" "$T/lk3.log"
CASE=lk4; links "$E1"; run lk4 p080 UA_PACKPATCH_CRASH=prev; hp=$(holder "$T/sup-lk4/reforge-pack.use.lock" sh); run lk4 - UA_PACKPATCH_AUTO=later; kill $hp 2>/dev/null
n1=$(grep -c 'finished once no other copy' "$T/lk4.log"); run lk4 - UA_PACKPATCH_AUTO=later
[ "$n1" -ge 1 ] && same "$(P lk4)" p081 >/dev/null && clean lk4 && ok "an unfinished switch is only repaired when no other copy runs; then finished" || bad "repair waits for players" "$T/lk4.log"
# --- 8. the installed pack is checked file by file (it does not need to be trusted)
CASE=mod; links "$E1"; cpk "$T/p080" "$(P mod)"; printf 'modded' > "$(P mod)/hd-models/keep.png"; run mod -
grep -q "not installed - the installed pack's files are not the ones this update starts from" "$T/mod.log" && [ "$(cat "$(P mod)/hd-models/keep.png")" = modded ] && clean mod && [ "$(cat "$T/sup-mod/pack-patch-failed.txt")" = 0.8.1 ] \
    && ok "an unchanged file of the installed pack differs: nothing switched, new folder deleted, live pack untouched" || bad "modded unchanged file" "$T/mod.log"
: > "$T/mod.log"; run mod -; grep -q 'did not check out on this computer before; not offered again' "$T/mod.log" && ! grep -q 'test answer' "$T/mod.log" && ok "...and that version is not offered again" || bad "not offered again" "$T/mod.log"
CASE=modc; links "$E1"; cpk "$T/p080" "$(P modc)"; printf 'modded' > "$(P modc)/hd-models/sub/deep.obj"; run modc -
same "$(P modc)" p081 >/dev/null && ok "a changed file the patch replaces anyway: the result is exactly 0.8.1" || bad "modded changed file" "$T/modc.log"
CASE=miss; links "$E1"; cpk "$T/p080" "$(P miss)"; rm -f "${T:?}/sup-miss/reforge-pack/ui/menu.png"; run miss -
grep -q "files are not the ones this update starts from (ui/menu.png" "$T/miss.log" && clean miss && ok "a file of the installed pack is missing: refused, live pack untouched" || bad "missing file" "$T/miss.log"
# --- 9. topology and names
for mode in hard sym copy; do
    CASE=topo-$mode; links "$(sign $Z3 0.8.0 0.8.3 ok)"; cpk "$T/p080" "$(P topo-$mode)"; Q="$(P topo-$mode)"
    for a in hd-models/B_atlas.png hd-models/Af.mtl hd-textures/set2/keep.png; do
        t="$(awk -F'\t' -v a="$a" '$1 == a { print $2 }' "$Q/LINKS.tsv")"; rm -f "${Q:?}/${a:?}"
        case $mode in hard) ln "$Q/$t" "$Q/$a" ;; sym) up="$(dirname "$a" | sed -e 's#[^/][^/]*#..#g')"; ln -s "$up/$t" "$Q/$a" ;; copy) cp "$Q/$t" "$Q/$a" ;; esac
    done
    run topo-$mode -
    same "$Q" p083 >/dev/null && clean topo-$mode && ok "canonical file moved, alias retargeted (installed with $mode links): result exactly 0.8.3" || bad "topology ($mode)" "$T/topo-$mode.log"
done
CASE=case; links "$(sign $Z4 0.8.0 0.8.4 ok)"; run case p080
same "$(P case)" p08c >/dev/null && ls "$(P case)/hd-models" | grep -qx Keep.png && ok "case-only rename (keep.png -> Keep.png): result exactly 0.8.4" || bad "case-only rename" "$T/case.log"
python3 -I "$ROOT/tools/make-pack-patch.py" "$T/p080" "$T/p08d" "$T/srv-d" --from 0.8.0 --to 0.8.5 --label 0.8.5 > "$T/dev.out" 2>&1
[ $? -ne 0 ] && grep -q 'would refuse: hd-models/aux.obj' "$T/dev.out" && ok "builder refuses a Windows device name (hd-models/aux.obj)" || bad "device name: $(cat "$T/dev.out")"
# --- 10. containment
mkevil; ev=""
for v in 5 6 7 8; do
    CASE=evil$v; links "$(sign UA-Reforged-pack-patch-0.8.0-to-0.8.$v.zip 0.8.0 0.8.$v ok)"; run evil$v p080
    same "$(P evil$v)" p080 >/dev/null && [ ! -e "$T/sup-evil$v/escape.txt" ] && [ ! -e /tmp/ua-escape.txt ] && grep -q 'not installed - the pack update' "$T/evil$v.log" && clean evil$v || ev="$ev $v"
done
[ -z "$ev" ] && ok "signed patches with a ../ step, a link member, a member outside files/, a device name: refused before anything is built" || bad "containment:$ev" "$T/evil${ev##* }.log"
CASE=plink; links "$E1"; cpk "$T/p080" "$(P plink)"; mkdir -p "$T/outside"; mv "$(P plink)/hd-models/sub" "$T/outside/sub"; ln -s "$T/outside/sub" "$(P plink)/hd-models/sub"
run plink -; grep -q 'a pack folder is a symbolic link; no updates' "$T/plink.log" && [ "$(cat "$T/outside/sub/deep.obj")" = "deep v1" ] && clean plink && ok "a pack folder that links elsewhere: no update, nothing touched" || bad "linked folder" "$T/plink.log"
CASE=proot; links "$E1"; cpk "$T/p080" "$T/elsewhere-pack"; mkdir -p "$T/sup-proot"; ln -s "$T/elsewhere-pack" "$(P proot)"; run proot -
grep -q 'a pack folder is a symbolic link; no updates' "$T/proot.log" && same "$T/elsewhere-pack" p080 >/dev/null && ok "the pack folder itself is a link: no update" || bad "pack root link" "$T/proot.log"
# --- 11. limits and redirects
CASE=huge; links "$(sign $Z1 0.8.0 0.8.1 huge)"; run huge p080
same "$(P huge)" p080 >/dev/null && grep -q 'not installed - the file on the server is far too big' "$T/huge.log" && [ ! -e "$T/sup-huge/partial-downloads/$Z1.part" ] \
    && ok "server ignores the range and sends 20 MB more without a length: the download stopped at the signed size, refused" || bad "oversized stream" "$T/huge.log"
CASE=redir; links "$(sign $Z1 0.8.0 0.8.1 redir)"; run redir p080
same "$(P redir)" p080 >/dev/null && grep -q 'the server answered HTTP 302 instead of the file' "$T/redir.log" && [ "$(tail -1 "$T/server.log" | cut -d' ' -f1)" = redir ] \
    && ok "redirect (to http): not followed (no request to its target), refused" || bad "redirect" "$T/redir.log"
CASE=ro; links "$E1"; cpk "$T/p080" "$(P ro)"; n0=$(reqs $Z1); chmod a-w "$T/sup-ro"; run ro -; chmod u+w "$T/sup-ro"
same "$(P ro)" p080 >/dev/null && [ "$(reqs $Z1)" = "$n0" ] && ! grep -q 'test answer' "$T/ro.log" && ok "the pack's folder is read-only: nothing downloaded, no question" || bad "read-only" "$T/ro.log"
# --- 12. answers
CASE=ans; links "$E1"; run ans p080 UA_PACKPATCH_AUTO=later; run ans - UA_PACKPATCH_AUTO=skip; run ans - UA_PACKPATCH_AUTO=update
if same "$(P ans)" p080 >/dev/null && grep -q 'pack patch: later' "$T/ans.log" && grep -q 'not asking again for 0.8.1' "$T/ans.log" && grep -q 'is out; not asking (skipped)' "$T/ans.log"; then
    links "$E2" "$E1"; run ans -; same "$(P ans)" p082 >/dev/null && ok "Later asks again; Don't ask again stays quiet for 0.8.1; 0.8.2 asks again" || bad "answers: newer" "$T/ans.log"
else bad "answers" "$T/ans.log"; fi
# --- 13. malformed pack_patches: only that field is dropped (links.json still accepted)
BIG=1$(printf '0%.0s' $(seq 300))
mal=0
for x in '"x"' '[]' '[1]' '[{"from":"0.8"}]' "[$(sed 's/"to": "0.8.1"/"to": "a"/' <<< "$E1")]" "[$(sed 's#"url": "http://127.0.0.1:[0-9]*/ok/#"url": "https://evil.example/#' <<< "$E1")]" \
         "[$(sed 's#/ok/UA-Reforged-pack-patch-0.8.0-to-0.8.1.zip#/ok/other.zip#' <<< "$E1")]" "[$(sed 's/"bytes": [0-9]*/"bytes": -1/' <<< "$E1")]" \
         "[$(sed 's/"sig": "/"sig": "!/' <<< "$E1")]" "[$(sed 's#"url": "http://127.0.0.1:[0-9]*/#"url": "http://127.0.0.1/#' <<< "$E1")]" "[$(sed 's/"bytes": [0-9]*/"bytes": 1e309/' <<< "$E1")]" \
         "[$(sed "s/\"bytes\": [0-9]*/\"bytes\": $BIG/" <<< "$E1")]"; do
    printf '{"help_url": "https://uareforged.pages.dev/x", "pack_patches": %s}\n' "$x" > "$T/mal.json"
    o="$(validate "$NEWV" "$T/mal.json" "$ALLOW" 1)"
    if grep -q '^pack_patches_ignored' <<< "$o" && grep -q '^help_url' <<< "$o" && ! grep -q '^pack_patch	' <<< "$o"; then mal=$((mal + 1)); else echo "     | $x -> $o"; fi
done
[ $mal = 12 ] && ok "12 malformed pack_patches (also 1e309 and a 301-digit number): only the field dropped, the rest accepted" || bad "malformed ($mal/12)"
printf '{"pack_patches": [%s]}\n' "$E1" > "$T/https.json"; sed -i.bak "s#http://127.0.0.1:$PORT/ok/#https://pub-9574664f67b04217aa2ca93f509638ad.r2.dev/pack/#" "$T/https.json"
o="$(validate "$NEWV" "$T/https.json" "$ALLOW" 0)"
grep -q "^pack_patch	0.8.0	0.8.1	$Z1	https://pub-9574664f67b04217aa2ca93f509638ad.r2.dev/pack/$Z1	" <<< "$o" && ok "release host url accepted (no local http)" || bad "release url: $o"
o="$(validate "$NEWV" "$T/links-match.json" "$ALLOW" 0)"
grep -q '^pack_patches_ignored' <<< "$o" && ok "127.0.0.1 only with the test switch" || bad "local url without switch: $o"
# --- 14. not enough space on the pack's own disk (macOS: a 4 MB disk image holds the pack)
if [ "$PLAT" = mac ] && command -v hdiutil >/dev/null; then
    python3 -I - "$T" <<'PY'
import hashlib, os, sys, shutil
T = sys.argv[1]; shutil.copytree(T + '/p080', T + '/p0zz', symlinks=True)
os.makedirs(T + '/p0zz/hd-fmv', exist_ok=True); open(T + '/p0zz/hd-fmv/zeros.bin', 'wb').write(b'\0' * 12000000)
m = open(T + '/p0zz/MANIFEST.tsv', 'rb').read().decode()
m += 'hd-fmv/zeros.bin\t12000000\t%s\tx\tg\tfile\ts\n' % hashlib.sha256(b'\0' * 12000000).hexdigest()
open(T + '/p0zz/MANIFEST.tsv', 'wb').write(m.encode()); open(T + '/p0zz/PACK-VERSION', 'wb').write(b'0.8.9\n')
PY
    mkpatch p080 p0zz 0.8.0 0.8.9
    if hdiutil create -quiet -size 4m -fs HFS+ -volname uapp "$T/small.dmg" && DMG_MNT="$T/mnt" && mkdir -p "$DMG_MNT" && hdiutil attach -quiet -nobrowse -mountpoint "$DMG_MNT" "$T/small.dmg"; then
        CASE=full; links "$(sign UA-Reforged-pack-patch-0.8.0-to-0.8.9.zip 0.8.0 0.8.9 ok)"
        mkdir -p "$DMG_MNT/sup"; cpk "$T/p080" "$DMG_MNT/sup/reforge-pack"
        SUPOVR="$DMG_MNT/sup" run full -
        same "$DMG_MNT/sup/reforge-pack" p080 >/dev/null && grep -qE 'not installed - there is not enough free disk space' "$T/full.log" && [ ! -e "$DMG_MNT/sup/reforge-pack.next" ] \
            && ok "12 MB of new files, 4 MB disk: refused before building (space on the pack's own disk), pack untouched" || bad "disk full" "$T/full.log"
        hdiutil detach -quiet "$DMG_MNT"; DMG_MNT=""
    else echo "skip disk full: no disk image"; fi
fi

# --- 17. released validators: the same output with and without pack_patches (they read only the keys they know)
olds=()
if [ -n "$OLD" ]; then for f in "$OLD"/links-*."$EXT"; do [ -f "$f" ] && olds+=("$f"); done
elif git -C "$ROOT" rev-parse -q --verify v0.8.0 >/dev/null 2>&1; then
    for v in v0.8.0 v0.8.3 v0.8.4 v0.8.5; do git -C "$ROOT" show "$v:$VPATH" > "$T/links-$v.$EXT" 2>/dev/null && olds+=("$T/links-$v.$EXT"); done
fi
if [ ${#olds[@]} -gt 0 ]; then
    base='{"pack_url": "https://pub-9574664f67b04217aa2ca93f509638ad.r2.dev/pack/", "help_url": "https://uareforged.pages.dev/downloads/#nogame-h", "quest_parts": [1], "latest": {"mac": {"version": "0.8.6", "url": "https://uareforged.pages.dev/downloads/"}}'
    printf '%s}\n' "$base" > "$T/v-plain.json"
    printf '%s, "pack_patches": [%s]}\n' "$base" "$(sed "s#http://127.0.0.1:$PORT/ok/#https://pub-9574664f67b04217aa2ca93f509638ad.r2.dev/pack/#" <<< "$E1")" > "$T/v-good.json"
    printf '%s, "pack_patches": "junk"}\n' "$base" > "$T/v-junk.json"
    printf '%s, "pack_patches": [{"from": 1, "future": {"a": [1, 2]}}, null]}\n' "$base" > "$T/v-odd.json"
    for f in "${olds[@]}"; do
        same_out=1; ref="$(validate "$f" "$T/v-plain.json" "$ALLOW" 0; echo "rc=$?")"
        for j in good junk odd; do [ "$(validate "$f" "$T/v-$j.json" "$ALLOW" 0; echo "rc=$?")" = "$ref" ] || same_out=0; done
        grep -q 'rc=0' <<< "$ref" && [ $same_out = 1 ] && ok "released $(basename "$f"): accepts links.json with pack_patches (good, junk, odd), identical output" \
            || bad "released $(basename "$f") output changed"
    done
else echo "skip released validators: no --old and no git tags"; fi

echo "pack patch tests ($PLAT): $PASS passed, $FAIL failed"
[ $FAIL = 0 ]
