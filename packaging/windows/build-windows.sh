#!/bin/bash
# UA Reforged - Windows (x64) build, cross-compiled on a Mac: the NSIS installer and a zip.
#
#   packaging/windows/build-windows.sh [all|deps|engine|stage|installer|zip] [out dir]
#
# Route: Homebrew mingw-w64 (UCRT) against MSYS2 ucrt64 binary packages + FFmpeg 8.1.2 built from its release source
# (fetch-deps.py), then NSIS (Homebrew makensis). Needs: brew install mingw-w64 makensis cmake zstd nasm.
# Output (default build/windows): UA-Reforged-<version>-Windows-Setup.exe, UA-Reforged-<version>-Windows-x64.zip
# (+ .sha256). NO game data goes in: the launcher asks for the player's own folder or fetches the community
# package from the Metropolis Dawn community on the player's PC.
# UA_WIN_DEPS=<dir> reuses a dependency folder (sysroot/ + cache/) instead of fetching one.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
. "$ROOT/packaging/release-id.sh"   # one build identity for every platform of a release
PKG="$ROOT/packaging/windows"
STEP="${1:-all}"
OUT="${2:-$ROOT/build/windows}"
mkdir -p "$OUT"; OUT="$(cd "$OUT" && pwd)"
DEPS="${UA_WIN_DEPS:-$OUT/deps}"
SYSROOT="$DEPS/sysroot"
EBUILD="$OUT/engine-build"
STAGE="$OUT/stage/UA Reforged"
GEN="$OUT/stage-gen"
# the desktop version (version.h also holds the Quest app's, first, under UA_VR_NEWLOOK)
VERSION="$(sed -n 's/.*PortVersion *= *"\([^"]*\)".*/\1/p' "$ROOT/src/version.h" | tail -1)"
SOURCE_URL="https://github.com/ameliaaura/uareforged"   # the public engine repository (GPL source offer)
FIXED_TIME="202611010000"   # every staged file and zip entry gets this time (touch -t format, UTC)
# build time written into the .exe headers: the source commit time (reproducible, and a real date rather than 0);
# without git (a source export) the fixed time above. SOURCE_DATE_EPOCH from the environment wins.
BUILD_EPOCH="${SOURCE_DATE_EPOCH:-$(git -C "$ROOT" log -1 --format=%ct 2>/dev/null || true)}"
[ -n "$BUILD_EPOCH" ] || BUILD_EPOCH="$(date -j -u -f %Y%m%d%H%M%S "${FIXED_TIME}00" +%s 2>/dev/null || date -u -d "${FIXED_TIME:0:8} ${FIXED_TIME:8:2}:${FIXED_TIME:10:2}:00" +%s)"
SETUP="$OUT/UA-Reforged-$VERSION-Windows-Setup.exe"
ZIP="$OUT/UA-Reforged-$VERSION-Windows-x64.zip"
OBJDUMP=x86_64-w64-mingw32-objdump
# the bundled DLLs of the FFmpeg built by fetch-deps.py (not from an MSYS2 package)
FFMPEG_DLLS='^(avcodec|avformat|avutil|swresample|swscale)-[0-9]+\.dll$'
FFMPEG_SHARE="$SYSROOT/share/ffmpeg-8.1.2"   # its licence text and build record (fetch-deps.py FFMPEG_SHARE)
# what an FFmpeg DLL may import besides Windows itself and the other FFmpeg DLLs: zlib (the bundled MSYS2 zlib1.dll,
# licence folder checked like every package) and the MinGW runtime DLLs the package already ships
FFMPEG_MAY_IMPORT='^(zlib1|libwinpthread-1|libgcc_s_seh-1)\.dll$'
# every licence and notice file the finished package must hold (checked on the stage, the zip and the installer)
NOTICES="$PKG/notices.txt"
# licence texts no bundled package carries (the MinGW-w64 runtime built into the programs; openal and libvorbis, MSYS2
# packages that ship none of their own), copied byte for byte from their upstream releases; listed in SHA256SUMS,
# copied to licenses/<folder>/ (see README.md there)
TEXTS="$PKG/licenses"
# the MinGW-w64 release whose runtime notices are in licenses/mingw-w64 (the cross compiler must be that release)
MINGW_RUNTIME="14.0.0"
# DLLs Windows itself provides. Anything else the engine needs must be bundled.
SYSTEM_DLLS='^(kernel32|user32|gdi32|opengl32|advapi32|shell32|ole32|oleaut32|winmm|imm32|version|setupapi|ws2_32|iphlpapi|dnsapi|bcrypt|bcryptprimitives|crypt32|ncrypt|secur32|shlwapi|dwmapi|cfgmgr32|hid|dinput8|xinput1_4|uxtheme|psapi|avrt|mfplat|mf|mfreadwrite|mfuuid|comdlg32|winhttp|powrprof|ntdll|userenv|dbghelp|msvcrt|ucrtbase|d3d9|d3d11|d3d12|dxgi|dxva2|evr|propsys|wintrust|rpcrt4|combase|d2d1|dwrite|msimg32|usp10|api-ms-win-.*)\.dll$'

log() { printf '\n=== %s\n' "$*"; }
die() { echo "ERROR: $*" >&2; exit 1; }
for t in x86_64-w64-mingw32-gcc x86_64-w64-mingw32-g++ x86_64-w64-mingw32-windres x86_64-w64-mingw32-strip makensis cmake zstd nasm; do
    command -v "$t" >/dev/null || die "missing tool: $t (brew install mingw-w64 makensis cmake zstd nasm)"
done
[ -n "$VERSION" ] || die "no PortVersion in src/version.h"
mingw="$(echo '#include <_mingw.h>' | x86_64-w64-mingw32-gcc -E -dM - | awk '$2 ~ /^__MINGW64_VERSION_(MAJOR|MINOR|BUGFIX)$/ { v[$2] = $3 } END { print v["__MINGW64_VERSION_MAJOR"] "." v["__MINGW64_VERSION_MINOR"] "." v["__MINGW64_VERSION_BUGFIX"] }')"
[ "$mingw" = "$MINGW_RUNTIME" ] || die "the cross compiler's MinGW-w64 runtime is '$mingw', the notices in packaging/windows/licenses/mingw-w64 are for $MINGW_RUNTIME: replace them with that release's"

deps() {
    # A reused sysroot must come from the current msys2.lock and FFmpeg source pin and configure line (fetch-deps.py --stamp).
    local want have=""
    want="$(python3 -I "$PKG/fetch-deps.py" --stamp)" || die "cannot read packaging/windows/msys2.lock"
    [ -f "$SYSROOT/.deps-stamp" ] && have="$(cat "$SYSROOT/.deps-stamp")"
    if [ ! -f "$SYSROOT/lib/pkgconfig/libavcodec.pc" ] || [ "$have" != "$want" ]; then
        log "deps: MSYS2 ucrt64 (msys2.lock) + FFmpeg 8.1.2 built from source (pinned) -> $DEPS"
        python3 -I "$PKG/fetch-deps.py" "$DEPS"
    fi
    grep -q '^Version: 62\.' "$SYSROOT/lib/pkgconfig/libavcodec.pc" || die "FFmpeg in the sysroot is not the 8.x API"
    [ -f "$FFMPEG_SHARE/COPYING.LGPLv2.1" ] && [ -f "$FFMPEG_SHARE/BUILD.txt" ] || die "no FFmpeg licence text or build record in $FFMPEG_SHARE"
}

engine() {
    deps
    log "engine: cross-compiling $(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo src)"
    export UA_WIN_SYSROOT="$SYSROOT" PKG_CONFIG_LIBDIR="$SYSROOT/lib/pkgconfig" PKG_CONFIG_PATH=""
    # no build-machine paths in the binaries
    local PMAP="-ffile-prefix-map=$ROOT=. -ffile-prefix-map=$(cd "$ROOT" && pwd -P)=. -ffile-prefix-map=$OUT=build -ffile-prefix-map=$(cd "$OUT" && pwd -P)=build -ffile-prefix-map=$SYSROOT=sysroot -ffile-prefix-map=$(cd "$SYSROOT" && pwd -P)=sysroot"
    # CMAKE_BUILD_TYPE as the Mac build (RelWithDebInfo); the debug info is stripped when the files are assembled
    cmake -S "$ROOT/src" -B "$EBUILD" -DCMAKE_BUILD_TYPE=RelWithDebInfo \
          -DCMAKE_TOOLCHAIN_FILE="$PKG/toolchain.cmake" "-DCMAKE_C_FLAGS=$PMAP" "-DCMAKE_CXX_FLAGS=$PMAP" \
          -DUA_BUILD_ID="$UA_BUILD_ID" -DUA_RELEASE_LABEL="$UA_RELEASE_LABEL" -DUA_TEST_HOOKS="${UA_TEST_HOOKS:-OFF}" >"$OUT/engine-configure.log"
    cmake --build "$EBUILD" -j "${JOBS:-6}" >"$OUT/engine-build.log" || { tail -30 "$OUT/engine-build.log"; die "engine build failed"; }
    [ -f "$EBUILD/UA_source.exe" ] || die "build produced no UA_source.exe"
    log "stub: UA Reforged.exe"
    local sb="$OUT/stub"; rm -rf "$sb"; mkdir -p "$sb"
    cp "$ROOT/svg/icon/icon.ico" "$sb/icon.ico"
    local v4; v4="$(echo "$VERSION.0.0.0" | cut -d. -f1-4)"
    sed "s/@VERSION_COMMA@/$(echo "$v4" | tr . ,)/g; s/@VERSION@/$VERSION/g" "$PKG/stub/stub.rc" > "$sb/stub.rc"
    sed "s/@VERSION_DOT4@/$v4/g" "$PKG/stub/stub.manifest" > "$sb/stub.manifest"
    ( cd "$sb" && x86_64-w64-mingw32-windres stub.rc -O coff -o stub.res.o )
    x86_64-w64-mingw32-gcc -municode -mwindows -O2 -s -Wall -Wl,--no-insert-timestamp $PMAP "$PKG/stub/launcher-stub.c" "$sb/stub.res.o" -o "$sb/UA Reforged.exe"
    python3 -I "$PKG/pe-stamp.py" "$sb/UA Reforged.exe" "$BUILD_EPOCH"
}

stage() {
    [ -f "$EBUILD/UA_source.exe" ] && [ -f "$OUT/stub/UA Reforged.exe" ] || die "no engine; run: $0 engine"
    log "stage: $STAGE"
    rm -rf "$OUT/stage" "$GEN"; mkdir -p "$STAGE/engine" "$STAGE/launcher" "$STAGE/licenses" "$GEN"
    local E="$STAGE/engine"
    cp "$OUT/stub/UA Reforged.exe" "$STAGE/UA Reforged.exe"
    x86_64-w64-mingw32-strip -o "$E/UA-Reforged-engine.exe" "$EBUILD/UA_source.exe"
    # strip writes the current time into the COFF header: put the build time back and fix the image checksum
    python3 -I "$PKG/pe-stamp.py" "$E/UA-Reforged-engine.exe" "$BUILD_EPOCH"

    # every non-system DLL the engine loads, recursively, from the sysroot
    local queue=("$E/UA-Reforged-engine.exe") seen=" " external=" " i=0 f dll lc src
    while [ $i -lt ${#queue[@]} ]; do
        f="${queue[$i]}"; i=$((i+1))
        for dll in $("$OBJDUMP" -p "$f" | awk '/DLL Name:/{print $3}'); do
            lc="$(echo "$dll" | tr 'A-Z' 'a-z')"
            case "$seen" in *" $lc "*) continue ;; esac
            seen="$seen$lc "
            src="$(find "$SYSROOT/bin" -maxdepth 1 -iname "$dll" | head -1)"
            if [ -n "$src" ]; then
                cp "$src" "$E/"; queue+=("$E/$(basename "$src")")
            else
                echo "$lc" | grep -Eq "$SYSTEM_DLLS" || die "$dll (needed by $(basename "$f")) is neither bundled nor a Windows system DLL"
                external="$external$lc "
            fi
        done
    done
    { echo "# DLL closure of UA-Reforged-engine.exe (generated by build-windows.sh)"
      echo "bundled: $(cd "$E" && ls *.dll | tr '\n' ' ')"
      echo "system:$external"; } > "$GEN/dll-report.txt"
    echo "bundled DLLs: $(cd "$E" && ls *.dll | wc -l | tr -d ' ')"
    ffmpeg_check

    # the engine's own read-only files (shaders, free fonts + their licences); no game data
    cp -R "$ROOT/res" "$ROOT/fonts" "$E/"
    find "$STAGE" -name '.DS_Store' -delete
    # launcher: the script, the downloads code and the addresses + pack checksum list (shared with the Mac app)
    cp "$PKG/launcher/UA-Reforged.ps1" "$PKG/launcher/downloads.ps1" "$PKG/launcher/quest.ps1" "$PKG/launcher/update.ps1" "$PKG/launcher/firewall.ps1" "$STAGE/launcher/"
    cp "$ROOT/packaging/macos/downloads.txt" "$STAGE/launcher/downloads.txt"
    printf '# this build (written by build-windows.sh; the new-version notice compares it with links.json "latest")\napp_version\t%s\n' "$VERSION" >> "$STAGE/launcher/downloads.txt"
    # test-hook builds only: also accept one-click updates signed with the test key (release builds never carry it)
    if [ "${UA_TEST_HOOKS:-OFF}" = ON ]; then
        printf '# TEST BUILD: updates signed with the test key are accepted too\nupdate_key_test\t%s\n' "$(tr -d '\n' < "$ROOT/tests/launcher/update-key-test.txt")" >> "$STAGE/launcher/downloads.txt"
    elif grep -q '^update_key_test' "$STAGE/launcher/downloads.txt"; then die "a release build must not accept the test update key"; fi
    LC_ALL=C grep -n '[^ -~	]' "$STAGE/launcher/"*.ps1 && die "the launcher scripts must be plain ASCII (Windows PowerShell 5.1)"

    # docs + licences
    sed "s/@VERSION@/$VERSION/g" "$PKG/README-Windows.txt" > "$STAGE/README-Windows.txt"
    cp "$ROOT/LICENSE" "$STAGE/LICENSE-engine-GPL-2.0.txt"
    cp "$ROOT/CREDITS.md" "$STAGE/CREDITS.md"
    cp "$ROOT/docs/ai-tuning.example.txt" "$STAGE/ai-tuning.example.txt"
    printf 'Source code (GNU GPL version 2) of this build of the UA Reforged engine, version %s:\n    %s\n' \
        "$VERSION" "$SOURCE_URL" > "$STAGE/SOURCE.txt"
    printf '\nSource code of FFmpeg %s (GNU LGPL version 2.1), unmodified, as built for this package:\n    %s\n    SHA-256 %s\nHow it was built: licenses/THIRD-PARTY.txt.\n' \
        8.1.2 "$(ffmpeg_build source)" "$(ffmpeg_build sha256)" >> "$STAGE/SOURCE.txt"
    cp "$ROOT/LICENSE" "$STAGE/licenses/UA-Reforged-engine-GPL-2.0.txt"
    cp "$FFMPEG_SHARE/COPYING.LGPLv2.1" "$STAGE/licenses/ffmpeg-8.1.2-LGPL-2.1.txt"
    third_party > "$STAGE/licenses/THIRD-PARTY.txt"
    cp "$ROOT/src/third_party/miniupnpc/LICENSE" "$STAGE/licenses/miniupnpc-2.3.3.txt"   # built into the engine (src/third_party)
    for l in "$SYSROOT/share/licenses/"*; do
        [ -d "$l" ] || continue
        case " $BUNDLED_PKGS " in *" $(basename "$l") "*) cp -R "$l" "$STAGE/licenses/" ;; esac
    done
    # licence texts only (some packages also put source files there)
    find "$STAGE/licenses" -type f \( -name '*.inc' -o -name '*.c' -o -name '*.h' -o -name '*.asm' \) -delete
    find "$STAGE/licenses" -type d -empty -delete
    # the committed texts of packages without a licence file of their own, after a checksum check
    ( cd "$TEXTS" && shasum -a 256 --strict -c SHA256SUMS >/dev/null ) || die "packaging/windows/licenses does not match its SHA256SUMS"
    awk '{ print $2 }' "$TEXTS/SHA256SUMS" > "$GEN/texts.txt"
    while IFS= read -r f; do
        [ ! -e "$STAGE/licenses/$f" ] || die "licenses/$f already comes from a package: take it out of packaging/windows/licenses"
        mkdir -p "$STAGE/licenses/$(dirname "$f")"
        cp "$TEXTS/$f" "$STAGE/licenses/$f"
    done < "$GEN/texts.txt"
    pkg_licences
    # CRLF so Notepad on any Windows shows the text files properly
    find "$STAGE" -type f \( -name '*.txt' -o -name '*.md' -o -name '*.ps1' \) ! -path '*/engine/res/*' -print0 \
        | xargs -0 perl -pi -e 's/\r?\n/\r\n/'

    # one fixed time on every staged file (the installer records file times)
    find "$STAGE" -exec env TZ=UTC touch -h -t "$FIXED_TIME" {} +

    # uninstall list = every top-level item the installer lays down
    { echo "; generated by build-windows.sh - do not edit"
      echo "!macro UA_UNINSTALL_LIST"
      ( cd "$STAGE" && for e in *; do
          if [ -d "$e" ]; then echo "  RMDir /r \"\$INSTDIR\\$e\""; else echo "  Delete \"\$INSTDIR\\$e\""; fi
        done )
      echo "!macroend"; } > "$GEN/uninstall-list.nsh"
    ( cd "$STAGE" && find . -type f | sed 's|^\./||' ) > "$GEN/stage-files.txt"
    bash "$ROOT/packaging/check-notices.sh" "$NOTICES" "$GEN/stage-files.txt" "stage" "$STAGE" || die "licence check failed (stage)"
    du -sh "$STAGE"
}

# ffmpeg_build <field>: a value of the FFmpeg build record (source, sha256, configure) written by fetch-deps.py
ffmpeg_build() {
    local v; v="$(awk -F'\t' -v k="$1" '$1 == k { print $2 }' "$FFMPEG_SHARE/BUILD.txt")"
    [ -n "$v" ] || die "no '$1' in $FFMPEG_SHARE/BUILD.txt"
    printf '%s' "$v"
}

# ffmpeg_check: the bundled FFmpeg DLLs are the decode-only LGPL 2.1 build: each imports only Windows system DLLs, the
# other FFmpeg DLLs and FFMPEG_MAY_IMPORT; the configuration string built into each names no external library, GPL,
# LGPL v3 or non-free option and matches the build record; each says it is LGPL 2.1 or later.
ffmpeg_check() {
    local E="$STAGE/engine" d dll lc conf n=0
    for d in "$E"/*.dll; do
        basename "$d" | grep -Eqi "$FFMPEG_DLLS" || continue
        n=$((n + 1))
        for dll in $("$OBJDUMP" -p "$d" | awk '/DLL Name:/{print $3}'); do
            lc="$(echo "$dll" | tr 'A-Z' 'a-z')"
            echo "$lc" | grep -Eq "$SYSTEM_DLLS" || echo "$lc" | grep -Eq "$FFMPEG_DLLS" || echo "$lc" | grep -Eq "$FFMPEG_MAY_IMPORT" \
                || die "$(basename "$d") imports $dll: an FFmpeg DLL may import only Windows, FFmpeg and $FFMPEG_MAY_IMPORT"
        done
        LC_ALL=C strings -a "$d" > "$GEN/ffmpeg-strings.txt"
        conf="$(grep -m1 -e '--prefix=' "$GEN/ffmpeg-strings.txt" || true)"
        [ -n "$conf" ] || die "$(basename "$d"): no configuration string found"
        [ "$conf" = "$(ffmpeg_build configure)" ] || die "$(basename "$d"): configuration '$conf' is not the recorded build"
        echo " $conf " | grep -Eq -- ' --enable-(lib[^ ]*|gpl|version3|nonfree)[ =]' && die "$(basename "$d"): configured with an external library, GPL, LGPL v3 or non-free option: $conf"
        grep -Eqx 'lib(avcodec|avformat|avutil|swresample|swscale) license: LGPL version 2\.1 or later' "$GEN/ffmpeg-strings.txt" \
            || die "$(basename "$d") does not say 'license: LGPL version 2.1 or later'"
    done
    rm -f "$GEN/ffmpeg-strings.txt"
    [ "$n" -eq 5 ] || die "expected the 5 FFmpeg DLLs in the bundle, found $n"
    echo "FFmpeg: 5 DLLs, the decode-only LGPL 2.1 build (they import only Windows DLLs, each other, zlib1.dll, libwinpthread-1.dll, libgcc_s_seh-1.dll)"
}

# pkg-index.tsv: "<package>\t<path>" for every file of every cached MSYS2 package. Each package is unpacked with
# zstd into a file and listed from there, every exit status checked. (Never "tar -tf pkg.tar.zst | grep -q": the Mac's
# bsdtar has no zstd of its own and runs a zstd child; it stops reading at the end-of-archive marker, so that child
# can die writing the last padding (SIGPIPE) and tar then exits 1 now and then; inside an "if" that read as "not in
# this package", and the package's licence folder was silently left out.)
pkg_index() {
    local pk fn base tmp="$GEN/pkg.tar"
    : > "$GEN/pkg-index.tsv"
    # Only the locked packages: older versions left in a reused cache are not part of the build.
    awk '!/^#/ && NF == 2 { print $2 }' "$PKG/msys2.lock" > "$GEN/pkg-files"
    [ -s "$GEN/pkg-files" ] || die "no packages in packaging/windows/msys2.lock"
    while IFS= read -r fn; do
        pk="$DEPS/cache/$fn"
        [ -f "$pk" ] || die "locked package missing from $DEPS/cache: $fn"
        base="$(basename "$pk" -any.pkg.tar.zst)"
        zstd -dqf "$pk" -o "$tmp" || die "cannot unpack $pk"
        tar -tf "$tmp" > "$GEN/pkg.list" || die "cannot list $pk"
        [ -s "$GEN/pkg.list" ] || die "empty file list: $pk"
        awk -v b="$base" '{ print b "\t" $0 }' "$GEN/pkg.list" >> "$GEN/pkg-index.tsv"
    done < "$GEN/pkg-files"
    rm -f "$tmp" "$GEN/pkg.list" "$GEN/pkg-files"
}

# pkg_licences: every bundled MSYS2 package put at least one of its own licence files (share/licenses/... in its file
# list) under licenses/ in the stage, or one of the committed texts (packaging/windows/licenses/<package>/). Catches a package that is new after a refetch of the
# dependencies and whose licence folder is named other than the package (the copy above goes by name), which
# notices.txt cannot know about.
pkg_licences() {
    local p base n c committed=""
    sort -u "$GEN/bundled-pkgs.tsv" > "$GEN/bundled-pkgs.u"
    [ -s "$GEN/bundled-pkgs.u" ] || die "no bundled MSYS2 packages recorded"
    while IFS=$'\t' read -r p base; do
        awk -F'\t' -v b="$base" '$1 == b && $2 ~ /^ucrt64\/share\/licenses\/.*[^\/]$/ { sub(/^ucrt64\/share\//, "", $2); print $2 }' \
            "$GEN/pkg-index.tsv" > "$GEN/pkg-lic.txt"
        n=0
        while IFS= read -r f; do if [ -f "$STAGE/$f" ]; then n=$((n + 1)); fi; done < "$GEN/pkg-lic.txt"
        c="$(awk -v d="$p/" 'index($0, d) == 1' "$GEN/texts.txt" | wc -l | tr -d ' ')"
        if [ "$c" -gt 0 ]; then
            [ "$n" -eq 0 ] || echo "note: $p now ships a licence ($n files under licenses/): its texts in packaging/windows/licenses can go"
            committed="$committed $p"
        else
            [ "$n" -gt 0 ] || die "bundled package $p put no licence file under licenses/ (its package lists $(wc -l < "$GEN/pkg-lic.txt" | tr -d ' ') under share/licenses)"
        fi
    done < "$GEN/bundled-pkgs.u"
    rm -f "$GEN/bundled-pkgs.u" "$GEN/pkg-lic.txt"
    echo "packages: every bundled MSYS2 package has its licence under licenses/ ($(cut -f1 "$GEN/bundled-pkgs.tsv" | sort -u | wc -l | tr -d ' ') packages; texts from their upstream release for:$committed)"
}

# THIRD-PARTY.txt: which package every bundled DLL comes from (MSYS2 ucrt64 / FFmpeg), with versions + sources
third_party() {
    local E="$STAGE/engine" d p name ver full
    BUNDLED_PKGS=""
    echo "Third-party libraries bundled with UA Reforged $VERSION for Windows (engine\\*.dll), unmodified."
    echo "Each keeps its own licence; the texts are in this folder (one folder per package)."
    echo
    echo "FFmpeg 8.1.2 (avcodec-62.dll, avformat-62.dll, avutil-60.dll, swresample-6.dll, swscale-9.dll): GNU LGPL"
    echo "  version 2.1 or later (licence: ffmpeg-8.1.2-LGPL-2.1.txt). Built from the unmodified release source, decode"
    echo "  only, with no external libraries and none of FFmpeg's GPL, LGPL v3 or non-free parts; the same build as the"
    echo "  Mac and Linux packages, made with the MinGW-w64 cross compiler. You may replace these DLLs with your own"
    echo "  build of FFmpeg 8.1 (the engine loads them by name)."
    echo "  Source: $(ffmpeg_build source)"
    echo "    SHA-256 $(ffmpeg_build sha256)"
    echo "  Configured with: ./configure $(ffmpeg_build configure)"
    echo "  (the build script is packaging/windows/fetch-deps.py in the engine's source; zlib for it is the MSYS2"
    echo "  zlib below)."
    echo
    echo "miniupnpc 2.3.3 (Thomas Bernard), its XML parser, unchanged: BSD-3-Clause, built into the engine itself (the"
    echo "  co-op host's router port forwarding). Licence: miniupnpc-2.3.3.txt. Source: the engine's source, folder"
    echo "  src/third_party/miniupnpc."
    echo
    echo "MSYS2 ucrt64 packages (source packages: https://packages.msys2.org/ and https://github.com/msys2/MINGW-packages):"
    pkg_index
    : > "$GEN/bundled-pkgs.tsv"
    for d in "$E"/*.dll; do
        name="$(basename "$d")"
        # the package whose file list holds ucrt64/bin/<dll> (a saved list: no pipe that can end early)
        p="$(awk -F'\t' -v n="ucrt64/bin/$name" 'tolower($2) == tolower(n) { print $1; exit }' "$GEN/pkg-index.tsv")"
        if [ -n "$p" ]; then
            full="$p"; p="${p#mingw-w64-ucrt-x86_64-}"; ver="${p##*-}"; p="${p%-*}"; ver="${p##*-}-$ver"; p="${p%-*}"
            printf '%s\t%s\n' "$p" "$full" >> "$GEN/bundled-pkgs.tsv"
            echo "  $name: $p $ver"
            BUNDLED_PKGS="$BUNDLED_PKGS $p"
        else
            # only FFmpeg's DLLs come from outside MSYS2 (built from source); any other DLL without a package is an error
            echo "$name" | grep -Eqi "$FFMPEG_DLLS" || die "$name is in no MSYS2 package of $DEPS/cache (its licence would be missing)"
        fi
    done
    echo
    echo "openal (OpenAL Soft, LGPL 2.0 or later) and libvorbis (BSD-3-Clause) ship no licence file in their MSYS2"
    echo "packages; their folders here hold the texts from the upstream releases: openal/COPYING (the LGPL) and the"
    echo "notices of the code built into the library (openal/BSD-3Clause, openal/LICENSE-pffft, openal/gsl/LICENSE,"
    echo "openal/fmt-11.2.0/LICENSE); libvorbis/COPYING."
    echo
    echo "Both programs (UA Reforged.exe, engine\\UA-Reforged-engine.exe) and the FFmpeg DLLs contain start-up and"
    echo "support code of the MinGW-w64 runtime 14.0.0 (the cross compiler's C runtime): its notices are in"
    echo "mingw-w64/COPYING.MinGW-w64-runtime. The GCC runtime parts linked in (libgcc, libstdc++) are under the GCC"
    echo "Runtime Library Exception: libgcc/COPYING.RUNTIME and COPYING3."
}

installer() {
    [ -d "$STAGE" ] || die "no stage; run: $0 stage"
    local est_kb; est_kb=$(du -sk "$STAGE" | awk '{print $1}')
    log "installer: $SETUP"
    mkdir -p "$GEN"
    # makensis needs a UTF-8 locale (with none set it aborts with std::bad_alloc)
    LANG=en_US.UTF-8 LC_ALL=en_US.UTF-8 makensis -V2 -INPUTCHARSET UTF8 -DSTAGE="$STAGE" -DGEN="$GEN" -DOUTFILE="$SETUP" -DVERSION="$VERSION" \
        -DICON="$ROOT/svg/icon/icon.ico" -DEST_KB="$est_kb" "$PKG/installer.nsi"
    # what the installer lays down (7-Zip reads NSIS installers; without it the stage check above stands for it)
    if command -v 7zz >/dev/null || command -v 7z >/dev/null; then
        local sz; sz="$(command -v 7zz || command -v 7z)"
        "$sz" l -slt -ba "$SETUP" > "$GEN/setup-l.txt" || die "cannot list $SETUP"
        sed -n 's/^Path = //p' "$GEN/setup-l.txt" | tr '\\' / > "$GEN/setup-files.txt"
        # the licence texts are read from the unpacked installer, not from the stage it was made from
        rm -rf "$GEN/setup-x"
        "$sz" x -bd -y -o"$GEN/setup-x" "$SETUP" >/dev/null || die "cannot unpack $SETUP"
        bash "$ROOT/packaging/check-notices.sh" "$NOTICES" "$GEN/setup-files.txt" "installer" "$GEN/setup-x" || die "licence check failed (installer)"
        rm -rf "$GEN/setup-x"
    else
        echo "note: no 7-Zip (brew install sevenzip): the installer's file list was not checked, only the stage it was made from"
    fi
    ( cd "$OUT" && shasum -a 256 "$(basename "$SETUP")" | tee "$(basename "$SETUP").sha256" )
}

zipit() {
    [ -d "$STAGE" ] || die "no stage; run: $0 stage"
    log "zip: $ZIP"
    rm -f "$ZIP"; mkdir -p "$GEN"
    # sorted entries, one fixed time, no extra fields, no owner ids, no comments
    python3 -I - "$OUT/stage" "UA Reforged" "$ZIP" "$FIXED_TIME" <<'PY'
import os, sys, zipfile
root, top, out, t = sys.argv[1:5]
when = (int(t[0:4]), int(t[4:6]), int(t[6:8]), int(t[8:10]), int(t[10:12]), 0)
paths = []
for d, dirs, files in os.walk(os.path.join(root, top)):
    dirs.sort()
    rel = os.path.relpath(d, root)
    paths.append(rel + '/')
    paths += [os.path.join(rel, f) for f in sorted(files)]
with zipfile.ZipFile(out, 'w') as z:
    for p in paths:
        zi = zipfile.ZipInfo(p, when)
        zi.create_system = 0          # MS-DOS: no Unix mode/owner bits
        zi.external_attr = 0x10 if p.endswith('/') else 0
        if p.endswith('/'):
            z.writestr(zi, b'')
        else:
            zi.compress_type = zipfile.ZIP_DEFLATED
            with open(os.path.join(root, p), 'rb') as f:
                z.writestr(zi, f.read(), compresslevel=9)
PY
    zipinfo -1 "$ZIP" > "$GEN/zip-files.txt" || die "cannot list $ZIP"
    sed -n 's|^UA Reforged/||p' "$GEN/zip-files.txt" > "$GEN/zip-files-rel.txt"
    # the licence texts are read from the unpacked zip
    rm -rf "$GEN/zip-x"
    unzip -q "$ZIP" -d "$GEN/zip-x" || { rm -f "$ZIP"; die "cannot unpack $ZIP"; }
    bash "$ROOT/packaging/check-notices.sh" "$NOTICES" "$GEN/zip-files-rel.txt" "zip" "$GEN/zip-x/UA Reforged" || { rm -f "$ZIP"; die "licence check failed (zip)"; }
    rm -rf "$GEN/zip-x"
    ( cd "$OUT" && shasum -a 256 "$(basename "$ZIP")" | tee "$(basename "$ZIP").sha256" )
}

case "$STEP" in
    deps) deps ;;
    engine) engine ;;
    stage) stage ;;
    installer) installer ;;
    zip) zipit ;;
    all) engine; stage; installer; zipit ;;
    *) die "unknown step: $STEP" ;;
esac
ls -l "$OUT"/*.exe "$OUT"/*.zip 2>/dev/null || true
