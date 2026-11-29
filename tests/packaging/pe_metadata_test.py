#!/usr/bin/env python3
"""pe_metadata_test.py [--epoch N] [--version X.Y.Z] <file.exe>...: every .exe build-windows.sh makes must carry version information with the
company and product names, an application manifest (asInvoker, no DPI setting), a non-zero build time and a
header checksum that matches the file. Unsigned files without these look anonymous to antivirus heuristics.
Also checks packaging/windows/pe-stamp.py against a hand-made PE header. Standard library only."""
import os, struct, subprocess, sys, tempfile
import xml.etree.ElementTree as ET
sys.dont_write_bytecode = True   # no __pycache__ next to pe-stamp.py

HERE = os.path.dirname(os.path.abspath(__file__))
STAMP = os.path.join(HERE, '..', '..', 'packaging', 'windows', 'pe-stamp.py')
import importlib.util
spec = importlib.util.spec_from_file_location('pe_stamp', STAMP)
pe_stamp = importlib.util.module_from_spec(spec); spec.loader.exec_module(pe_stamp)

failures = 0


def check(cond, what):
    global failures
    print(('ok   ' if cond else 'FAIL ') + what)
    if not cond:
        failures += 1


def sections(d, pe):
    nsec = struct.unpack_from('<H', d, pe + 6)[0]
    opt = struct.unpack_from('<H', d, pe + 20)[0]
    out = []
    for i in range(nsec):
        o = pe + 24 + opt + 40 * i
        out.append(struct.unpack_from('<IIII', d, o + 8))   # vsize, va, rawsize, rawptr
    return out


def rva_to_off(secs, rva):
    for vs, va, rs, rp in secs:
        if va <= rva < va + max(vs, rs):
            return rva - va + rp
    raise ValueError('rva %x outside sections' % rva)


def resources(d, pe):
    """{type id: [raw data of each language entry]}"""
    magic = struct.unpack_from('<H', d, pe + 24)[0]
    dd = pe + 24 + (112 if magic == 0x20B else 96)
    rva, size = struct.unpack_from('<II', d, dd + 2 * 8)
    if not rva:
        return {}
    secs = sections(d, pe)
    base = rva_to_off(secs, rva)

    def entries(off):
        named, ids = struct.unpack_from('<HH', d, off + 12)
        for i in range(named + ids):
            name, ptr = struct.unpack_from('<II', d, off + 16 + 8 * i)
            yield name, ptr

    res = {}
    for tid, p1 in entries(base):
        for rid, p2 in entries(base + (p1 & 0x7FFFFFFF)):
            for _, p3 in entries(base + (p2 & 0x7FFFFFFF)):
                drva, dsize = struct.unpack_from('<II', d, base + p3)
                o = rva_to_off(secs, drva)
                res.setdefault(tid, []).append(bytes(d[o:o + dsize]))
                res.setdefault((tid, rid), []).append(bytes(d[o:o + dsize]))
    return res


GUIDS = {'{8e0f7a12-bfb3-4fe8-b9a5-48fd50a15a9a}', '{1f676c76-80e1-4239-95bb-83d0f6d0da78}',
         '{4a2f28e3-53b9-4441-ba9c-d69d4a4a6e38}', '{35138b9a-5d96-4fbd-8e2d-a2440225f93a}'}   # Win10/11, 8.1, 8, 7


def ver_strings(blob):
    """VS_VERSIONINFO -> ({StringFileInfo key: value}, (file version tuple), (product version tuple))"""
    out = {}

    def node(off):
        length, vlen, typ = struct.unpack_from('<HHH', blob, off)
        end = blob.index(b'\0\0', off + 6)
        while (end - off - 6) % 2:
            end = blob.index(b'\0\0', end + 1)
        key = blob[off + 6:end].decode('utf-16-le')
        val = (end + 2 + 3) & ~3
        return length, vlen, typ, key, val

    length, vlen, typ, key, val = node(0)
    if key != 'VS_VERSION_INFO':
        return out, None, None
    ms_f, ls_f, ms_p, ls_p = struct.unpack_from('<IIII', blob, val + 8)
    fv = (ms_f >> 16, ms_f & 0xFFFF, ls_f >> 16, ls_f & 0xFFFF)
    pv = (ms_p >> 16, ms_p & 0xFFFF, ls_p >> 16, ls_p & 0xFFFF)

    def walk(off, end, depth):
        while off < end:
            ln, vl, ty, k, v = node(off)
            if ln == 0:
                break
            if depth == 2:   # String: key + text value
                out[k] = blob[v:v + max(vl - 1, 0) * 2].decode('utf-16-le')
            else:
                walk((v + (vl * (2 if ty == 1 else 1)) + 3) & ~3, off + ln, depth + 1)
            off = (off + ln + 3) & ~3
    walk((val + vlen + 3) & ~3, length, 0)
    return out, fv, pv


