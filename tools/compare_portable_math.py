#!/usr/bin/env python3
"""Compare tools/test_portable_math.cpp output from an x86-asm build and a MA_NO_ASM build.

usage: compare_portable_math.py asm.txt noasm.txt
Exit status 0 when every exact result matches bit-for-bit and every approximation is
within tolerance; prints a per-tag summary either way.
"""
import struct, sys

APPROX = ['Sqrt', 'InvSqrt', 'Inv', 'Div', 'AcuSqrt', 'AcuSin', 'AcuCos', 'AcuSinCos.s',
          'AcuSinCos.c', 'AcuPositiveSin', 'AcuPositiveSinCos.s', 'AcuPositiveSinCos.c']
# rsqrtss/rcpss are documented as |rel err| <= 1.5 * 2^-12; allow a little for rcp(rsqrt()).
TOL = {'Sqrt': 8e-4, 'InvSqrt': 4e-4, 'Inv': 4e-4, 'Div': 4e-4}
ABS_TOL = 2e-6       # x87 fsin/fcos/fsqrt vs CRT, values in [-1, 1]

def load(p):
    d = {}; hdr = None
    for l in open(p):
        if l.startswith('#'): hdr = l.strip(); continue
        t = l.split(); d[(t[0], int(t[1]))] = [int(x, 16) for x in t[2:]]
    return hdr, d

def f(u): return struct.unpack('<f', struct.pack('<I', u))[0]

def main():
    ha, A = load(sys.argv[1]); hb, B = load(sys.argv[2])
    print(sys.argv[1], ha); print(sys.argv[2], hb)
    ok = True; stats = {}
    if set(A) != set(B): print('result sets differ'); return 1
    for k in sorted(A):
        tag = k[0]; a = A[k]; b = B[k]
        if tag != 'approx':
            s = stats.setdefault(tag, [0, 0]); s[0] += 1
            if a != b:
                s[1] += 1
                if s[1] <= 3: print('MISMATCH', k, [hex(x) for x in a], [hex(x) for x in b])
        else:
            for i, name in enumerate(APPROX):
                fa, fb = f(a[i]), f(b[i])
                s = stats.setdefault(name, [0, 0, 0.0]); s[0] += 1
                if name in TOL:
                    err = abs(fa - fb) / max(abs(fb), 1e-30); lim = TOL[name]
                else:
                    err = abs(fa - fb); lim = ABS_TOL
                s[2] = max(s[2], err)
                if err > lim: s[1] += 1
    for tag, s in stats.items():
        bad = s[1]; ok &= bad == 0
        extra = f'  max err {s[2]:.3g}' if len(s) > 2 else ''
        print(f'{"PASS" if not bad else "FAIL"}  {tag:22s} {s[0]:6d} checked, {bad} outside{extra}')
    print('OVERALL', 'PASS' if ok else 'FAIL')
    return 0 if ok else 1

sys.exit(main())
