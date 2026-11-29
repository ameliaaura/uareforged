#!/usr/bin/env python3
"""defender-gate-prepare.py --out <new folder> <UA-Reforged-<v>-Windows-Setup.exe> <UA-Reforged-<v>-Windows-x64.zip>

Makes the folder tools/defender-gate.sh copies to the Windows PC, on the build machine, BEFORE anything is copied:
  in/<Setup.exe>, in/<zip>     the two release files
  x/zip/<member>               every zip member, unpacked here (Python zipfile, paths checked first)
  x/setup/<file>               the installer's own files that are not in the zip ($PLUGINSDIR/..., Uninstall.exe),
                               unpacked here with 7-Zip (7zz or 7z); the installer's other files must be identical
                               (name and SHA-256) to the zip's, so their scan is the scan of x/zip/<same file>
  manifest.tsv                 every file the gate must find and scan, with its SHA-256
No extraction happens on the PC. Every member path is checked before anything is written: relative, '/'
separators, printable ASCII without \\ : * ? " < > |, no empty, '.' or '..' parts, no part ending in a dot or a
space, no Windows device names (CON, PRN, AUX, NUL, COM1-9, LPT1-9, CONIN$, CONOUT$), no duplicates or names that
differ only in case, no file that is also a folder. Exit 0 = done, 2 = refused (nothing usable is left in --out)."""
import hashlib, os, re, shutil, subprocess, sys, tempfile, zipfile

RESERVED = {'CON', 'PRN', 'AUX', 'NUL', 'CONIN$', 'CONOUT$'} | {'COM%d' % i for i in range(1, 10)} | {'LPT%d' % i for i in range(1, 10)}
BAD_CHARS = set('\\:*?"<>|')
PREFIX = 'UA Reforged/'
NSIS_EXTRA = re.compile(r'^(\$PLUGINSDIR/[^/]+|Uninstall\.exe)$')


def die(msg):
    sys.stderr.write('defender-gate-prepare: REFUSED: %s\n' % msg)
    sys.exit(2)


def check_path(p, what):
    if not p or len(p) > 240:
        die('%s: bad length: %r' % (what, p))
    if any(not (0x20 <= ord(c) <= 0x7E) or c in BAD_CHARS for c in p):
        die('%s: character not allowed: %r' % (what, p))
    if p.startswith('/'):
        die('%s: absolute path: %r' % (what, p))
    for part in p.split('/'):
        if part in ('', '.', '..'):
            die('%s: empty, . or .. part: %r' % (what, p))
        if part.endswith('.') or part.endswith(' '):
            die('%s: part ends in a dot or space: %r' % (what, p))
        if part.split('.')[0].upper() in RESERVED:
            die('%s: Windows device name: %r' % (what, p))


def check_set(paths, what):
    seen = {}
    for p in paths:
        k = p.lower()
        if k in seen:
            die('%s: duplicate (or differs only in case): %r and %r' % (what, seen[k], p))
        seen[k] = p
    folders = {'/'.join(k.split('/')[:i]) for k in seen for i in range(1, k.count('/') + 1)}
    for k in seen:
        if k in folders:
            die('%s: both a file and a folder: %r' % (what, seen[k]))


def sha_file(f):
    h = hashlib.sha256()
    with open(f, 'rb') as fh:
        for b in iter(lambda: fh.read(1 << 20), b''):
            h.update(b)
    return h.hexdigest()