def check_exe(path, epoch=None, version=None):
    name = os.path.basename(path)
    with open(path, 'rb') as f:
        d = f.read()
    pe = struct.unpack_from('<I', d, 0x3C)[0]
    check(d[pe:pe + 4] == b'PE\0\0', name + ': PE file')
    ts = struct.unpack_from('<I', d, pe + 8)[0]
    check(ts >= 1704067200, name + ': build time set (%d)' % ts)
    if epoch is not None:
        check(ts == epoch, name + ': build time is the source time %d' % epoch)
    csum_off = pe + 24 + 64
    check(struct.unpack_from('<I', d, csum_off)[0] == pe_stamp.pe_checksum(d, csum_off), name + ': header checksum matches')
    res = resources(d, pe)
    ver = b''.join(res.get(16, []))
    for key in ('CompanyName', 'ProductName', 'FileDescription', 'OriginalFilename', 'LegalCopyright', 'FileVersion'):
        check(key.encode('utf-16-le') in ver, name + ': version information has ' + key)
    check('Amelia Aura'.encode('utf-16-le') in ver and 'UA Reforged'.encode('utf-16-le') in ver, name + ': company and product names')
    strings, fv, pv = ver_strings(res.get(16, [b''])[0]) if res.get(16) else ({}, None, None)
    check(strings.get('CompanyName') == 'Amelia Aura' and strings.get('ProductName') == 'UA Reforged', name + ': CompanyName / ProductName fields')
    check(strings.get('OriginalFilename') == name, name + ': OriginalFilename field is ' + name)
    if version is not None:
        want = tuple(int(x) for x in (version.split('.') + ['0'] * 4)[:4])
        check(strings.get('FileVersion') == version and strings.get('ProductVersion') == version, name + ': FileVersion / ProductVersion fields are ' + version)
        check(fv == want and pv == want, name + ': fixed file/product version %s' % (want,))
    mans = res.get((24, 1), [])
    check(len(mans) == 1 and len(res.get(24, [])) == 1, name + ': exactly one manifest, resource id 1')
    man = mans[0] if mans else b''
    try:
        root = ET.fromstring(man)
        ns = {'v1': 'urn:schemas-microsoft-com:asm.v1', 'v3': 'urn:schemas-microsoft-com:asm.v3', 'c': 'urn:schemas-microsoft-com:compatibility.v1'}
        lvl = root.find('.//v3:requestedExecutionLevel', ns)
        check(lvl is not None and lvl.get('level') == 'asInvoker' and lvl.get('uiAccess') == 'false', name + ': manifest XML asInvoker')
        got = {e.get('Id').lower() for e in root.findall('.//c:supportedOS', ns)}
        check(got == GUIDS, name + ': manifest XML lists Windows 7, 8, 8.1 and 10/11')
        if version is not None:
            ident = root.find('v1:assemblyIdentity', ns)
            want = '.'.join((version.split('.') + ['0'] * 4)[:4])
            check(ident is not None and ident.get('version') == want, name + ': manifest version ' + want)
    except ET.ParseError as e:
        check(False, name + ': manifest is XML (%s)' % e)
    check(b'requestedExecutionLevel level="asInvoker"' in man, name + ': manifest asks for no elevation')
    check(b'8e0f7a12-bfb3-4fe8-b9a5-48fd50a15a9a' in man, name + ': manifest lists Windows 10/11')
    check(b'dpiAware' not in man and b'dpiAwareness' not in man, name + ': manifest leaves DPI as before')
    check(14 in res, name + ': icon')


def self_test():
    # a minimal PE32+ header: pe-stamp writes the time and a checksum that the standard algorithm gives
    d = bytearray(1024)
    d[0:2] = b'MZ'; struct.pack_into('<I', d, 0x3C, 0x80); d[0x80:0x84] = b'PE\0\0'
    struct.pack_into('<H', d, 0x80 + 24, 0x20B)
    with tempfile.TemporaryDirectory() as t:
        p = os.path.join(t, 'x.exe')
        open(p, 'wb').write(d)
        subprocess.check_call([sys.executable, '-I', STAMP, p, '1795507715'])
        e = open(p, 'rb').read()
    check(struct.unpack_from('<I', e, 0x88)[0] == 1795507715, 'pe-stamp: time written')
    # reference: all 16-bit words folded, + length; only the "PE" signature + magic + time are non-zero
    words = (0x5A4D + 0x80 + 0x4550 + 0x20B + (1795507715 & 0xFFFF) + (1795507715 >> 16))
    while words > 0xFFFF:
        words = (words & 0xFFFF) + (words >> 16)
    check(struct.unpack_from('<I', e, 0x80 + 88)[0] == words + 1024, 'pe-stamp: checksum')


self_test()
args = sys.argv[1:]
opt = {}
while args and args[0] in ('--epoch', '--version'):
    opt[args[0]] = args[1]; args = args[2:]
if len(args) < 1:
    check(False, 'no .exe given (CI passes the starter and the engine)')
for a in args:
    check_exe(a, int(opt['--epoch']) if '--epoch' in opt else None, opt.get('--version'))
print('%d failure(s)' % failures)
sys.exit(1 if failures else 0)
