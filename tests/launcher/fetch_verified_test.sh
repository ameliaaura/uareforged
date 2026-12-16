#!/bin/bash
# No network. The fake curl writes the same bytes on success and failure.
set -euo pipefail
. "$(dirname "$0")/../../packaging/fetch-verified.sh"
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
file="$dir/a file.tar"
sha=ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad
curl() {
    while [ "$1" != -o ]; do shift; done
    printf '%s' "$body" > "$2"
    echo request >> "$dir/log"
    return "$status"
}
body=abc status=1
if fetch_verified test "$file" "$sha"; then exit 1; fi
[ ! -e "$file" ]
body=bad status=0
if fetch_verified test "$file" "$sha"; then exit 1; fi
[ ! -e "$file" ]
printf partial > "$file"
body=abc
fetch_verified test "$file" "$sha"
[ "$(cat "$file")" = abc ]
status=1
fetch_verified test "$file" "$sha"
[ "$(wc -l < "$dir/log")" -eq 3 ]
[ -z "$(find "$dir" -name '*.part.*')" ]
echo "fetch_verified_test: failed transfer, wrong digest, cache repair and reuse passed"
