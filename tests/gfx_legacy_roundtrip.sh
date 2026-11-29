#!/bin/bash
# 0.8.6 <-> 0.8.5 graphics settings round trip with the REAL released writer: builds v0.8.5's src/gfxsettings.cpp
# (from the tag, engine calls stubbed by tests/legacy/stubs) into a tool that opens SAVE/gfx.txt and saves it as
# 0.8.5 does, then runs tests/gfx_look_test.cpp with that tool (its legacy round-trip cases).
#   tests/gfx_legacy_roundtrip.sh [tag]   (default v0.8.5; the tag must be fetched)
set -eu
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TAG="${1:-v0.8.5}"
T="$(mktemp -d "${TMPDIR:-/tmp}/ua-gfx-legacy.XXXXXX")"; trap 'rm -rf "$T"' EXIT
mkdir -p "$T/legacy"
git -C "$ROOT" show "$TAG:src/gfxsettings.cpp" > "$T/legacy/gfxsettings.cpp"
git -C "$ROOT" show "$TAG:src/gfxsettings.h" > "$T/legacy/gfxsettings.h"
cp -R "$ROOT/tests/legacy/stubs/." "$T/legacy/"
c++ -std=c++14 -w -I"$T/legacy" "$ROOT/tests/legacy/gfx_legacy_tool.cpp" "$T/legacy/gfxsettings.cpp" -o "$T/gfx_legacy_tool"
c++ -std=c++14 -Wall -DGFX_SETTINGS_TEST -I"$ROOT/src" "$ROOT/tests/gfx_look_test.cpp" "$ROOT/src/gfx_look.cpp" \
    "$ROOT/src/gfxsettings.cpp" "$ROOT/src/save_safety.cpp" -o "$T/gfx_look_test"
(cd "$T" && ./gfx_look_test "$T/gfx_legacy_tool")
