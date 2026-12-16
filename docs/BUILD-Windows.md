# Building UA Reforged for Windows

The Windows build (64-bit, Windows 10 1803+ and 11) is cross-compiled on a Mac:

    brew install mingw-w64 makensis cmake zstd sevenzip nasm
    packaging/windows/build-windows.sh            # all: engine, stage, installer, zip
    packaging/windows/build-windows.sh engine     # or one step: deps | engine | stage | installer | zip

Output in `build/windows/`: `UA-Reforged-<version>-Windows-Setup.exe` (NSIS, per-user, no administrator
rights) and `UA-Reforged-<version>-Windows-x64.zip` (the same files), each with a `.sha256`.
Neither contains game data. CI runs the same script on every push and pull request
(`.github/workflows/build.yml`).

A native Windows build environment (MSYS2 on Windows) is not set up yet; contributions welcome.

## Dependencies
`packaging/windows/fetch-deps.py` builds a sysroot from MSYS2 `ucrt64` binary packages (SDL2 and its add-ons,
OpenAL Soft, Lua, Ogg/Vorbis) and FFmpeg 8.1.2, which it builds from the release source. Set `UA_WIN_DEPS=<dir>`
to reuse one.
Every download is checked against a SHA-256 kept in this repository, and a mismatch stops the build:
- MSYS2: `packaging/windows/msys2.lock` lists the exact package files and their SHA-256. The build installs those
  files only and never reads the (unsigned) package database, so a changed, missing or unlisted package stops it.
  To move to newer packages on purpose, run `python3 packaging/windows/fetch-deps.py --update-lock <dir>`, review
  the diff (versions, added or dropped packages) and commit it. The lock holds the package set the 0.8 releases
  were built with (SDL2 2.32.10). The current MSYS2 database resolves SDL2 to sdl2-compat on SDL3, which the
  engine does not build against yet, so an update needs a full Windows build and test before it is committed.
- FFmpeg: the source the Mac and Linux builds use (`FFMPEG_URL`, `FFMPEG_SHA256`), built with the same feature options
  (`FFMPEG_FEATURES`: decode only, zlib, no external libraries, LGPL 2.1) as shared DLLs (`avcodec-62.dll` ...) with
  the MinGW-w64 cross compiler and `nasm` (`FFMPEG_TARGET`). The test `tests/packaging/windows_fetch_test.py` fails
  when the features differ from the Mac or Linux configure line, or when an option brings in an external library,
  the GPL, LGPL v3 or non-free code; the build stops on such an option too. It uses every core
  (`UA_DEPS_JOBS=<n>` to limit it). The licence text and a record of the source and configure line go to
  `sysroot/share/ffmpeg-8.1.2/`; the package ships the text as `licenses/ffmpeg-8.1.2-LGPL-2.1.txt` and the source,
  its SHA-256 and the configure line in `licenses/THIRD-PARTY.txt` and `SOURCE.txt`.
Downloads time out (20 s to connect, a transfer stalled below 1 KiB/s for 60 s, 30 min in all) and are tried four
times with a growing pause; a partial or mismatching file never reaches the cache. The sysroot records which lock,
FFmpeg source and configure line it was built from (`sysroot/.deps-stamp`); `build-windows.sh` builds it again when
they change.
Extraction finishes before the previous sysroot is replaced.
The build walks the engine's DLL imports and stops if anything outside the bundle is not a Windows system DLL.
It also stops when an FFmpeg DLL imports anything but Windows, the other FFmpeg DLLs, `zlib1.dll`,
`libwinpthread-1.dll` or `libgcc_s_seh-1.dll`, when the configuration string built into one names an external
library, GPL, LGPL v3 or non-free option or differs from the record, and when the cross compiler's MinGW-w64 runtime
is not the release whose notices ship (`packaging/windows/licenses/mingw-w64`, see the README there).
`licenses/THIRD-PARTY.txt` lists which package each bundled DLL comes from.

## Engine changes for Windows
All are behind `#ifdef _WIN32`; other platforms compile exactly as before.
- `src/winport.h`: `mkdir(path, mode)`, `realpath()` (absolute path with `/` separators) and `strcasestr()`
  stand-ins; `near`/`far` (empty macros in `windows.h`) are undefined; `uaIsAbsPath()` accepts `C:/...`.
- `src/obj3d.cpp`: on-disk model, material and map paths are absolute when they start with a drive letter too.
- `src/system/gfx_glow.cpp`: `glBlendColor` (OpenGL 1.4) is loaded at run time; `opengl32.dll` exports 1.1 only.
- `src/vectors.h`: `<stdint.h>`.
- `src/main.cpp`: console output unbuffered, so `engine.log` is complete after a crash.

## Launcher
`UA Reforged.exe` (`packaging/windows/stub/`) starts `launcher\UA-Reforged.ps1` with Windows PowerShell, with no
console window. The script does what `packaging/macos/launcher.sh` does on the Mac:
- data in `%LOCALAPPDATA%\UA Reforged\` (`game\` is the engine's working folder; the player's game folder is
  linked in with directory junctions and never written to);
- the first-launch "Download and play" (the community OpenUA Standalone Package, fetched from the Metropolis Dawn
  community's server, plus the Reforge pack, in one progress window; or "I already have the game"), the launcher
  shown at every start (campaign, Play, Install on my Quest, Get the Reforge pack), in `launcher\downloads.ps1`
  (the twin of `packaging/macos/downloads.sh`: the same `downloads.txt`, `links.json` rules and failsafe; it
  uses the `curl.exe` that ships with Windows);
- the pack's shared files are rebuilt as NTFS hard links (copies where hard links fail).

Test switches (environment): the ones listed in `downloads.ps1`, plus `UA_DATA_DIR=<folder>` instead of
`%LOCALAPPDATA%\UA Reforged`.

## Uninstall
Removes the program files, shortcuts and the Add/Remove Programs entry. It asks whether to delete
`%LOCALAPPDATA%\UA Reforged` too (silent: `Uninstall.exe /S /PURGE`); junctions are removed as links, so the
player's own game folder is never touched.

## See also
- [INSTALL.md](INSTALL.md#windows): the player's side (SmartScreen, data folder, logs).
- [BUILD-quest.md](BUILD-quest.md): the Quest app that *Install on my Quest* puts on the headset.
