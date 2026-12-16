# Licence texts of the two programs the Linux package ships as they are

`build-linux.sh` downloads two ready-made programs (pinned by SHA-256) and puts them in the Linux package unchanged:
the AppImage type2 runtime (the start-up code at the front of the `.AppImage` file) and a static curl (`usr/bin/curl`,
for the downloads on systems without curl). Neither download carries its licence texts, so they are kept here, each
copied byte for byte from the upstream release named below, and the build copies every file in `SHA256SUMS` (after
checking it) to `usr/share/ua-reforged/licenses/`.

## curl 8.21.0 (static build from moparisthebest/static-curl, release v8.21.0, `curl-amd64`)

`curl -V` of that binary: `curl 8.21.0 (x86_64-pc-linux-musl) libcurl/8.21.0 OpenSSL/3.5.7 zlib/1.3.2 libssh2/1.11.1
nghttp2/1.69.0`. It is linked statically on Alpine Linux, so musl libc is in it too (its build script, `build.sh` at
tag v8.21.0, uses the `alpine` image; Alpine 3.24, the current release when v8.21.0 was published on 2026-07-18,
ships musl 1.2.6).

| file | taken from | SHA-256 of that release file |
| --- | --- | --- |
| curl-8.21.0.txt | `COPYING` in curl-8.21.0.tar.gz (curl.se/download, signed by Daniel Stenberg; same as tag curl-8_21_0) | d9b327997999045a24cda50f3983e69e51c516bd8be6ef9842fc7f99135e33bb |
| curl-8.21.0-openssl-3.5.7-Apache-2.0.txt | `LICENSE.txt` in openssl-3.5.7.tar.gz (github.com/openssl/openssl releases) | a8c0d28a529ca480f9f36cf5792e2cd21984552a3c8e4aa11a24aa31aeac98e8 |
| curl-8.21.0-zlib-1.3.2.txt | `LICENSE` in zlib-1.3.2.tar.gz (github.com/madler/zlib releases) | bb329a0a2cd0274d05519d61c667c062e06990d72e125ee2dfa8de64f0119d16 |
| curl-8.21.0-libssh2-1.11.1.txt | `COPYING` in libssh2-1.11.1.tar.gz (libssh2.org/download) | d9ec76cbe34db98eec3539fe2c899d26b0c837cb3eb466a56b0f109cabf658f7 |
| curl-8.21.0-nghttp2-1.69.0.txt | `COPYING` in nghttp2-1.69.0.tar.xz (github.com/nghttp2/nghttp2 releases) | 1fb324b6ec2c56f6bde0658f4139ffd8209fa9e77ce98fd7a5f63af8d0e508ad |
| curl-8.21.0-musl-1.2.6.txt | `COPYRIGHT` in musl-1.2.6.tar.gz (musl.libc.org/releases; SHA-512 as in Alpine's musl APKBUILD) | d585fd3b613c66151fc3249e8ed44f77020cb5e6c1e635a616d3f9f82460512a |

## AppImage type2 runtime 20251108 (github.com/AppImage/type2-runtime, release 20251108 = commit dd6cebedcbdd)

Its `LICENSE` lists the code linked into it statically; its build scripts at that commit name the versions:
libfuse 3.15.0 and squashfuse 0.5.2 (built from source, `scripts/common/install-dependencies.sh`), and from Alpine
3.21: musl 1.2.5, zstd and zlib (the binary reports zstd 1.5.6 and zlib 1.3.1) and mimalloc 2.1.7 (`-lmimalloc` in
`src/runtime/Makefile`; not named in the runtime's own `LICENSE`).

| file | taken from | SHA-256 of that release file |
| --- | --- | --- |
| appimage-runtime.txt | `LICENSE` at commit dd6cebedcbddde9c82f89b011e8e1d40b6e43868 (tag 20251108) | (git blob) |
| appimage-runtime-libfuse-3.15.0-LGPL-2.1.txt | `LGPL2.txt` in fuse-3.15.0.tar.xz (the library's licence; the runtime pins the same SHA-256) | 70589cfd5e1cff7ccd6ac91c86c01be340b227285c5e200baa284e401eea2ca0 |
| appimage-runtime-squashfuse-0.5.2.txt | `LICENSE` in squashfuse 0.5.2 (the runtime pins the same SHA-256) | db0238c5981dabbd80ee09ae15387f390091668ca060a7bc38047912491443d3 |
| appimage-runtime-zstd-1.5.6.txt | `LICENSE` in zstd-1.5.6.tar.gz (github.com/facebook/zstd releases) | 8c29e06cf42aacc1eafc4077ae2ec6c6fcb96a626157e0593d5e82a34fd403c1 |
| appimage-runtime-zlib-1.3.1.txt | `LICENSE` in zlib-1.3.1.tar.gz (github.com/madler/zlib releases) | 9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23 |
| appimage-runtime-musl-1.2.5.txt | `COPYRIGHT` in musl-1.2.5.tar.gz (musl.libc.org/releases; SHA-512 as in Alpine's musl APKBUILD) | a9a118bbe84d8764da0ea0d28b3ab3fae8477fc7e4085d90102b8596fc7c75e4 |
| appimage-runtime-mimalloc-2.1.7.txt | `LICENSE` at tag v2.1.7 of github.com/microsoft/mimalloc | (tag archive) 0eed39319f139afde8515010ff59baf24de9e47ea316a315398e8027d198202d |

Every text except musl's was also compared byte for byte with the same file at the release's tag in the project's
GitHub repository (all equal); the musl tarballs were checked against the SHA-512 sums in Alpine's musl APKBUILD. When a pinned download in `build-linux.sh` changes version, replace its texts here.
