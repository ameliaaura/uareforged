# Licence texts the Windows package needs that no bundled package carries

The MinGW-w64 runtime built into the programs (below), and two MSYS2 ucrt64 packages (pinned in `../msys2.lock`) that
hold no licence file of their own: `openal` 1.25.2-1 (`libopenal-1.dll`, OpenAL Soft) and `libvorbis` 1.3.7-3 (`libvorbis-0.dll`,
`libvorbisfile-3.dll`). Both licences ask for their text in every copy, so the texts are kept here, each copied byte for
byte from the upstream release named below. `build-windows.sh` checks them against `SHA256SUMS` and copies every
listed file, with its folder, to `licenses/` in the package (`licenses/openal/...`, `licenses/libvorbis/...`).

## OpenAL Soft 1.25.2 (MSYS2 `openal` 1.25.2-1)

MSYS2 builds the library from the tag archive `https://github.com/kcat/openal-soft/archive/1.25.2/openal-1.25.2.tar.gz`
(SHA-256 fb27e5839aa11f0e5b9d33756965291fad5d6909ab928ea1f796f4a1a6877894, the value in its PKGBUILD). The library
itself is LGPL 2.0 or later (`COPYING`); it also builds in code under the other four licences of its source tree: the
BSD 3-Clause parts named in `BSD-3Clause` (`alc/alu.cpp`), the pffft FFT (`common/pffft.cpp`, `LICENSE-pffft`), the
Guidelines Support Library headers (`gsl/`, MIT) and the {fmt} library (`fmt-11.2.0/`, MIT), which `libopenal-1.dll`
links.

| file | taken from | SHA-256 of that release file |
| --- | --- | --- |
| openal/COPYING | `COPYING` in openal-soft-1.25.2.tar.bz2 (openal-soft.org/openal-releases) | 1dbaac44e7579d5bc8847ca8db4b2e8b9fd3961041f35ee20def4958301e1089 |
| openal/BSD-3Clause | `BSD-3Clause` in the same release file | (as above) |
| openal/LICENSE-pffft | `LICENSE-pffft` in the same release file | (as above) |
| openal/gsl/LICENSE | `gsl/LICENSE` in the same release file | (as above) |
| openal/fmt-11.2.0/LICENSE | `fmt-11.2.0/LICENSE` in the same release file | (as above) |

Each file is also byte-identical to the same file in the tag archive MSYS2 built from and at tag 1.25.2 of
github.com/kcat/openal-soft.

## libvorbis 1.3.7 (MSYS2 `libvorbis` 1.3.7-3)

| file | taken from | SHA-256 of that release file |
| --- | --- | --- |
| libvorbis/COPYING | `COPYING` in libvorbis-1.3.7.tar.gz (downloads.xiph.org/releases/vorbis; the file MSYS2 builds from, same SHA-256 as its PKGBUILD and the SHA256SUMS published next to it) | 0e982409a9c3fc82ee06e08205b1355e5c6aa4c36bca58146ef399621b0ce5ab |

Also byte-identical to `COPYING` at tag v1.3.7 of gitlab.xiph.org/xiph/vorbis.

When `msys2.lock` moves either package to another version, replace its texts here (or drop them if the package starts
to ship its own licence folder: the build then says so).

## MinGW-w64 runtime 14.0.0 (the cross compiler's C runtime)

The Windows build uses the Homebrew `mingw-w64` 14.0.0 cross compiler (GCC 16.2.0, UCRT). Its runtime start-up and
support code (`crt2.o`, `dllcrt2.o`, `libmingw32.a`, `libmingwex.a` ...) is linked into `UA Reforged.exe`,
`UA-Reforged-engine.exe` and the FFmpeg DLLs. Some parts of that runtime ask for their notices in binary
distributions; mingw-w64 collects them in one file for exactly this case.

| file | taken from | SHA-256 of that release file |
| --- | --- | --- |
| mingw-w64/COPYING.MinGW-w64-runtime | `COPYING.MinGW-w64-runtime/COPYING.MinGW-w64-runtime.txt` in mingw-w64-v14.0.0.tar.bz2 (sourceforge.net/projects/mingw-w64, the file Homebrew's `mingw-w64` 14.0.0 is built from, same SHA-256 as its formula) | 6eaf921d9eb987d3820b364ea9775bc19b965ec81490b6fdd716526c28e1995c |

Kept byte for byte; only the `.txt` ending is dropped, so the package's CRLF pass for `.txt` files leaves it as
released. The other runtime parts are covered by texts that ship already: winpthreads by `libwinpthread/COPYING`
(MSYS2 `libwinpthread` 14.0.0, byte-identical to `mingw-w64-libraries/winpthreads/COPYING` in the same release),
libgcc and libstdc++ by `libgcc/` and `libstdc++/` (MSYS2 GCC 16.2.0: `COPYING3` and the GCC Runtime Library
Exception `COPYING.RUNTIME`, the same GCC version as the cross compiler). When the cross compiler moves to another
mingw-w64 release, replace this text with that release's.
