"""Check packaging/check-notices.sh and the licence texts the Mac, Linux and Windows packages ship. Offline, no build
needed.

A licence that asks for its text in every copy (MIT, BSD, curl, Apache) is not met by one line that points to a web
page; such stand-ins once shipped in the Mac and Linux packages. These tests plant one and expect the check to fail.
"""
import hashlib
import importlib.util
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
CHECK = ROOT / "packaging/check-notices.sh"
LINUX_TEXTS = ROOT / "packaging/linux/licenses"
WINDOWS_TEXTS = ROOT / "packaging/windows/licenses"
# the line the packages shipped instead of Lua's licence text
STAND_IN = "Lua 5.5.0 - MIT licence, see https://www.lua.org/license.html\n"


def run_check(notices, files, label, folder=None):
    args = ["bash", str(CHECK), str(notices), str(files), label] + ([str(folder)] if folder else [])
    return subprocess.run(args, capture_output=True, text=True)


def function_from(script, name):
    """The shell function `name` as defined in a build script (one place to change it per script)."""
    text = script.read_text()
    m = re.search(r"^%s\(\) \{\n.*?^\}\n" % re.escape(name), text, re.M | re.S)
    if not m:
        raise AssertionError(f"{name}() not found in {script}")
    return m.group(0)


class Package:
    """A package folder on disk plus its notices list and file list, as the build scripts make them."""

    def __init__(self, tmp, files):
        self.dir = Path(tmp) / "UA Reforged.app"  # a space in the path, like the Mac app
        for rel, data in files.items():
            p = self.dir / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_text(data)
        self.notices = Path(tmp) / "notices.txt"
        self.notices.write_text("# comment\n" + "".join(f"{rel}\n" for rel in files))
        self.files = Path(tmp) / "files.txt"
        self.files.write_text("".join(f"{rel}\n" for rel in files))

    def check(self, with_folder=True):
        return run_check(self.notices, self.files, "test", self.dir if with_folder else None)


def real_text():
    return (ROOT / "packaging/quest/licenses/LICENSE-MIT-Lua.txt").read_text()


class CheckNoticesTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()

    def tearDown(self):
        shutil.rmtree(self.tmp)

    def package(self, files):
        return Package(self.tmp, files)

    def test_real_texts_pass(self):
        r = self.package({
            "licenses/lua-5.5.0.txt": real_text(),
            "engine/fonts/LICENSE-OFL.txt": real_text(),
            "licenses/third-party-sources.sha256": "0" * 64 + "  x.tar.gz\n",  # a checksum list, not a licence
            "SOURCE.txt": "Source code: https://example.org/src\n",  # a short notice outside licenses/ is fine
        }).check()
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("real texts", r.stdout)

    def test_planted_one_line_stand_in_fails(self):
        r = self.package({"licenses/SDL2.txt": real_text(), "licenses/lua-5.5.0.txt": STAND_IN}).check()
        self.assertEqual(r.returncode, 1)
        self.assertIn("stand-in", r.stderr)
        self.assertIn("licenses/lua-5.5.0.txt", r.stderr)
        self.assertNotIn("licenses/SDL2.txt", r.stderr)

    def test_presence_only_without_folder(self):
        # without a folder the file only has to be there
        r = self.package({"licenses/lua-5.5.0.txt": STAND_IN}).check(with_folder=False)
        self.assertEqual(r.returncode, 0, r.stderr)

    def test_short_text_fails(self):
        r = self.package({"LICENSE-engine.txt": "MIT licence\n"}).check()
        self.assertEqual(r.returncode, 1)
        self.assertIn("stand-in", r.stderr)

    def test_long_link_line_fails(self):
        line = "curl 8.21.0 " + "(static build) " * 15 + "- curl licence, see https://curl.se/docs/copyright.html\n"
        self.assertGreater(len(line), 200)
        r = self.package({"usr/share/x/licenses/curl.txt": line}).check()
        self.assertEqual(r.returncode, 1)
        self.assertIn("stand-in", r.stderr)

    # upstream pointer files, as two MSYS2 packages ship them in the Windows package
    PCRE2_POINTER = "PCRE2 LICENCE\n\nPlease see the file LICENCE in the PCRE2 distribution for licensing details.\n\nEnd\n"
    ASPRINTF_POINTER = "The libasprintf package is under the LGPL, see file COPYING.LIB.\n"

    def test_pointer_with_its_target_beside_it_passes(self):
        r = self.package({
            "licenses/pcre2/COPYING": self.PCRE2_POINTER,
            "licenses/pcre2/LICENCE.md": real_text(),  # the name it points to, with an extension
            "licenses/gettext-runtime/libasprintf/COPYING": self.ASPRINTF_POINTER,
            "licenses/gettext-runtime/libasprintf/COPYING.LIB": real_text(),
        }).check()
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("real texts", r.stdout)

    def test_pointer_without_its_target_fails(self):
        pkg = self.package({
            "licenses/gettext-runtime/libasprintf/COPYING": self.ASPRINTF_POINTER,
            "licenses/gettext-runtime/COPYING.LIB": real_text(),  # another folder does not count
        })
        r = pkg.check()
        self.assertEqual(r.returncode, 1)
        self.assertIn("stand-in", r.stderr)
        self.assertIn("libasprintf/COPYING", r.stderr)

    def test_pointer_to_a_stand_in_fails(self):
        r = self.package({
            "licenses/pcre2/COPYING": self.PCRE2_POINTER,
            "licenses/pcre2/LICENCE": STAND_IN,
        }).check()
        self.assertEqual(r.returncode, 1)
        self.assertIn("licenses/pcre2/COPYING", r.stderr)

    def test_web_link_fails_even_with_a_file_beside_it(self):
        r = self.package({
            "licenses/lua/COPYING": "Lua is MIT, see file LICENSE or https://www.lua.org/license.html\n",
            "licenses/lua/LICENSE": real_text(),
            "licenses/lua-5.5.0.txt": STAND_IN,
        }).check()
        self.assertEqual(r.returncode, 1)
        self.assertIn("licenses/lua/COPYING", r.stderr)
        self.assertIn("licenses/lua-5.5.0.txt", r.stderr)
        self.assertNotIn("licenses/lua/LICENSE ", r.stderr)

    def test_missing_file_fails(self):
        pkg = self.package({"licenses/lua-5.5.0.txt": real_text()})
        pkg.notices.write_text(pkg.notices.read_text() + "licenses/curl.txt\n")
        r = pkg.check()
        self.assertEqual(r.returncode, 1)
        self.assertIn("missing: licenses/curl.txt", r.stderr)


class BuildScriptsTest(unittest.TestCase):
    def test_no_stand_in_lines_in_packaging(self):
        hits = []
        for p in sorted((ROOT / "packaging").rglob("*")):
            if p.is_file() and p.suffix in (".sh", ".py", ".nsi", ".cmake", ".txt", ""):
                for n, line in enumerate(p.read_text(errors="replace").splitlines(), 1):
                    if re.search(r"printf\b.*see https?://", line) and re.search(r"licen[cs]e", line, re.I):
                        hits.append(f"{p.relative_to(ROOT)}:{n}")
        self.assertEqual(hits, [], "a licence file is written as a one-line link")

    def test_mac_and_linux_check_the_texts(self):
        for script, folder in (("packaging/macos/build-mac.sh", '"$APP"'), ("packaging/linux/build-linux.sh", '"$APPDIR"')):
            text = (ROOT / script).read_text()
            self.assertRegex(text, r'check-notices\.sh" [^\n]* %s \|\| die' % re.escape(folder), script)

    def test_windows_checks_the_texts_of_stage_zip_and_installer(self):
        text = (ROOT / "packaging/windows/build-windows.sh").read_text()
        for label, folder in (("stage", '"$STAGE"'), ("zip", '"$GEN/zip-x/UA Reforged"'), ("installer", '"$GEN/setup-x"')):
            self.assertRegex(text, r'check-notices\.sh" [^\n]* "%s" %s \|\|' % (label, re.escape(folder)), label)
        self.assertNotIn("NO_LICENCE_PKGS", text)
        self.assertNotIn("see the package's source", text)

    def test_lua_licence_extraction(self):
        body = real_text().rstrip("\n").split("\n")
        header = "/*\n** Lua - A Scripting Language\n*/\n\n#define LUA_VERSION_NUM 505\n\n"
        framed = "/" + "*" * 78 + "\n" + "".join(("* " + l if l else "*") + "\n" for l in body) + "*" * 78 + "/\n\n\n#endif\n"
        for script in ("packaging/macos/build-mac.sh", "packaging/linux/build-linux.sh"):
            fn = function_from(ROOT / script, "lua_licence")
            with tempfile.TemporaryDirectory() as tmp:
                good, bad = Path(tmp) / "lua.h", Path(tmp) / "bad.h"
                good.write_text(header + framed)
                bad.write_text(header)  # no licence block: the build must stop, not write a stand-in
                r = subprocess.run(["bash", "-c", fn + 'lua_licence "$1"', "x", str(good)], capture_output=True, text=True)
                self.assertEqual(r.returncode, 0, script)
                self.assertEqual(r.stdout, real_text(), script)
                r = subprocess.run(["bash", "-c", fn + 'lua_licence "$1"', "x", str(bad)], capture_output=True, text=True)
                self.assertNotEqual(r.returncode, 0, script)
                self.assertEqual(r.stdout, "", script)


