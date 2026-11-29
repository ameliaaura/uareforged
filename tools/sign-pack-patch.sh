#!/bin/bash
# UA Reforged - sign a Reforge pack update (tools/make-pack-patch.py) for links.json "pack_patches" (release time, on the
# release machine only).
#
#   tools/sign-pack-patch.sh --key-cmd '<command that prints the PEM private key>' <patch zip> <from> <to> <url>
#
# Writes a small manifest ("UA Reforged pack patch 3", name, from, to, bytes, sha256, base_manifest, target_manifest) and an ECDSA P-256 / SHA-256
# signature over it with the update key (the same key as the one-click update; the first manifest line keeps the two
# kinds apart), and prints the entry for links.json "pack_patches":
#   {"from": "0.8.0", "to": "0.8.1", "name": "...", "url": "...", "bytes": N, "sha256": "...", "manifest": "...", "sig": "..."}
# Also writes <zip>.patch.json (the same entry). The private key comes from --key-cmd through a pipe: never on disk, never
# on a command line. The key must be the release key (downloads.txt update_key) or the test key
# (tests/launcher/update-key-test.txt); UA_SIGN_ANY_KEY=1 also allows another key (test runs that make their own).
set -euo pipefail
KEYCMD=""
[ "${1:-}" = --key-cmd ] && { KEYCMD="$2"; shift 2; }
[ $# = 4 ] && [ -n "$KEYCMD" ] || { sed -n '5p' "$0"; exit 2; }
FILE="$1" FROM="$2" TO="$3" URL="$4"
[ -f "$FILE" ] || { echo "no such file: $FILE" >&2; exit 2; }
for v in "$FROM" "$TO"; do [[ "$v" =~ ^[0-9]{1,6}(\.[0-9]{1,6}){1,3}$ ]] || { echo "bad version: $v" >&2; exit 2; }; done
NAME="$(basename "$FILE")"
[[ "$NAME" =~ ^[A-Za-z0-9._-]{1,100}\.zip$ ]] || { echo "file name must be plain and end in .zip" >&2; exit 2; }
[ "${URL##*/}" = "$NAME" ] || { echo "the url must end in /$NAME" >&2; exit 2; }
OSSL=/usr/bin/openssl; command -v "$OSSL" >/dev/null || OSSL=openssl
T="$(mktemp -d "${TMPDIR:-/tmp}/ua-sign.XXXXXX")"; trap 'rm -rf "$T"' EXIT
BYTES=$(wc -c < "$FILE" | tr -d ' ')
SHA=$( (shasum -a 256 "$FILE" 2>/dev/null || sha256sum "$FILE") | cut -d' ' -f1)
# the zip's PATCH.tsv must be well formed and say exactly these versions (the same rules as the launchers), so a
# signed manifest can never point at another step; its base/target identities go into the manifest
IDS="$(python3 -I - "$FILE" "$FROM" "$TO" <<'PY'
import re, sys, zipfile
zf, frm, to = sys.argv[1:4]
v = lambda s: tuple(int(x) for x in s.split('.'))
lines = zipfile.ZipFile(zf).read('PATCH.tsv').decode('utf-8').split('\n')
if lines[0] != 'UA Reforged pack patch 3': sys.exit('PATCH.tsv: not "UA Reforged pack patch 3"')
meta = {}
for l in lines[1:]:
    c = l.split('\t')
    if c[0] in ('from', 'to', 'version', 'base_manifest', 'target_manifest'):
        if c[0] in meta or len(c) != 2: sys.exit('PATCH.tsv: %s twice or malformed' % c[0])
        meta[c[0]] = c[1]
for k in ('from', 'to', 'version', 'base_manifest', 'target_manifest'):
    if k not in meta: sys.exit('PATCH.tsv: no ' + k)
if meta['from'] != frm or meta['to'] != to: sys.exit('PATCH.tsv is %s -> %s, not %s -> %s' % (meta['from'], meta['to'], frm, to))
if v(to) <= v(frm): sys.exit('not a step forward')
for k in ('base_manifest', 'target_manifest'):
    if not re.fullmatch(r'[0-9a-f]{64}', meta[k]): sys.exit('PATCH.tsv: bad ' + k)
print(meta['base_manifest'] + ' ' + meta['target_manifest'])
PY
)" || { echo "refused: the zip's PATCH.tsv" >&2; exit 2; }
read -r BASEM TARGM <<< "$IDS"
printf 'UA Reforged pack patch 3\nname\t%s\nfrom\t%s\nto\t%s\nbytes\t%s\nsha256\t%s\nbase_manifest\t%s\ntarget_manifest\t%s\n' \
    "$NAME" "$FROM" "$TO" "$BYTES" "$SHA" "$BASEM" "$TARGM" > "$T/manifest"
bash -c "$KEYCMD" | "$OSSL" dgst -sha256 -sign /dev/stdin -out "$T/sig" "$T/manifest"
bash -c "$KEYCMD" | "$OSSL" pkey -pubout -out "$T/pub.pem"
"$OSSL" dgst -sha256 -verify "$T/pub.pem" -signature "$T/sig" "$T/manifest" >/dev/null
PUB=$(grep -v -- '-----' "$T/pub.pem" | tr -d '\n')
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
which=""
grep -q "^update_key	$PUB\$" "$ROOT/packaging/macos/downloads.txt" && which="release key"
[ "$PUB" = "$(tr -d '\n' < "$ROOT/tests/launcher/update-key-test.txt")" ] && which="TEST key (only test-hook builds accept it)"
[ -z "$which" ] && [ -n "${UA_SIGN_ANY_KEY:-}" ] && which="other key $PUB (only builds that carry it accept it)"
[ -n "$which" ] || { echo "the key is neither the release key nor the test key" >&2; exit 1; }
MAN=$("$OSSL" base64 -A -in "$T/manifest"); SIG=$("$OSSL" base64 -A -in "$T/sig")
JSON=$(printf '{"from": "%s", "to": "%s", "name": "%s", "url": "%s", "bytes": %s, "sha256": "%s", "manifest": "%s", "sig": "%s"}' \
    "$FROM" "$TO" "$NAME" "$URL" "$BYTES" "$SHA" "$MAN" "$SIG")
printf '%s\n' "$JSON" > "$FILE.patch.json"
echo "signed with the $which: $NAME $FROM -> $TO $BYTES bytes sha256 $SHA" >&2
printf '%s\n' "$JSON"
