#!/usr/bin/env python3
"""UA Reforged - make a Reforge pack update (a "pack patch") from two pack versions (release time). Python 3.7 or later.

    python3 -I tools/make-pack-patch.py <old pack> <new pack> <out dir> --from 0.8.0 --to 0.8.1 \
        --label "0.8.1 (2026-11-23)" [--date 2026-11-23]

<old pack> and <new pack> are pack folders in the installed or staged layout (MANIFEST.tsv, LINKS.tsv, hd-models/ ...).
The result, UA-Reforged-pack-patch-<from>-to-<to>.zip in <out dir>, holds:
    PATCH.tsv        "UA Reforged pack patch 3", then one each of from / to / version / base_manifest /
                     target_manifest (SHA-256 of the two packs' MANIFEST.tsv), then
                       top  <name> <bytes> <sha256>     every top-level file of the new pack (README, LINKS.tsv ...)
                       put  <path> <bytes> <sha256>     every file in the zip: a stored file of the new pack whose content
                                                        differs from the old pack's file at that path (or is new)
    files/<path>     those files
The launchers build the new pack next to the installed one (unchanged files hard-linked from it), check EVERY file of
the result against the new MANIFEST.tsv (whose SHA-256 is signed) and the top lines, and only then switch folders.
Refused: paths a launcher would refuse (letters, digits, . _ - only; no part ending in "."; no Windows device names
such as CON or LPT1, with any extension), two paths of the new pack that differ only in letter case, the launchers' own
names. The zip is reproducible: sorted names, one fixed date. Exit 1 when the two folders are the same pack.
"""
import argparse
import hashlib
import os
import re
import sys
import zipfile

if sys.version_info < (3, 7):
    sys.exit('make-pack-patch.py needs Python 3.7 or later')

TOP_SKIP = {'PACK-VERSION', '.links-done'}
RESERVED = {'pack-version', '.links-done'}
DEVICES = re.compile(r'(con|prn|aux|nul|com[1-9]|lpt[1-9])', re.I)
VERSION = re.compile(r'[0-9]{1,6}(\.[0-9]{1,6}){1,3}')
SAFE = re.compile(r'[A-Za-z0-9_-][A-Za-z0-9._-]*(/[A-Za-z0-9_-][A-Za-z0-9._-]*)*')


def portable(path):
    if len(path) > 240 or not SAFE.fullmatch(path):
        return False
    for part in path.split('/'):
        if part.endswith('.') or DEVICES.fullmatch(part.split('.')[0]):
            return False
    return True


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''):
            h.update(b)
    return h.hexdigest()


