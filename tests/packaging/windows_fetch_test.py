"""Check Windows dependency downloads and recovery. Do not access the network or a real cache."""
import contextlib
import hashlib
import importlib.util
import io
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
FETCHER = ROOT / "packaging/windows/fetch-deps.py"
PKG = "mingw-w64-ucrt-x86_64-test-1.0-1-any.pkg.tar.zst"
FF_LIBS = ("avcodec", "avformat", "avutil", "swresample", "swscale")
REAL_CHECK_CALL = subprocess.check_call


def load():
    sys.dont_write_bytecode = True  # no __pycache__ next to the packaging script
    spec = importlib.util.spec_from_file_location("fetch_deps", FETCHER)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def sha(data):
    return hashlib.sha256(data).hexdigest()


def make_tar(files, mode="w"):
    data = io.BytesIO()
    with tarfile.open(fileobj=data, mode=mode) as t:
        for name, content in files.items():
            info = tarfile.TarInfo(name)
            info.size = len(content)
            t.addfile(info, io.BytesIO(content))
    return data.getvalue()


def empty_tar():
    return make_tar({})


# a package with what the FFmpeg build takes from the sysroot (zlib's header and import library)
ZLIB_PACKAGE = {"ucrt64/include/zlib.h": b"zlib", "ucrt64/include/zconf.h": b"zconf",
                "ucrt64/lib/libz.dll.a": b"import"}


def ffmpeg_source(top="ffmpeg-8.1.2", extra=None):
    files = {f"{top}/configure": b"#!/bin/sh\n", f"{top}/COPYING.LGPLv2.1": b"LGPL 2.1 text"}
    files.update(extra or {})
    return make_tar(files, "w:xz")


