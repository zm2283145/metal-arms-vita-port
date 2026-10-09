#!/usr/bin/env python3
"""Summarize an MA_X64_SCAN MSBuild log into a Markdown inventory of 64-bit porting issues.

usage: x64_scan_report.py BUILD_LOG [--full]
Counts unique (file, line, code) diagnostics, so a header warning seen from many
translation units is counted once.
"""
import re, sys, collections

CODES = {
    'C4311': 'pointer truncated to a smaller integer',
    'C4302': 'truncation (pointer/handle to smaller type)',
    'C4312': 'integer of smaller size converted to pointer',
    'C4826': 'sign-extending conversion (32-bit to 64-bit pointer/integer)',
    'C4267': 'size_t narrowed to 32-bit integer',
}
RX = re.compile(r'^\s*(?P<file>[A-Za-z]:[^()]+?)\((?P<line>\d+)(?:,\d+)?\)\s*:\s*(?P<kind>warning|error)\s+(?P<code>[A-Z]+\d+)\s*:\s*(?P<msg>.*?)(?:\s*\[[^\]]*\])?\s*$')

def short(p):
    p = p.replace('\\', '/')
    for key in ('/ma/Lib/', '/ma/App/', '/port/', '/tools/'):
        i = p.find(key)
        if i >= 0: return p[i+1:]
    return p

def main():
    full = '--full' in sys.argv
    seen = {}; canon = {}
    for l in open(sys.argv[1], encoding='utf-8', errors='replace'):
        m = RX.match(l)
        if not m: continue
        code = m['code']
        if m['kind'] == 'warning' and code not in CODES: continue
        f = short(m['file'])
        f = canon.setdefault(f.lower(), f)   # same header reached via Ai/ AI/ ai/ includes
        key = (f, int(m['line']), code)
        seen.setdefault(key, (m['kind'], m['msg']))
    errs = {k: v for k, v in seen.items() if v[0] == 'error'}
    warns = {k: v for k, v in seen.items() if v[0] == 'warning'}
    print('# x64 scan inventory\n')
    print(f'Unique diagnostics: {len(warns)} warnings, {len(errs)} errors.\n')
    print('| Code | Meaning | Count |\n|---|---|---|')
    for code, n in collections.Counter(k[2] for k in warns).most_common():
        print(f'| {code} | {CODES[code]} | {n} |')
    print('\n## By area (pointer-size warnings, excluding C4267)\n')
    area = collections.Counter()
    for (f, _, c) in warns:
        if c == 'C4267': continue
        parts = f.split('/'); area['/'.join(parts[:3]) if parts[0] == 'ma' else parts[0]] += 1
    print('| Area | Count |\n|---|---|')
    for a, n in area.most_common(): print(f'| `{a}` | {n} |')
    print('\n## Top files (pointer-size warnings, excluding C4267)\n')
    files = collections.Counter(f for (f, _, c) in warns if c != 'C4267')
    print('| File | Count |\n|---|---|')
    for f, n in files.most_common(40): print(f'| `{f}` | {n} |')
    if errs:
        print('\n## Errors (compilation blockers on x64)\n')
        for (f, line, code), (_, msg) in sorted(errs.items())[:200]:
            print(f'- `{f}:{line}` {code}: {msg}')
    if full:
        print('\n## All pointer-size warnings\n')
        for (f, line, code), (_, msg) in sorted(warns.items()):
            if code != 'C4267': print(f'- `{f}:{line}` {code}: {msg}')

main()
