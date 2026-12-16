#!/usr/bin/env python3
"""The Linux menu entry (packaging/linux/menu-entry.sh): the Exec= line it writes, read back by the desktop entry
rules, must give exactly [program, "-joinlink", <the link>] for any program path (spaces, quotes, '$', '`', '\\', '%')
and any link the desktop hands over, which stays one argument whatever it holds; with no link the marker stands alone.
No shell ever reads it. Also: menu_remove takes the entry away.
    python3 tests/packaging/desktop_entry_test.py
"""
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SCRIPT = os.path.join(ROOT, "packaging", "linux", "menu-entry.sh")
DESKTOP = os.path.join(ROOT, "packaging", "linux", "ua-reforged.desktop")

fails = 0
checks = 0


def check(ok, what):
    global fails, checks
    checks += 1
    if not ok:
        fails += 1
        print("FAIL:", what)


def unescape_string(v):
    """the file's own escaping of a string value: \\s \\n \\t \\r \\\\"""
    out, i = [], 0
    while i < len(v):
        c = v[i]
        if c == "\\" and i + 1 < len(v):
            n = v[i + 1]
            out.append({"s": " ", "n": "\n", "t": "\t", "r": "\r", "\\": "\\"}.get(n, "\\" + n))
            i += 2
        else:
            out.append(c)
            i += 1
    return "".join(out)


def exec_argv(value, url):
    """the Exec rules: split on spaces outside double quotes; inside quotes a backslash escapes '"', '`', '$', '\\';
    then field codes: %u becomes the one URL argument (dropped when there is none), %% a '%'."""
    s = unescape_string(value)
    args, cur, inq, had, i = [], [], False, False, 0
    while i < len(s):
        c = s[i]
        if inq:
            if c == "\\" and i + 1 < len(s) and s[i + 1] in '"`$\\':
                cur.append(s[i + 1]); i += 2; continue
            if c == '"':
                inq = False; i += 1; continue
            cur.append(c); i += 1; continue
        if c == '"':
            inq, had = True, True; i += 1; continue
        if c == " ":
            if cur or had:
                args.append("".join(cur))
            cur, had = [], False
            i += 1
            continue
        cur.append(c); i += 1
    if inq:
        raise ValueError("unclosed quote")
    if cur or had:
        args.append("".join(cur))
    out = []
    for a in args:
        if a == "%u":
            if url is not None:
                out.append(url)
            continue
        r, j = [], 0
        while j < len(a):
            if a[j] == "%" and j + 1 < len(a):
                if a[j + 1] == "%":
                    r.append("%")
                elif a[j + 1] in "fFuUdDnNickvm":
                    raise ValueError("field code inside an argument: " + a)
                else:
                    raise ValueError("bad % in " + a)
                j += 2
                continue
            r.append(a[j]); j += 1
        out.append("".join(r))
    return out


def write_entry(target, tmp):
    out = os.path.join(tmp, "entry.desktop")
    r = subprocess.run(["bash", "-c", '. "$1"; menu_entry_write "$2" "$3" "$4"', "x", SCRIPT, target, DESKTOP, out])
    if r.returncode != 0:
        return None
    with open(out, encoding="utf-8") as f:
        return f.read()


def exec_line(entry):
    lines = [l for l in entry.splitlines() if l.startswith("Exec=")]
    return lines[0][5:] if len(lines) == 1 else None


targets = [
    "/home/thandi/Games/UA-Reforged-0.9.4-Linux-x86_64.AppImage",
    "/home/thandi/My Games/UA Reforged/ua-reforged",
    '/home/thandi/odd "quoted" dir/ua-reforged',
    "/home/thandi/$HOME/`id`/ua-reforged",
    "/home/thandi/back\\slash\\dir/ua-reforged",
    "/home/thandi/100%/ua-reforged %u %f",
    "/home/thandi/semi;colon&amp|pipe/ua-reforged",
    "/home/thandi/café 日本/ua-reforged",
    "/home/thandi/ -joinlink x/ua-reforged",
]
links = [
    "uareforged://join/VZ00-ABCD-EFGH-JKMN-PQRS",
    "uareforged://join/X\" -devmode \"",
    "uareforged://join/X -devmode",
    "uareforged://join/$(touch /tmp/x)`id`",
    "uareforged://join/%22%20-devmode",
    "uareforged://join/" + "A" * 5000,
    "-devmode",
]
with tempfile.TemporaryDirectory(dir=os.environ.get("TEST_TMP")) as tmp:
    for t in targets:
        entry = write_entry(t, tmp)
        check(entry is not None, "entry written for " + t)
        if entry is None:
            continue
        line = exec_line(entry)
        check(line is not None, "one Exec= line for " + t)
        check("MimeType=x-scheme-handler/uareforged;" in entry, "the entry opens uareforged links")
        check(line.endswith(" -joinlink %u"), "Exec ends with the marker and %u: " + t)
        for u in links:
            argv = exec_argv(line, u)
            check(argv == [t, "-joinlink", u], "Exec gives [program, -joinlink, link] for %r / %r: %r" % (t, u, argv))
        argv = exec_argv(line, None)
        check(argv == [t, "-joinlink"], "a menu start without a link: the marker alone: %r" % (argv,))
    # a path with a line break cannot be written into an entry: refused, nothing written
    check(write_entry("/home/thandi/a\nExec=evil", tmp) is None, "a program path with a line break is refused")
    # the package's own entry (inside the AppImage; an AppImage tool rewrites the program part only)
    with open(DESKTOP, encoding="utf-8") as f:
        pkg = f.read()
    check(exec_argv(exec_line(pkg), "uareforged://join/A") == ["ua-reforged", "-joinlink", "uareforged://join/A"],
          "the package's entry hands the link over as one argument")
    # remove
    data = os.path.join(tmp, "data")
    here = os.path.join(tmp, "pkg")
    os.makedirs(here)
    for name in ("ua-reforged.desktop", "ua-reforged.png"):
        with open(os.path.join(ROOT, "packaging", "linux", name), "rb") as a, open(os.path.join(here, name), "wb") as b:
            b.write(a.read())
    env = dict(os.environ, PATH="/usr/bin:/bin")   # no desktop tools: the quiet path
    r = subprocess.run(["bash", "-c", '. "$1"; menu_add "$2" "$3" "$4"', "x", SCRIPT, "/opt/ua/ua-reforged", here, data], env=env)
    check(r.returncode == 0 and os.path.exists(os.path.join(data, "applications", "ua-reforged.desktop")), "menu_add writes the entry")
    r = subprocess.run(["bash", "-c", '. "$1"; menu_remove "$2"', "x", SCRIPT, data], env=env)
    check(r.returncode == 0 and not os.path.exists(os.path.join(data, "applications", "ua-reforged.desktop"))
          and not os.path.exists(os.path.join(data, "icons", "hicolor", "256x256", "apps", "ua-reforged.png")), "menu_remove takes it away")

print("desktop_entry_test: %d checks, %d failed" % (checks, fails))
sys.exit(1 if fails else 0)
