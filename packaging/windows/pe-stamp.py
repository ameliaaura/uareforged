#!/usr/bin/env python3
"""pe-stamp.py <file.exe> <unix time>: set a PE file's COFF TimeDateStamp to the given time and rewrite its
CheckSum to match the file (the Windows image checksum). build-windows.sh uses the source commit time, so the
release files carry a real, reproducible build time instead of 0 and a checksum that is correct."""
import struct, sys


def pe_checksum(data, csum_off):
    total = 0
    n = len(data)
    padded = data + (b'\0' if n % 2 else b'')
    for i in range(0, len(padded), 2):
        if i == csum_off or i == csum_off + 2:
            continue
        total += padded[i] | (padded[i + 1] << 8)
        total = (total & 0xFFFF) + (total >> 16)
    total = (total & 0xFFFF) + (total >> 16)
    return (total + n) & 0xFFFFFFFF


def main():
    path, when = sys.argv[1], int(sys.argv[2])
    if not 0 < when < 2**32:
        sys.exit('pe-stamp: time out of range')
    with open(path, 'rb') as f:
        data = bytearray(f.read())
    pe = struct.unpack_from('<I', data, 0x3C)[0]
    if data[pe:pe + 4] != b'PE\0\0':
        sys.exit('pe-stamp: %s is not a PE file' % path)
    struct.pack_into('<I', data, pe + 8, when)
    csum_off = pe + 24 + 64            # optional header + 64 = CheckSum (PE32 and PE32+)
    struct.pack_into('<I', data, csum_off, 0)
    struct.pack_into('<I', data, csum_off, pe_checksum(bytes(data), csum_off))
    with open(path, 'wb') as f:
        f.write(data)


if __name__ == '__main__':
    main()
