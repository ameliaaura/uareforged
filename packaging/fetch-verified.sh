#!/bin/bash
# Shared by the macOS and Linux builds. Only a complete, checked download becomes a cache entry.
dependency_digest() {
    if command -v sha256sum >/dev/null; then sha256sum < "$1"
    else shasum -a 256 < "$1"; fi
}

fetch_verified() (
    local url="$1" file="$2" expected="$3" tmp got
    if [ -f "$file" ]; then
        got=$(dependency_digest "$file") || exit 1
        [ "${got%% *}" != "$expected" ] || exit 0
        echo "Replacing damaged cached file: ${file##*/}" >&2
    fi
    tmp=$(mktemp "$file.part.XXXXXX") || exit 1
    trap 'rm -f "$tmp"' EXIT
    trap 'exit 1' HUP INT TERM
    curl -fsSL --retry 6 --retry-delay 10 --retry-all-errors --connect-timeout 20 -o "$tmp" "$url" || exit 1
    got=$(dependency_digest "$tmp") || exit 1
    if [ "${got%% *}" != "$expected" ]; then
        echo "SHA-256 mismatch for ${file##*/}: ${got%% *}" >&2
        exit 1
    fi
    mv -f "$tmp" "$file"
)
