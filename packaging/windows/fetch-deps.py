#!/usr/bin/env python3
"""Fetch the Windows (x86_64, UCRT) dependency sysroot for the UA Reforged
cross-build (packaging/windows/build-windows.sh): the MSYS2 ucrt64 binary packages
listed in msys2.lock, plus FFmpeg 8.1.2 built here from its pinned release source
(decode only, LGPL 2.1, no external libraries: the same build as the Mac and Linux
packages).

Every download is checked against a SHA-256 kept in this repository: the package
hashes in msys2.lock and the FFmpeg source hash below. The MSYS2 package database
is not used for a build (it is unsigned and served next to the packages). A missing,
changed or unlisted package stops the build. Downloads that fail or do not match never
reach the cache. Output: <out>/sysroot (headers, import libs, pkg-config files
rewritten to the sysroot path, runtime DLLs in sysroot/bin).

usage:
  fetch-deps.py <out-dir>                 build <out-dir>/sysroot from the locked inputs
  fetch-deps.py --update-lock <out-dir>   resolve the packages again from the MSYS2
                                          database and rewrite msys2.lock (on purpose
                                          only; review the diff before committing it)
  fetch-deps.py --stamp                   print the identity of the locked inputs
"""
import hashlib, os, re, shutil, subprocess, sys, tarfile, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
LOCK = os.path.join(HERE, "msys2.lock")
MIRROR = "https://mirror.msys2.org/mingw/ucrt64"
PFX = "mingw-w64-ucrt-x86_64-"
ROOTS = ["SDL2", "SDL2_image", "SDL2_ttf", "SDL2_net", "libvorbis", "openal", "lua",
         "gcc-libs", "libwinpthread"]
# Build/tooling-only dependencies that MSYS2 declares but a game runtime never loads
# (the post-build DLL walk in build-windows.sh proves nothing needed is missing).
SKIP = {PFX + x for x in ["python", "python-packaging", "tcl", "tk", "sqlite3", "ncurses",
        "tzdata", "mpdecimal", "wineditline", "libb2"]}
# FFmpeg: the release source the Mac and Linux packages build from (same URL and SHA-256 as
# packaging/macos/build-mac.sh and packaging/linux/build-linux.sh), cross-built here with the
# Homebrew mingw-w64 (UCRT) toolchain into shared DLLs (avcodec-62.dll ...).
FFMPEG_VERSION = "8.1.2"
FFMPEG_URL = f"https://ffmpeg.org/releases/ffmpeg-{FFMPEG_VERSION}.tar.xz"
FFMPEG_SHA256 = "464beb5e7bf0c311e68b45ae2f04e9cc2af88851abb4082231742a74d97b524c"
# What is in the build: exactly the options of the Mac and Linux configure lines (decode only,
# zlib, no external codec libraries; tests/packaging/windows_fetch_test.py compares them).
FFMPEG_FEATURES = [
    "--disable-autodetect", "--enable-zlib", "--disable-programs", "--disable-doc", "--disable-network",
    "--disable-avdevice", "--disable-avfilter", "--disable-encoders", "--disable-muxers",
    "--disable-devices", "--disable-filters", "--disable-hwaccels", "--disable-bsfs",
    "--enable-bsf=hevc_mp4toannexb,h264_mp4toannexb",
]
# How it is built for Windows. The prefix is a fixed name (it is recorded in the DLLs'
# configuration string, so no build-machine path); files are installed with DESTDIR. zlib's
# header and import library are found through paths relative to the source folder.
FFMPEG_PREFIX = "/opt/ffmpeg"
FFMPEG_TARGET = [
    f"--prefix={FFMPEG_PREFIX}", "--enable-cross-compile", "--target-os=mingw32", "--arch=x86_64",
    "--cross-prefix=x86_64-w64-mingw32-", "--pkg-config=false", "--enable-shared", "--disable-static",
    "--extra-cflags=-I_zlib/include", "--extra-ldflags=-L_zlib/lib -Wl,--no-insert-timestamp",
]
FFMPEG_CONFIGURE = FFMPEG_TARGET + FFMPEG_FEATURES
# Options that would bring in other licences (GPL, LGPL v3, non-free) or external libraries.
FFMPEG_FORBIDDEN = re.compile(r"^--enable-(lib.*|gpl|version3|nonfree)(=.*)?$")
# where the licence text and the build record go in the sysroot (build-windows.sh ships both)
FFMPEG_SHARE = f"share/ffmpeg-{FFMPEG_VERSION}"

# curl: give up on a connection after 20 s, on a transfer slower than 1 KiB/s for 60 s
# and on any transfer after 30 min; then retry a few times with a growing pause.
CURL = ["curl", "--proto", "=https", "-sfL", "--connect-timeout", "20",
        "--speed-limit", "1024", "--speed-time", "60", "--max-time", "1800"]