class LinuxTextsTest(unittest.TestCase):
    def sums(self):
        out = {}
        for line in (LINUX_TEXTS / "SHA256SUMS").read_text().splitlines():
            sha, name = line.split("  ", 1)
            out[name] = sha
        return out

    def test_texts_match_their_checksums(self):
        sums = self.sums()
        self.assertTrue(sums)
        on_disk = {p.name for p in LINUX_TEXTS.glob("*.txt")}
        self.assertEqual(set(sums), on_disk, "every text in packaging/linux/licenses is listed in SHA256SUMS")
        for name, sha in sums.items():
            self.assertEqual(hashlib.sha256((LINUX_TEXTS / name).read_bytes()).hexdigest(), sha, name)

    def test_every_text_is_in_the_notices_list_and_real(self):
        notices = (ROOT / "packaging/linux/notices.txt").read_text().splitlines()
        for name in self.sums():
            self.assertIn(f"usr/share/ua-reforged/licenses/{name}", notices, name)
            data = (LINUX_TEXTS / name).read_text()
            self.assertGreaterEqual(len(data.encode()), 200, name)
            self.assertNotRegex(data[:300], r"^.{0,200}see https?://", name)


class WindowsTextsTest(unittest.TestCase):
    """The committed texts no bundled package carries: the MinGW-w64 runtime built into the programs,
    and the bundled MSYS2 packages that ship none (OpenAL Soft, libvorbis)."""

    def sums(self):
        out = {}
        for line in (WINDOWS_TEXTS / "SHA256SUMS").read_text().splitlines():
            sha, name = line.split("  ", 1)
            out[name] = sha
        return out

    def test_texts_match_their_checksums(self):
        sums = self.sums()
        on_disk = {str(p.relative_to(WINDOWS_TEXTS)) for p in WINDOWS_TEXTS.rglob("*")
                   if p.is_file() and p.name not in ("SHA256SUMS", "README.md")}
        self.assertEqual(set(sums), on_disk, "every text in packaging/windows/licenses is listed in SHA256SUMS")
        for pkg in ("openal/COPYING", "libvorbis/COPYING", "mingw-w64/COPYING.MinGW-w64-runtime"):
            self.assertIn(pkg, sums)
        for name, sha in sums.items():
            self.assertEqual(hashlib.sha256((WINDOWS_TEXTS / name).read_bytes()).hexdigest(), sha, name)

    def test_every_text_is_in_the_notices_list_and_real(self):
        notices = (ROOT / "packaging/windows/notices.txt").read_text().splitlines()
        for name in self.sums():
            self.assertIn(f"licenses/{name}", notices, name)
            data = (WINDOWS_TEXTS / name).read_text()
            self.assertGreaterEqual(len(data.encode()), 1000, name)
            self.assertNotIn("\r", data, name)
            # not .txt or .md: the build's CRLF pass leaves them byte for byte as committed
            self.assertNotIn(Path(name).suffix, (".txt", ".md"), name)

    def test_mingw_runtime_text_is_for_the_checked_compiler(self):
        build = (ROOT / "packaging/windows/build-windows.sh").read_text()
        version = re.search(r'^MINGW_RUNTIME="([0-9.]+)"$', build, re.M).group(1)
        self.assertIn(f"## MinGW-w64 runtime {version} ", (WINDOWS_TEXTS / "README.md").read_text())
        self.assertRegex(build, r'\[ "\$mingw" = "\$MINGW_RUNTIME" \] \|\| die')
        text = (WINDOWS_TEXTS / "mingw-w64/COPYING.MinGW-w64-runtime").read_text()
        self.assertTrue(text.startswith("MinGW-w64 runtime licensing\n"))


