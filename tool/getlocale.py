#!/usr/bin/env python3
"""Convert a game language DLL's string tables to the engine's UTF-8 .lng format."""

import argparse
import os
from pathlib import Path
import struct
import tempfile


def read_exact(stream, size):
    data = stream.read(size)
    if len(data) != size:
        raise ValueError("incomplete language file")
    return data


def read_number(stream, size):
    return int.from_bytes(read_exact(stream, size), "little")


def resource_section(stream):
    if read_exact(stream, 2) != b"MZ":
        raise ValueError("expected a language DLL")
    stream.seek(0x3C)
    header = read_number(stream, 4)
    stream.seek(header)
    if read_exact(stream, 4) != b"PE\0\0":
        raise ValueError("missing DLL header")
    stream.seek(header + 6)
    sections = read_number(stream, 2)
    stream.seek(header + 20)
    optional_size = read_number(stream, 2)
    stream.seek(header + 24 + optional_size)
    for _ in range(sections):
        name, address, size, start = struct.unpack("<8s4xIII16x", read_exact(stream, 40))
        if name.rstrip(b"\0") == b".rsrc":
            return address, read_exact_at(stream, start, size)
    raise ValueError("no language resources")


def read_exact_at(stream, offset, size):
    stream.seek(offset)
    return read_exact(stream, size)


def numbered_entries(resources, offset):
    # Names precede the numbered entries. The game uses numbered string tables.
    named, count = struct.unpack_from("<HH", resources, offset + 12)
    first = offset + 16 + 8 * named
    for i in range(count):
        number, child = struct.unpack_from("<II", resources, first + i * 8)
        yield number, child & 0x7FFFFFFF


def strings(stream):
    address, data = resource_section(stream)
    for kind, tables in numbered_entries(data, 0):
        if kind != 6:  # RT_STRING
            continue
        for block, languages in numbered_entries(data, tables):
            for _, entry in numbered_entries(data, languages):
                location, length = struct.unpack_from("<II", data, entry)
                pos = location - address
                end = pos + length
                if not block or pos < 0 or end > len(data):
                    raise ValueError("invalid language table")
                # Each block holds 16 length-prefixed UTF-16 strings, including empty slots.
                for slot in range(16):
                    if pos == end:
                        break
                    size = 2 * struct.unpack_from("<H", data, pos)[0]
                    pos += 2
                    if pos + size > end:
                        raise ValueError("incomplete translation")
                    if size:
                        text = data[pos:pos + size].decode("utf-16le").replace("\n", "\\")
                        yield 16 * (block - 1) + slot, text
                    pos += size


def convert(source, destination):
    if destination.exists() and source.samefile(destination):
        raise ValueError("input and output must be different files")
    with source.open("rb") as stream, tempfile.TemporaryDirectory(dir=destination.parent) as stage:
        path = Path(stage) / "locale.lng"
        with path.open("w", encoding="utf-8", newline="\n") as out:
            for number, text in strings(stream):
                out.write(f"{number}  = {text}\n")
        if not path.stat().st_size:
            raise ValueError("no translations found")
        os.replace(path, destination)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, metavar="locale.dll")
    parser.add_argument("destination", nargs="?", type=Path, metavar="locale.lng")
    args = parser.parse_args()
    try:
        convert(args.source, args.destination or args.source.with_suffix(".lng"))
    except (OSError, ValueError, struct.error) as error:
        parser.exit(1, f"{args.source}: {error}\n")


if __name__ == "__main__":
    main()