def main(argv):
    if len(argv) != 4 or argv[0] != '--out':
        die('usage: --out <new folder> <Setup.exe> <zip>')
    out, setup, zpath = argv[1], argv[2], argv[3]
    sn, zn = os.path.basename(setup), os.path.basename(zpath)
    if not re.fullmatch(r'[A-Za-z0-9._-]*Setup[A-Za-z0-9._-]*\.exe', sn) or not re.fullmatch(r'[A-Za-z0-9._-]+\.zip', zn):
        die('need <...Setup....exe> and <....zip> with plain names (letters, digits, . _ -)')
    if os.path.lexists(out):
        die('--out must not exist yet: %s' % out)
    seven = shutil.which('7zz') or shutil.which('7z')
    if not seven:
        die('7-Zip (7zz or 7z) is needed to read the installer')

    # zip: check every entry (folders too) before writing anything
    with zipfile.ZipFile(zpath) as z:
        infos = z.infolist()
        names = []
        for i in infos:
            n = i.filename[:-1] if i.is_dir() else i.filename
            check_path(n, 'zip member')
            if not i.is_dir():
                names.append(n)
        check_set(names, 'zip')
        if not names:
            die('the zip has no files')
        if any(not n.startswith(PREFIX) for n in names):
            die('every zip member must be under %r' % PREFIX)

    # installer: list, check, unpack into a private temp folder, compare with the list
    lst = subprocess.run([seven, 'l', '-slt', '-ba', setup], capture_output=True, text=True)
    if lst.returncode != 0:
        die('7-Zip cannot list the installer: %s' % lst.stderr.strip())
    entries, cur = [], {}
    for line in lst.stdout.splitlines() + ['']:
        if not line.strip():
            if cur.get('Path') is not None:
                entries.append(cur)
            cur = {}
        elif ' = ' in line:
            k, v = line.split(' = ', 1)
            cur[k] = v
    pfiles = []
    for e in entries:
        p = e['Path'].replace(os.sep, '/')
        check_path(p, 'installer file')
        if e.get('Folder') != '+':
            pfiles.append(p)
    check_set(pfiles, 'installer')

    os.makedirs(out)
    try:
        tmp = tempfile.mkdtemp(prefix='gate-setup-', dir=os.path.dirname(os.path.abspath(out)))
        x = subprocess.run([seven, 'x', '-y', '-bso0', '-bsp0', '-o' + tmp, setup], capture_output=True, text=True)
        if x.returncode != 0:
            die('7-Zip cannot unpack the installer: %s' % x.stderr.strip())
        got = {}
        for d, dirs, files in os.walk(tmp):
            for f in files + [dd for dd in dirs if os.path.islink(os.path.join(d, dd))]:
                full = os.path.join(d, f)
                if os.path.islink(full):
                    die('link in the installer: %s' % f)
                got[os.path.relpath(full, tmp).replace(os.sep, '/')] = sha_file(full)
        if set(got) != set(pfiles):
            die('unpacked installer files differ from its list: %s' % sorted(set(got) ^ set(pfiles))[:5])

        # the release files
        os.makedirs(os.path.join(out, 'in'))
        rows = ['# UA Reforged defender gate manifest v2 (ASCII, tab-separated)', 'mode\trelease']
        for src, n in ((setup, sn), (zpath, zn)):
            shutil.copyfile(src, os.path.join(out, 'in', n))
            rows.append('input\tin/%s\t%s' % (n, sha_file(os.path.join(out, 'in', n))))
        # zip members
        zsha = {}
        base = os.path.realpath(os.path.join(out, 'x', 'zip'))
        with zipfile.ZipFile(zpath) as z:
            for i in z.infolist():
                if i.is_dir():
                    continue
                dst = os.path.realpath(os.path.join(base, *i.filename.split('/')))
                if not dst.startswith(base + os.sep):
                    die('zip member escapes the folder: %r' % i.filename)
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                with z.open(i) as src, open(dst, 'wb') as fh:
                    shutil.copyfileobj(src, fh)
                zsha[i.filename] = sha_file(dst)
                rows.append('member\tx/zip/%s\t%s' % (i.filename, zsha[i.filename]))
        # installer files: the zip's payload, or the installer's own extras
        extra = {p for p in got if NSIS_EXTRA.match(p)}
        payload = {p: h for p, h in got.items() if p not in extra}
        want = {n[len(PREFIX):]: h for n, h in zsha.items()}
        if payload != want:
            diff = sorted(set(payload.items()) ^ set(want.items()))[:5]
            die('installer payload differs from the zip (name or SHA-256): %s' % diff)
        for p in sorted(payload):
            rows.append('payload\t%s\t%s\tx/zip/%s%s' % (p, payload[p], PREFIX, p))
        for p in sorted(extra):
            dst = os.path.join(out, 'x', 'setup', *p.split('/'))
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copyfile(os.path.join(tmp, *p.split('/')), dst)
            rows.append('payload\t%s\t%s\tx/setup/%s' % (p, got[p], p))
        with open(os.path.join(out, 'manifest.tsv'), 'w', encoding='ascii', newline='\n') as fh:
            fh.write('\n'.join(rows) + '\n')
        print('prepared %s: 2 inputs, %d zip members, %d installer files (%d = zip payload, %d installer-only)'
              % (out, len(zsha), len(got), len(payload), len(extra)))
    except SystemExit:
        shutil.rmtree(out, ignore_errors=True)
        raise
    finally:
        if 'tmp' in locals():
            shutil.rmtree(tmp, ignore_errors=True)


if __name__ == '__main__':
    main(sys.argv[1:])