class FFmpegLicenceTest(unittest.TestCase):
    """Every desktop package ships FFmpeg's LGPL 2.1 text from its source, under one name; the Windows
    build checks the bundled FFmpeg DLLs (imports, configuration) before anything is packaged."""

    def test_every_platform_ships_the_lgpl_2_1_text(self):
        for notices in ("packaging/macos/notices.txt", "packaging/linux/notices.txt", "packaging/windows/notices.txt"):
            lines = (ROOT / notices).read_text().splitlines()
            self.assertEqual([l for l in lines if "ffmpeg" in l.lower()],
                             [l for l in lines if l.endswith("licenses/ffmpeg-8.1.2-LGPL-2.1.txt")], notices)
            self.assertEqual(len([l for l in lines if "ffmpeg" in l.lower()]), 1, notices)

    def fetcher(self):
        sys.dont_write_bytecode = True
        spec = importlib.util.spec_from_file_location("fetch_deps", ROOT / "packaging/windows/fetch-deps.py")
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module

    @staticmethod
    def configure_options(script):
        """The options of a Mac/Linux FFmpeg configure line that say what is built (from
        --disable-autodetect to the end of the configure command)."""
        text = (ROOT / script).read_text()
        start = text.index('cd "$SRCDIR/ffmpeg-8.1.2" && ./configure')
        options = text[start:text.index(">_build.log", start)].replace("\\\n", " ").split()
        return options[options.index("--disable-autodetect"):]

    def test_windows_builds_the_mac_and_linux_ffmpeg(self):
        """Windows builds FFmpeg from the same source pin with the same feature options."""
        fd = self.fetcher()
        for script in ("packaging/macos/build-mac.sh", "packaging/linux/build-linux.sh"):
            with self.subTest(script):
                self.assertIn(f"ffmpeg-8.1.2|{fd.FFMPEG_URL}|{fd.FFMPEG_SHA256}\n", (ROOT / script).read_text())
                self.assertEqual(self.configure_options(script), fd.FFMPEG_FEATURES)

    def test_no_check_names_the_old_text(self):
        hits = [str(p.relative_to(ROOT)) for d in ("packaging", "tests", ".github", "docs") for p in (ROOT / d).rglob("*")
                if p.is_file() and p.suffix in ("", ".sh", ".py", ".txt", ".md", ".yml", ".nsi", ".ps1")
                and p.name not in ("notices_test.py", "windows_fetch_test.py") and "FFmpeg-8.1-LGPL" in p.read_text(errors="replace")]
        self.assertEqual(hits, [])

    def test_windows_build_checks_the_ffmpeg_dlls(self):
        text = (ROOT / "packaging/windows/build-windows.sh").read_text()
        self.assertIn('cp "$FFMPEG_SHARE/COPYING.LGPLv2.1" "$STAGE/licenses/ffmpeg-8.1.2-LGPL-2.1.txt"', text)
        body = text[text.index("ffmpeg_check() {"):text.index("\n}\n", text.index("ffmpeg_check() {"))]
        for needed in ('"$SYSTEM_DLLS"', '"$FFMPEG_DLLS"', '"$FFMPEG_MAY_IMPORT"', "|| die",
                       "--enable-(lib[^ ]*|gpl|version3|nonfree)", "ffmpeg_build configure",
                       "license: LGPL version 2\\.1 or later", '[ "$n" -eq 5 ]'):
            self.assertIn(needed, body)
        self.assertRegex(text, r"\n    ffmpeg_check\n")  # run in stage(), after the DLL walk
        allowed = re.search(r"^FFMPEG_MAY_IMPORT='\^\(([^)]*)\)", text, re.M).group(1).split("|")
        self.assertEqual(sorted(allowed), ["libgcc_s_seh-1", "libwinpthread-1", "zlib1"])


if __name__ == "__main__":
    unittest.main()