def manifest(pack):
    """path -> (bytes, sha256, kind 'file'|'link', target or '') from MANIFEST.tsv, plus the top-level files."""
    rows = {}
    with open(os.path.join(pack, 'MANIFEST.tsv'), encoding='utf-8', newline='') as f:
        head = f.readline().rstrip('\r\n').split('\t')
        ip, ib, ih, ist = head.index('path'), head.index('bytes'), head.index('sha256'), head.index('stored')
        for line in f:
            c = line.rstrip('\r\n').split('\t')
            if len(c) <= ist:
                continue
            st = c[ist]
            if st == 'file':
                rows[c[ip]] = (int(c[ib]), c[ih], 'file', '')
            elif st.startswith('link:'):
                rows[c[ip]] = (int(c[ib]), c[ih], 'link', st[5:])
            else:
                sys.exit('unknown stored kind %r for %s' % (st, c[ip]))
    for name in sorted(os.listdir(pack)):
        p = os.path.join(pack, name)
        if name in TOP_SKIP or name.startswith('.') or not os.path.isfile(p) or os.path.islink(p):
            continue
        rows[name] = (os.path.getsize(p), sha256(p), 'file', '')
    return rows


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('old'); ap.add_argument('new'); ap.add_argument('out')
    ap.add_argument('--from', dest='frm', required=True); ap.add_argument('--to', required=True)
    ap.add_argument('--label', required=True, help='the new PACK-VERSION line, e.g. "0.8.1 (2026-11-23)"')
    ap.add_argument('--date', default=None, help='zip entry date YYYY-MM-DD (default: from --label)')
    a = ap.parse_args()
    for v in (a.frm, a.to):
        if not VERSION.fullmatch(v):
            sys.exit('bad version: ' + v)
    if tuple(int(x) for x in a.to.split('.')) <= tuple(int(x) for x in a.frm.split('.')):
        sys.exit('--to must be newer than --from')
    if not re.fullmatch(re.escape(a.to) + r'( \([0-9]{4}-[0-9]{2}-[0-9]{2}\))?', a.label):
        sys.exit('--label must be "<to>" or "<to> (YYYY-MM-DD)"')
    date = a.date or (a.label.split('(')[1].rstrip(')') if '(' in a.label else '2026-01-01')
    y, m, d = (int(x) for x in date.split('-'))

    old, new = manifest(a.old), manifest(a.new)
    seen = {}
    for path in new:
        if not portable(path):
            sys.exit('path the launchers would refuse: ' + path)
        if path.lower() in RESERVED:
            sys.exit('path uses a name the launchers keep for themselves: ' + path)
        if path.lower() in seen:
            sys.exit('two paths of the new pack differ only in letter case: %s / %s' % (seen[path.lower()], path))
        seen[path.lower()] = path
    tops = sorted(p for p in new if '/' not in p)
    puts = []
    for path in sorted(new):
        nb, nh, nk, nt = new[path]
        if nk == 'link':
            t = new.get(nt)
            if not t or t[1] != nh or t[2] != 'file':
                sys.exit('shared file with a bad target: %s -> %s' % (path, nt))
            continue
        o = old.get(path)
        if o and o[1] == nh:
            continue   # the installed file has this content (it is linked into the new pack and checked there)
        real = os.path.join(a.new, path)
        if sha256(real) != nh or os.path.getsize(real) != nb:
            sys.exit('the new pack does not match its MANIFEST.tsv: ' + path)
        puts.append((path, nb, nh))
    if not puts and sha256(os.path.join(a.old, 'MANIFEST.tsv')) == sha256(os.path.join(a.new, 'MANIFEST.tsv')):
        print('nothing changed between the two packs')
        return 1
    if 'MANIFEST.tsv' not in [p[0] for p in puts]:
        sys.exit('MANIFEST.tsv must change between two pack versions')

    lines = ['UA Reforged pack patch 3', 'from\t' + a.frm, 'to\t' + a.to, 'version\t' + a.label,
             'base_manifest\t' + sha256(os.path.join(a.old, 'MANIFEST.tsv')),
             'target_manifest\t' + sha256(os.path.join(a.new, 'MANIFEST.tsv'))]
    lines += ['top\t%s\t%d\t%s' % (t, new[t][0], new[t][1]) for t in tops]
    lines += ['put\t%s\t%d\t%s' % p for p in puts]
    patch = ('\n'.join(lines) + '\n').encode('utf-8')

    os.makedirs(a.out, exist_ok=True)
    name = 'UA-Reforged-pack-patch-%s-to-%s.zip' % (a.frm, a.to)
    out = os.path.join(a.out, name)
    tmp = out + '.tmp'

    def entry(arc):
        z = zipfile.ZipInfo(arc, (y, m, d, 0, 0, 0))
        z.compress_type = zipfile.ZIP_DEFLATED
        z.external_attr = 0o100644 << 16   # a regular file
        z.create_system = 3
        return z

    with zipfile.ZipFile(tmp, 'w') as z:
        z.writestr(entry('PATCH.tsv'), patch, compresslevel=9)
        for path, nb, nh in puts:
            with open(os.path.join(a.new, path), 'rb') as f:
                z.writestr(entry('files/' + path), f.read(), compresslevel=9)
    os.replace(tmp, out)
    size = os.path.getsize(out)
    with open(os.path.join(a.out, name + '.sha256'), 'wb') as f:
        f.write(('%s  %s\n' % (sha256(out), name)).encode())
    print('%s: %d bytes, sha256 %s' % (name, size, sha256(out)))
    print('  %d files in the zip (%d bytes unpacked); the new pack: %d files, %d top-level' %
          (len(puts), sum(p[1] for p in puts), len(new), len(tops)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
