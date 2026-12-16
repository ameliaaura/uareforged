"""Check the language converter without needing game data."""

from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch

import getlocale


class LocaleTest(unittest.TestCase):
    def test_string_slots_and_output(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp) / "folder.with.dots"
            folder.mkdir()
            src = folder / "test.language.dll"
            src.touch()
            encoded = "abc\n©".encode("utf-16le")
            table = struct.pack("<HH", 0, len(encoded) // 2) + encoded + bytes(28)
            def entry(number, child):
                return struct.pack("<14xHII", 1, number, child)
            resources = entry(6, 24) + entry(3, 48) + entry(1, 72) + struct.pack("<II8x", 88, len(table)) + table
            with patch.object(getlocale, "resource_section", return_value=(0, resources)), \
                    patch("sys.argv", ["getlocale.py", str(src)]):
                getlocale.main()
            self.assertEqual(src.with_suffix(".lng").read_bytes(), "33  = abc\\©\n".encode("utf-8"))

    def test_failed_conversion_keeps_previous_output(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "broken.dll"
            dst = src.with_suffix(".lng")
            src.write_bytes(b"not a language")
            dst.write_bytes(b"keep")
            with self.assertRaises(ValueError):
                getlocale.convert(src, dst)
            self.assertEqual(dst.read_bytes(), b"keep")
            with self.assertRaises(ValueError):
                getlocale.convert(src, src)
            self.assertEqual(src.read_bytes(), b"not a language")
            self.assertEqual(set(src.parent.iterdir()), {src, dst})


if __name__ == "__main__":
    unittest.main()
