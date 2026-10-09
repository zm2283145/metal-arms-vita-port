#!/usr/bin/env python3
"""fix_include_case.py - make every #include "..." match the file's real name and use '/'.

The code base was written on Windows, where "AI\\AIBrain.h", "fcamshake.h" and "FCamShake.h" all
name the same file. Case-sensitive file systems (Linux, the console SDK hosts) need the exact name.
Rewrites a quoted include only when exactly one file matches it case-insensitively, searching the
including file's directory, then the build's include directories. Safe to rerun.
Usage: fix_include_case.py [--dry-run]
"""
import os, re, sys
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
INC_DIRS = ["port/compat", "port", "ma/Lib/SmallAMX", "ma/Lib/Fang2", "ma/Lib/Fang2/dx", "ma/Lib/Fang2/dx/win",
            "ma/Lib/Bink", "ma/App/ma", "ma/App/ma/win"]
SCAN = ["ma/Lib/Fang2", "ma/Lib/SmallAMX", "ma/App/ma", "port"]
EXTS = (".cpp", ".c", ".h", ".inl", ".hpp")
dry = "--dry-run" in sys.argv
_listing = {}
def entries(d):
    if d not in _listing:
        try: _listing[d] = os.listdir(d)
        except OSError: _listing[d] = []
    return _listing[d]

def resolve(base, rel):
    """Real-case relative path of rel under base, or None."""
    cur, out = base, []
    for part in re.split(r"[\\/]+", rel):
        if part in (".", ""): out.append(part); continue
        if part == "..": cur = os.path.dirname(cur); out.append(".."); continue
        m = [e for e in entries(cur) if e.lower() == part.lower()]
        if len(m) != 1: return None
        out.append(m[0]); cur = os.path.join(cur, m[0])
    return "/".join(p for p in out if p != "") if os.path.isfile(cur) else None

pat = re.compile(r'^(\s*#\s*include\s*")([^"]+)(")', re.M)
changed = 0
for top in SCAN:
    for dp, _, fs in os.walk(os.path.join(ROOT, top)):
        for f in fs:
            if not f.endswith(EXTS): continue
            p = os.path.join(dp, f)
            txt = open(p, "rb").read().decode("latin-1")
            def fix(m):
                inc = m.group(2)
                for base in [dp] + [os.path.join(ROOT, d) for d in INC_DIRS]:
                    r = resolve(base, inc)
                    if r:
                        if inc.startswith("./") and not r.startswith("./"): r = "./" + r
                        return m.group(1) + r + m.group(3)
                return m.group(0)
            new = pat.sub(fix, txt)
            if new != txt:
                changed += 1
                if dry: print(os.path.relpath(p, ROOT))
                else: open(p, "wb").write(new.encode("latin-1"))
print(f"{'would change' if dry else 'changed'} {changed} files")