ATTEMPTS = 4
BACKOFF = 5  # seconds before the 2nd attempt, doubled before each later one

LOCK_LINE = re.compile(r"^([0-9a-f]{64})  (\S+)$")


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def fetch(url, dest, expected, cache, hint=""):
    """Return dest holding url's bytes with SHA-256 `expected` (None: no check)."""
    def check(path):
        if expected is not None and sha256_file(path) != expected:
            raise SystemExit(f"SHA-256 mismatch: {os.path.basename(dest)} (expected {expected}){hint}")

    if os.path.exists(dest):
        check(dest)
        return dest
    for attempt in range(1, ATTEMPTS + 1):
        print("GET", url, f"(attempt {attempt}/{ATTEMPTS})" if attempt > 1 else "")
        # Keep incomplete downloads and failed digest checks out of the cache.
        with tempfile.TemporaryDirectory(dir=cache) as download:
            tmp = os.path.join(download, "payload")
            try:
                subprocess.check_call(CURL + ["-o", tmp, url])
            except subprocess.CalledProcessError as error:
                if attempt == ATTEMPTS:
                    raise SystemExit(f"Download failed {ATTEMPTS} times (curl exit {error.returncode}): {url}{hint}")
                pause = BACKOFF * 2 ** (attempt - 1)
                print(f"  curl exit {error.returncode}; retrying in {pause} s")
                time.sleep(pause)
                continue
            check(tmp)
            os.replace(tmp, dest)
            return dest


def read_lock(path=None):
    path = path or LOCK
    try:
        with open(path, encoding="ascii") as f:
            lines = f.read().splitlines()
    except (OSError, UnicodeDecodeError) as error:
        raise SystemExit(f"Cannot read the package lock {path}: {error}")
    locked = {}
    for number, line in enumerate(lines, 1):
        if not line.strip() or line.startswith("#"):
            continue
        match = LOCK_LINE.match(line)
        name = match.group(2) if match else ""
        if (not match or name != os.path.basename(name) or not name.startswith(PFX)
                or not name.endswith(".pkg.tar.zst") or name in locked):
            raise SystemExit(f"Invalid package lock line {number}: {line!r}")
        locked[name] = match.group(1)
    if not locked:
        raise SystemExit(f"The package lock {path} lists no packages")
    return locked


def stamp(lock=None):
    """Identity of every locked input; build-windows.sh refetches when it changes."""
    with open(lock or LOCK, "rb") as f:
        data = f.read()
    ffmpeg = f"\n{FFMPEG_URL}\n{FFMPEG_SHA256}\n{' '.join(FFMPEG_CONFIGURE)}\n"
    return hashlib.sha256(data + ffmpeg.encode()).hexdigest()


def update_lock(out, lock=None):
    """Resolve the packages from the current MSYS2 database and rewrite the lock."""
    lock = lock or LOCK
    cache = os.path.join(out, "cache")
    os.makedirs(cache, exist_ok=True)
    pkgs, provides = {}, {}
    with tempfile.TemporaryDirectory(dir=cache) as dbdir:
        db = fetch(f"{MIRROR}/ucrt64.db", os.path.join(dbdir, "ucrt64.db"), None, cache)
        with tarfile.open(db) as t:
            for m in t.getmembers():
                if not m.name.endswith("/desc"):
                    continue
                txt = t.extractfile(m).read().decode()
                f = {}
                for block in txt.strip().split("\n\n"):
                    lines = block.strip().split("\n")
                    f[lines[0].strip("%")] = lines[1:]
                name = f["NAME"][0]
                pkgs[name] = f
                for p in f.get("PROVIDES", []):
                    provides[re.split("[<>=]", p)[0]] = name

    def resolve(dep):
        n = re.split("[<>=]", dep)[0]
        return n if n in pkgs else provides.get(n)

    want, stack = set(), [PFX + r for r in ROOTS]
    while stack:
        n = resolve(stack.pop())
        if not n or n in want or n in SKIP:
            continue
        want.add(n)
        stack.extend(pkgs[n].get("DEPENDS", []))
    if not want:
        raise SystemExit("The MSYS2 database resolved no packages")
    entries = []
    for n in sorted(want):
        fn = pkgs[n]["FILENAME"][0]
        if fn != os.path.basename(fn) or not fn.startswith(PFX) or not fn.endswith(".pkg.tar.zst"):
            raise SystemExit(f"Invalid MSYS2 package filename: {fn!r}")
        # The database hash only proves the transfer; the lock is what later builds trust.
        path = fetch(f"{MIRROR}/{fn}", os.path.join(cache, fn), pkgs[n]["SHA256SUM"][0], cache)
        entries.append((fn, sha256_file(path)))
    old = {}
    if os.path.exists(lock):
        try:
            old = read_lock(lock)
        except SystemExit:
            old = {}
    header = ("# SHA-256 of every MSYS2 ucrt64 package the Windows build bundles (mirror.msys2.org).\n"
              "# fetch-deps.py installs exactly these files and stops on any other content.\n"
              "# Regenerate on purpose only: python3 packaging/windows/fetch-deps.py --update-lock <dir>\n"
              "# then review the diff (new versions, new or dropped packages) before committing.\n")
    with tempfile.NamedTemporaryFile("w", dir=os.path.dirname(lock), delete=False, encoding="ascii") as f:
        f.write(header + "".join(f"{sha}  {fn}\n" for fn, sha in entries))
    os.replace(f.name, lock)
    new = dict(entries)
    for fn in sorted(set(old) | set(new)):
        if old.get(fn) != new.get(fn):
            print(("+ " if fn in new else "- ") + fn)
    print(len(entries), "packages locked in", lock)