class FetchTest(unittest.TestCase):
    def setUp(self):
        root = tempfile.TemporaryDirectory()
        self.addCleanup(root.cleanup)
        self.out = Path(root.name)
        self.cache = self.out / "cache"
        self.marker = self.out / "sysroot/old"
        self.marker.parent.mkdir()
        self.marker.write_bytes(b"installed")
        self.payload = ffmpeg_source()
        self.package = make_tar(ZLIB_PACKAGE)  # zstd is stubbed as a plain copy
        self.lock = self.out / "msys2.lock"
        self.write_lock({PKG: sha(self.package)})
        self.fd = load()
        self.fd.FFMPEG_SHA256 = sha(self.payload)
        self.fd.LOCK = str(self.lock)
        self.ffmpeg_cache = self.cache / "ffmpeg-8.1.2.tar.xz"
        self.served = {}
        self.curl_calls = []
        self.build_calls = []
        self.sleeps = []

    def write_lock(self, entries, header="# test lock\n"):
        self.lock.write_text(header + "".join(f"{h}  {n}\n" for n, h in entries.items()))

    def fake_ffmpeg_build(self, command, cwd):
        """./configure and make: record them; make install lays out what FFmpeg installs."""
        self.build_calls.append((command, cwd))
        if self.served.get("configure fails") and command[0] == "./configure":
            raise subprocess.CalledProcessError(1, command)
        if command[:2] != ["make", "install"]:
            return
        root = Path(command[2][len("DESTDIR="):]) / self.fd.FFMPEG_PREFIX.lstrip("/")
        for lib in FF_LIBS:
            (root / "bin").mkdir(parents=True, exist_ok=True)
            (root / "bin" / f"{lib}-1.dll").write_bytes(b"MZ")
            (root / "lib/pkgconfig").mkdir(parents=True, exist_ok=True)
            (root / "lib" / f"lib{lib}.dll.a").write_bytes(b"import")
            (root / "lib/pkgconfig" / f"lib{lib}.pc").write_text(
                f"prefix={self.fd.FFMPEG_PREFIX}\nexec_prefix=${{prefix}}\nlibdir={self.fd.FFMPEG_PREFIX}/lib\n")
            (root / "include" / f"lib{lib}").mkdir(parents=True, exist_ok=True)
            (root / "include" / f"lib{lib}" / "version.h").write_text("#define V 1\n")
        for name in self.served.get("extra installed", []):
            (root / name).parent.mkdir(parents=True, exist_ok=True)
            (root / name).write_bytes(b"clash")

    def serve(self, command, cwd=None, **kwargs):
        if command[0] == "zstd":
            shutil.copyfile(command[2], command[4])
            return
        if command[0] == "tar":
            return REAL_CHECK_CALL(command, **kwargs)
        if command[0] in ("./configure", "make"):
            return self.fake_ffmpeg_build(command, cwd)
        self.assertEqual(command[0], "curl")
        self.curl_calls.append(command)
        url, dest = command[-1], Path(command[-2])
        failure = self.served.get("fail", 0)
        if failure:
            self.served["fail"] = failure - 1
            dest.write_bytes(b"partial")
            raise subprocess.CalledProcessError(28, command)
        if url == self.fd.FFMPEG_URL:
            dest.write_bytes(self.payload)
        elif url.endswith("/" + PKG):
            dest.write_bytes(self.served.get("package", self.package))
        elif url.endswith("/ucrt64.db"):
            dest.write_bytes(self.served["db"])
        else:
            raise AssertionError(f"unexpected URL {url}")

    def offline(self, command, **kwargs):
        if command[0] == "curl":
            raise AssertionError(f"Unexpected fetch: {command}")
        return self.serve(command, **kwargs)

    def build(self, download=None, update=False):
        argv = ["--update-lock", str(self.out)] if update else [str(self.out)]
        with patch("subprocess.check_call", side_effect=download or self.serve), \
                patch("time.sleep", side_effect=self.sleeps.append), \
                contextlib.redirect_stdout(io.StringIO()):
            self.fd.main(argv)

    def leftovers(self):
        return [p for p in self.cache.rglob("*") if p.name in ("payload",) or p.is_dir()]

    # --- S1.2: FFmpeg from its pinned release source -----------------------------------
    def test_no_ready_made_ffmpeg_download(self):
        text = FETCHER.read_text()
        for word in ("BtbN", "FFmpeg-Builds", "lgpl-shared", "zipfile", "FFMPEG_RELEASE"):
            self.assertNotIn(word, text)
        build = (ROOT / "packaging/windows/build-windows.sh").read_text()
        for word in ("BtbN", "FFmpeg-8.1-LGPL.txt", "LICENSE.txt\" ] || die \"no FFmpeg"):
            self.assertNotIn(word, build)

    def test_windows_only_options_say_how_not_what(self):
        # what goes in (FFMPEG_FEATURES) is compared with the Mac and Linux configure lines in notices_test.py
        fd = load()
        for option in fd.FFMPEG_TARGET:
            self.assertRegex(option, r"^--(prefix|enable-cross-compile|target-os|arch|cross-prefix|pkg-config|"
                                     r"enable-shared|disable-static|extra-cflags|extra-ldflags)\b")
        self.assertEqual(fd.FFMPEG_CONFIGURE, fd.FFMPEG_TARGET + fd.FFMPEG_FEATURES)
        self.assertEqual(fd.FFMPEG_URL, "https://ffmpeg.org/releases/ffmpeg-8.1.2.tar.xz")
        self.assertRegex(fd.FFMPEG_SHA256, r"^[0-9a-f]{64}$")

    def test_configure_line_has_no_external_library_gpl_version3_or_nonfree(self):
        fd = load()
        fd.check_ffmpeg_configure(fd.FFMPEG_CONFIGURE)
        for option in fd.FFMPEG_CONFIGURE:
            self.assertNotRegex(option, r"^--enable-(lib|gpl|version3|nonfree)")
            self.assertNotIn("/Volumes", option)
        self.assertIn("--disable-autodetect", fd.FFMPEG_CONFIGURE)
        for bad in ("--enable-libdav1d", "--enable-gpl", "--enable-version3", "--enable-nonfree",
                    "--enable-libopenh264=yes"):
            with self.subTest(bad), self.assertRaisesRegex(SystemExit, "not allowed.*" + re.escape(bad)):
                fd.check_ffmpeg_configure(fd.FFMPEG_CONFIGURE + [bad])

    def test_a_forbidden_option_stops_the_build_before_configure(self):
        self.fd.FFMPEG_CONFIGURE = self.fd.FFMPEG_CONFIGURE + ["--enable-gpl"]
        with self.assertRaisesRegex(SystemExit, "not allowed"):
            self.build()
        self.assertEqual(self.build_calls, [])
        self.assertTrue(self.marker.exists())

    def test_configure_line_as_ffmpeg_records_it(self):
        line = self.fd.ffmpeg_configure_line(["--prefix=/opt/ffmpeg", "--extra-ldflags=-La -Wl,x", "--disable-doc",
                                              "--enable-bsf=a,b", "--extra-cflags=-I_z/include", "--x=it's"])
        self.assertEqual(line, "--prefix=/opt/ffmpeg --extra-ldflags='-La -Wl,x' --disable-doc --enable-bsf='a,b' "
                               "--extra-cflags=-I_z/include --x='it'\\''s'")

    def test_download_and_offline_rebuild(self):
        self.build()
        self.assertEqual(len(self.curl_calls), 2)  # the package + the FFmpeg source
        self.assertEqual(self.curl_calls[1][-1], self.fd.FFMPEG_URL)
        self.build(self.offline)
        self.assertFalse(self.marker.exists())
        commands = [c for c, _ in self.build_calls[-3:]]
        self.assertEqual(commands[0], ["./configure"] + self.fd.FFMPEG_CONFIGURE)
        self.assertEqual(commands[1][0], "make")
        self.assertEqual(commands[2][:2], ["make", "install"])
        src = Path(self.build_calls[-1][1])
        self.assertEqual(src.name, "ffmpeg-8.1.2")
        sysroot = self.out / "sysroot"
        for lib in FF_LIBS:
            pc = (sysroot / f"lib/pkgconfig/lib{lib}.pc").read_text()
            self.assertEqual(pc, "prefix=${pcfiledir}/../..\nexec_prefix=${prefix}\nlibdir=${prefix}/lib\n")
            self.assertTrue((sysroot / f"bin/{lib}-1.dll").is_file())
        self.assertEqual((sysroot / "include/zlib.h").read_bytes(), b"zlib")
        share = sysroot / self.fd.FFMPEG_SHARE
        self.assertEqual((share / "COPYING.LGPLv2.1").read_bytes(), b"LGPL 2.1 text")
        record = dict(line.split("\t", 1) for line in (share / "BUILD.txt").read_text().splitlines())
        self.assertEqual(record, {"source": self.fd.FFMPEG_URL, "sha256": self.fd.FFMPEG_SHA256,
                                  "configure": self.fd.ffmpeg_configure_line()})
        self.assertEqual((sysroot / ".deps-stamp").read_text().strip(), self.fd.stamp())
        self.assertEqual(list(self.out.glob("deps-*")), [])  # the build folder is gone

    def test_changed_ffmpeg_archive_stops_and_retry_works(self):
        original = self.payload
        self.payload = b"rebuilt upstream"
        with self.assertRaisesRegex(SystemExit, "SHA-256 mismatch"):
            self.build()
        self.assertEqual(self.marker.read_bytes(), b"installed")
        self.assertFalse(self.ffmpeg_cache.exists())
        self.assertEqual(self.build_calls, [])
        self.payload = original
        self.build()

    def test_cached_ffmpeg_mismatch_stops(self):
        self.build()
        self.ffmpeg_cache.write_bytes(b"invalid")
        with self.assertRaisesRegex(SystemExit, "SHA-256 mismatch"):
            self.build(self.offline)
        self.assertTrue((self.out / "sysroot/lib/pkgconfig/libavcodec.pc").is_file())

    def test_source_outside_its_folder_stops(self):
        for label, payload in {"other top": ffmpeg_source(top="evil"),
                               "extra top": ffmpeg_source(extra={"evil/x": b"x"})}.items():
            with self.subTest(label):
                self.payload = payload
                self.fd.FFMPEG_SHA256 = sha(payload)
                self.ffmpeg_cache.unlink(missing_ok=True)
                with self.assertRaisesRegex(SystemExit, "Unexpected FFmpeg source archive layout"):
                    self.build()
                self.assertTrue(self.marker.exists())

    def test_failed_ffmpeg_build_keeps_the_previous_sysroot(self):
        self.served["configure fails"] = True
        with self.assertRaisesRegex(SystemExit, "FFmpeg build failed"):
            self.build()
        self.assertEqual(self.marker.read_bytes(), b"installed")
        self.assertEqual(list(self.out.glob("deps-*")), [])

    def test_ffmpeg_never_replaces_a_package_file(self):
        self.served["extra installed"] = ["include/zlib.h"]
        with self.assertRaisesRegex(SystemExit, "would replace a file of an MSYS2 package: include/zlib.h"):
            self.build()
        self.assertTrue(self.marker.exists())

    def test_missing_zlib_stops(self):
        self.package = empty_tar()
        self.write_lock({PKG: sha(self.package)})
        with self.assertRaisesRegex(SystemExit, "zlib for FFmpeg missing"):
            self.build()

    # --- S1.1: MSYS2 packages only from the committed lock ---------------------------
    def test_changed_package_stops(self):
        self.served["package"] = empty_tar() + b"\0" * 512
        with self.assertRaisesRegex(SystemExit, "SHA-256 mismatch: " + re.escape(PKG)):
            self.build()
        self.assertFalse((self.cache / PKG).exists())
        self.assertTrue(self.marker.exists())

    def test_build_never_reads_the_package_database(self):
        self.build()
        self.assertFalse(any(c[-1].endswith("ucrt64.db") for c in self.curl_calls))

    def test_invalid_or_empty_lock_stops(self):
        bad = {
            "empty": "# nothing\n",
            "path": f"{sha(b'x')}  ../{PKG}\n",
            "other repo": f"{sha(b'x')}  evil-1.0-any.pkg.tar.zst\n",
            "short hash": f"abc  {PKG}\n",
            "duplicate": f"{sha(b'x')}  {PKG}\n{sha(b'y')}  {PKG}\n",
        }
        for label, text in bad.items():
            with self.subTest(label):
                self.lock.write_text(text)
                with self.assertRaisesRegex(SystemExit, "lock"):
                    self.build(self.offline)
                self.assertTrue(self.marker.exists())

    def test_committed_lock_is_valid(self):
        fd = load()
        locked = fd.read_lock()
        self.assertGreater(len(locked), 10)
        names = {n.rsplit("-", 3)[0][len(fd.PFX):] for n in locked}
        for root in ("SDL2", "SDL2_image", "SDL2_ttf", "SDL2_net", "libvorbis", "openal", "lua"):
            self.assertIn(root, names)

    def test_stamp_follows_the_lock(self):
        before = self.fd.stamp()
        self.write_lock({PKG: sha(b"other")})
        self.assertNotEqual(self.fd.stamp(), before)

    def test_stamp_follows_the_ffmpeg_pin_and_configure_line(self):
        before = self.fd.stamp()
        self.fd.FFMPEG_CONFIGURE = self.fd.FFMPEG_CONFIGURE + ["--disable-asm"]
        self.assertNotEqual(self.fd.stamp(), before)
        self.fd.FFMPEG_CONFIGURE = self.fd.FFMPEG_CONFIGURE[:-1]
        self.assertEqual(self.fd.stamp(), before)
        self.fd.FFMPEG_SHA256 = sha(b"other")
        self.assertNotEqual(self.fd.stamp(), before)

    def test_update_lock_resolves_and_verifies_transfer(self):
        def db(package_sum):
            data = io.BytesIO()
            with tarfile.open(fileobj=data, mode="w") as t:
                desc = (f"%NAME%\nmingw-w64-ucrt-x86_64-SDL2\n\n%FILENAME%\n{PKG}\n\n"
                        f"%SHA256SUM%\n{package_sum}\n").encode()
                info = tarfile.TarInfo("mingw-w64-ucrt-x86_64-SDL2-1/desc")
                info.size = len(desc)
                t.addfile(info, io.BytesIO(desc))
            return data.getvalue()

        self.lock.unlink()
        self.served["db"] = db(sha(b"something else"))
        with self.assertRaisesRegex(SystemExit, "SHA-256 mismatch"):
            self.build(update=True)
        self.assertFalse(self.lock.exists())
        self.served["db"] = db(sha(self.package))
        self.build(update=True)
        self.assertEqual(self.fd.read_lock(), {PKG: sha(self.package)})
        self.assertIn("--update-lock", self.lock.read_text())

    # --- S1.3: timeouts and bounded retry ---------------------------------------------
    def test_curl_has_timeouts(self):
        self.build()
        for command in self.curl_calls:
            for flag in ("--connect-timeout", "--max-time", "--speed-limit", "--speed-time"):
                self.assertIn(flag, command)
            self.assertEqual(command[command.index("--proto") + 1], "=https")

    def test_transient_failures_are_retried_with_backoff(self):
        self.served["fail"] = 2
        self.build()
        self.assertEqual(self.sleeps, [5, 10])
        self.assertEqual(len(self.curl_calls), 4)  # 2 failures + package + FFmpeg source
        self.assertEqual(self.leftovers(), [])

    def test_retries_are_bounded_and_leave_no_partial_file(self):
        self.served["fail"] = 99
        with self.assertRaisesRegex(SystemExit, "Download failed 4 times"):
            self.build()
        self.assertEqual(self.sleeps, [5, 10, 20])
        self.assertEqual(len(self.curl_calls), 4)
        self.assertEqual(sorted(p.name for p in self.cache.iterdir()), [])
        self.assertTrue(self.marker.exists())

    # --- promotion ---------------------------------------------------------------------
    def test_interrupted_promotion_restores_previous_sysroot(self):
        self.build()
        self.marker.write_bytes(b"installed")
        from os import rename

        def interrupt(src, dest):
            if Path(src).name == "sysroot" and Path(src).parent != self.out:
                raise OSError("promotion interrupted")
            rename(src, dest)

        with patch("os.rename", side_effect=interrupt), self.assertRaisesRegex(OSError, "promotion interrupted"):
            self.build(self.offline)
        self.assertEqual(self.marker.read_bytes(), b"installed")
        self.assertFalse((self.out / "sysroot.previous").exists())

    def test_existing_backup_is_preserved(self):
        backup = self.out / "sysroot.previous"
        backup.mkdir()
        with self.assertRaisesRegex(SystemExit, "Previous dependency tree"):
            self.build(self.offline)
        self.assertTrue(backup.is_dir())
        self.assertTrue(self.marker.exists())


if __name__ == "__main__":
    unittest.main()
