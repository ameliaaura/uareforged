#!/bin/bash
# Check that a finished package holds every licence and notice file it must ship.
#
#   packaging/check-notices.sh <notices.txt> <file-list> <label> [<package-dir>]
#
# <notices.txt>: one path per line, relative to the package's top folder ('#' starts a comment).
# <file-list>:   every file in the package, one path per line, relative to the same top folder (made by the build
#                script from the stage folder, `zipinfo -1`, `tar -t` or 7-Zip).
# <package-dir>: the package's top folder on disk (optional). When given, every listed licence text (a file under a
#                licenses/ or licences/ folder, or named LICENSE*, LICENCE*, COPYING* or NOTICE*; not *.sha256) is also
#                read: one smaller than 200 bytes, or one of at most two lines that only points to a web page
#                ("... see https://..."), is a stand-in and fails the check. A licence that asks for its text in every
#                copy is not met by a link. One exception: an upstream pointer file (at most three lines, no web
#                address, "see [the] file NAME") passes when NAME, or NAME with an extension, sits in the same folder
#                and is itself a real text (some MSYS2 packages ship "see file COPYING.LIB" next to COPYING.LIB).
# Exit 0: all present (and real). Exit 1: names every missing file and every stand-in. The build scripts stop on 1,
# so a licence can no longer drop out of a package, or be replaced by a link, without the build failing.
set -euo pipefail
[ $# -eq 3 ] || [ $# -eq 4 ] || { echo "usage: $0 <notices.txt> <file-list> <label> [<package-dir>]" >&2; exit 2; }
list="$1" files="$2" label="$3" dir="${4:-}"
[ -z "$dir" ] || [ -d "$dir" ] || { echo "ERROR: package folder $dir is missing" >&2; exit 1; }
bad=0
# short_or_link <file>: true when the file is a short line or a link to a web page, not a licence text
short_or_link() {
    [ "$(wc -c < "$1")" -lt 200 ] && return 0
    awk 'NF { n++ } /see https?:\/\// { link = 1 } END { exit !(n <= 2 && link) }' "$1"
}
# pointer_target <file>: prints the file a short upstream pointer file names, when that file (or the name with an
# extension) sits in the same folder and is a real text; prints nothing otherwise
pointer_target() {
    local name t
    awk 'NF { n++ } /:\/\// { url = 1 } END { exit !(n <= 3 && !url) }' "$1" || return 0
    name="$(tr '\n' ' ' < "$1" | sed -n 's/.*[Ss]ee \(the \)\{0,1\}file \([A-Za-z0-9_][A-Za-z0-9_.+-]*\).*/\2/p' | sed 's/\.*$//')"
    [ -n "$name" ] || return 0
    for t in "$(dirname "$1")/$name" "$(dirname "$1")/$name".*; do
        if [ -f "$t" ] && [ "$t" != "$1" ] && ! short_or_link "$t"; then echo "$t"; return 0; fi
    done
}
# stand_in <file>: true when the file is not a licence text but a short line or a link to one (a pointer file whose
# target ships beside it is not a stand-in)
stand_in() {
    short_or_link "$1" || return 1
    [ -z "$(pointer_target "$1")" ]
}
[ -s "$list" ] || { echo "ERROR: notice list $list is missing or empty" >&2; exit 1; }
[ -f "$files" ] || { echo "ERROR: file list $files is missing" >&2; exit 1; }
want=0 miss=0
while IFS= read -r line || [ -n "$line" ]; do
    line="${line%%#*}"; line="${line%"${line##*[![:space:]]}"}"; line="${line#"${line%%[![:space:]]*}"}"
    [ -n "$line" ] || continue
    want=$((want + 1))
    if ! awk -v p="$line" '$0 == p { found = 1; exit } END { exit !found }' "$files"; then
        echo "ERROR: $label: licence/notice file missing: $line" >&2
        miss=$((miss + 1))
    elif [ -n "$dir" ]; then
        case "$line" in
            *.sha256) ;;
            licenses/*|*/licenses/*|licences/*|*/licences/*|LICENSE*|*/LICENSE*|LICENCE*|*/LICENCE*|COPYING*|*/COPYING*|NOTICE*|*/NOTICE*)
                if [ ! -f "$dir/$line" ]; then
                    echo "ERROR: $label: licence/notice file not readable: $line" >&2; bad=$((bad + 1))
                elif stand_in "$dir/$line"; then
                    echo "ERROR: $label: licence/notice file is a stand-in, not the licence text ($(wc -c < "$dir/$line" | tr -d ' ') bytes): $line" >&2
                    bad=$((bad + 1))
                fi ;;
        esac
    fi
done < "$list"
[ "$want" -gt 0 ] || { echo "ERROR: notice list $list names no files" >&2; exit 1; }
if [ "$miss" -gt 0 ]; then
    echo "ERROR: $label: $miss of $want licence/notice files missing (list: $(basename "$(dirname "$list")")/$(basename "$list"))" >&2
    exit 1
fi
if [ "$bad" -gt 0 ]; then
    echo "ERROR: $label: $bad licence/notice files are not real licence texts" >&2
    exit 1
fi
if [ -n "$dir" ]; then echo "$label: all $want licence/notice files present, the licence texts are real texts"
else echo "$label: all $want licence/notice files present"; fi