def extract_packages(stage, sysroot, cache, locked):
    hint = ("\n  The lock pins this exact file. If the mirror no longer serves it, regenerate the"
            " lock on purpose with --update-lock and review the diff.")
    for fn, sha in sorted(locked.items()):
        p = fetch(f"{MIRROR}/{fn}", os.path.join(cache, fn), sha, cache, hint)
        # Finish decompressing before reading the tar, as in build-windows.sh. Only a
        # successful listing with no ucrt64/ member may skip extraction (meta packages).
        raw = os.path.join(stage, "package.tar")
        subprocess.check_call(["zstd", "-dqf", p, "-o", raw])
        members = subprocess.check_output(["tar", "-tf", raw]).splitlines()
        if any(path.startswith(b"ucrt64/") for path in members):
            subprocess.check_call(["tar", "-xf", raw, "-C", sysroot, "--strip-components=1", "ucrt64"])


def check_ffmpeg_configure(options):
    """Stop on an option that brings in an external library, the GPL, LGPL v3 or non-free code."""
    bad = [o for o in options if FFMPEG_FORBIDDEN.match(o)]
    if bad:
        raise SystemExit("FFmpeg configure options not allowed in the package (licence): " + " ".join(bad))


def ffmpeg_configure_line(options=None):
    """The options as FFmpeg's configure records them in the libraries: the value after the first
    '=' in single quotes when it holds anything but A-Z a-z 0-9 _ / . + - (its sh_quote). build-windows.sh
    compares the DLLs' configuration string with this."""
    line = []
    for option in options or FFMPEG_CONFIGURE:
        left, eq, right = option.partition("=")
        if eq:
            right = right.replace("'", "'\\''")
            if re.search(r"[^A-Za-z0-9_/.+-]", right):
                right = f"'{right}'"
        line.append(left + eq + right)
    return " ".join(line)


def build_ffmpeg(stage, sysroot, cache):
    """Build FFmpeg from its pinned source into the sysroot (DLLs in bin/, import libraries,
    headers, pkg-config files) and keep its licence text and build record in FFMPEG_SHARE."""
    check_ffmpeg_configure(FFMPEG_CONFIGURE)
    name = f"ffmpeg-{FFMPEG_VERSION}"
    archive = fetch(FFMPEG_URL, os.path.join(cache, name + ".tar.xz"), FFMPEG_SHA256, cache)
    src_root = os.path.join(stage, "ffmpeg-src")
    os.makedirs(src_root)
    with tarfile.open(archive) as t:
        members = t.getmembers()
        if not members or any(m.name.split("/")[0] != name for m in members):
            raise SystemExit(f"Unexpected FFmpeg source archive layout (want everything under {name}/)")
        t.extractall(src_root, filter="data")
    src = os.path.join(src_root, name)
    # zlib from the locked MSYS2 package: only its header and import library (zlib1.dll is bundled)
    for rel in ("include/zlib.h", "include/zconf.h", "lib/libz.dll.a"):
        if not os.path.isfile(os.path.join(sysroot, rel)):
            raise SystemExit(f"zlib for FFmpeg missing from the sysroot: {rel}")
        os.makedirs(os.path.join(src, "_zlib", os.path.dirname(rel)), exist_ok=True)
        shutil.copyfile(os.path.join(sysroot, rel), os.path.join(src, "_zlib", rel))
    jobs = os.environ.get("UA_DEPS_JOBS") or str(os.cpu_count() or 4)
    log = os.path.join(stage, "ffmpeg-build.log")
    dest = os.path.join(stage, "ffmpeg-install")
    print("build FFmpeg", FFMPEG_VERSION, "(decode only, LGPL 2.1, no external libraries):",
          " ".join(FFMPEG_CONFIGURE))
    with open(log, "w") as out:
        try:
            for command in (["./configure"] + FFMPEG_CONFIGURE, ["make", f"-j{jobs}"],
                            ["make", "install", f"DESTDIR={dest}"]):
                subprocess.check_call(command, cwd=src, stdout=out, stderr=subprocess.STDOUT)
        except (OSError, subprocess.CalledProcessError) as error:
            out.flush()
            with open(log, errors="replace") as f:
                print("".join(f.readlines()[-30:]))
            raise SystemExit(f"FFmpeg build failed: {error}")
    built = os.path.join(dest, FFMPEG_PREFIX.lstrip("/"))
    for folder in ("bin", "lib", "include"):
        top = os.path.join(built, folder)
        if not os.path.isdir(top):
            raise SystemExit(f"FFmpeg install has no {folder}/")
        for d, _, files in os.walk(top):
            for f in files:
                rel = os.path.relpath(os.path.join(d, f), built)
                target = os.path.join(sysroot, rel)
                if os.path.lexists(target):
                    raise SystemExit(f"FFmpeg would replace a file of an MSYS2 package: {rel}")
                os.makedirs(os.path.dirname(target), exist_ok=True)
                shutil.copyfile(os.path.join(d, f), target)
    pcdir = os.path.join(sysroot, "lib", "pkgconfig")
    for lib in ("avcodec", "avformat", "avutil", "swresample", "swscale"):
        pc = os.path.join(pcdir, f"lib{lib}.pc")
        if not os.path.isfile(pc):
            raise SystemExit(f"FFmpeg install has no lib{lib}.pc")
        with open(pc) as f:
            s = f.read()
        with open(pc, "w") as f:
            f.write(s.replace(FFMPEG_PREFIX, "${prefix}"))
    share = os.path.join(sysroot, FFMPEG_SHARE)
    os.makedirs(share)
    shutil.copyfile(os.path.join(src, "COPYING.LGPLv2.1"), os.path.join(share, "COPYING.LGPLv2.1"))
    with open(os.path.join(share, "BUILD.txt"), "w", encoding="ascii") as f:
        f.write(f"source\t{FFMPEG_URL}\nsha256\t{FFMPEG_SHA256}\nconfigure\t{ffmpeg_configure_line()}\n")


def rewrite_prefixes(sysroot):
    # pkg-config files carry prefix=/ucrt64 (MSYS2) or FFMPEG_PREFIX -> point at the sysroot
    pcdir = os.path.join(sysroot, "lib", "pkgconfig")
    for pc in os.listdir(pcdir):
        path = os.path.join(pcdir, pc)
        with open(path) as f:
            s = f.read()
        s = re.sub(r"^prefix=.*$", "prefix=${pcfiledir}/../..", s, flags=re.M)  # relocatable
        with open(path, "w") as f:
            f.write(s)


def build(out, lock=None):
    locked = read_lock(lock)
    cache = os.path.join(out, "cache")
    os.makedirs(cache, exist_ok=True)
    print(len(locked), "locked packages:", " ".join(sorted(n[len(PFX):] for n in locked)))
    # Keep the previous sysroot outside the temporary folder until promotion succeeds.
    # An interruption between the two renames leaves a recoverable directory.
    final = os.path.join(out, "sysroot")
    previous = final + ".previous"
    if os.path.lexists(previous):
        raise SystemExit(f"Previous dependency tree still present at {previous}")
    with tempfile.TemporaryDirectory(prefix="deps-", dir=out) as stage:
        sysroot = os.path.join(stage, "sysroot")
        os.makedirs(sysroot)
        extract_packages(stage, sysroot, cache, locked)
        build_ffmpeg(stage, sysroot, cache)
        rewrite_prefixes(sysroot)
        with open(os.path.join(sysroot, ".deps-stamp"), "w", encoding="ascii") as f:
            f.write(stamp(lock) + "\n")
        if os.path.islink(final) or (os.path.lexists(final) and not os.path.isdir(final)):
            raise SystemExit("Refusing to replace a linked or invalid sysroot")
        if os.path.exists(final):
            os.rename(final, previous)
        try:
            os.rename(sysroot, final)
        except OSError:
            if os.path.exists(previous):
                os.rename(previous, final)
            raise
        if os.path.exists(previous):
            shutil.rmtree(previous)
    print("sysroot ready:", final)


def main(argv):
    if argv == ["--stamp"]:
        print(stamp())
    elif len(argv) == 2 and argv[0] == "--update-lock":
        update_lock(os.path.abspath(argv[1]))
    elif len(argv) == 1 and not argv[0].startswith("-"):
        build(os.path.abspath(argv[0]))
    else:
        raise SystemExit(__doc__)


if __name__ == "__main__":
    main(sys.argv[1:])
