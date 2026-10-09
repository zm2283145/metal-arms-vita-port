#!/usr/bin/env python3
"""Translate Fang's MSVC SSE1 inline-asm blocks into portable C++ using
port/portable/sse_emu.h, wrapping each block as

    #if FANG_X86_ASM
        __asm { ...original... }
    #else
        ...generated...
    #endif

Usage: asm_to_sse_emu.py FILE LINE [LINE ...]   (LINE = line of the `__asm` token)
Supports: mov reg32, sym|this; movups/movaps/movss loads+stores; shufps;
mulps/addps/subps/andps/xorps/mulss with register or memory sources.
Anything else aborts, so a block is either translated exactly or not at all.
"""
import re, sys

def parse_block(L, i):
    d = 0; st = False; j = i; body = []
    while True:
        raw = L[j]
        s = re.sub(r';.*', '', raw).strip()
        s = re.sub(r'//.*', '', s).strip()
        if '{' in s: d += s.count('{'); st = True
        if '}' in s: d -= s.count('}')
        t = s.replace('__asm', '').replace('{', '').replace('}', '').strip()
        if t: body.append(t)
        if st and d == 0: return j, body
        j += 1

def mem(op, regs):
    m = re.fullmatch(r'\[\s*(e[a-d]x)\s*((?:\+\s*\d+\s*)*)\]', op)
    if m:
        base = m.group(1); assert base in regs, ('unset base', op)
        off = sum(int(x) for x in re.findall(r'\d+', m.group(2)))
        return f'(r_{base} + {off})' if off else f'r_{base}'
    if re.fullmatch(r'[A-Za-z_]\w*', op) and not op.startswith('xmm'):
        return f'(u8 *)&{op}'
    return None

def xr(op):
    m = re.fullmatch(r'xmm([0-7])', op); return f'x{m.group(1)}' if m else None

def translate(body):
    out = []; regs = set(); used = set()
    for ins in body:
        p = ins.split(None, 1); op = p[0].lower()
        args = [a.strip() for a in p[1].split(',')] if len(p) > 1 else []
        if op == 'mov':
            r, src = args; assert re.fullmatch(r'e[a-d]x', r), ins
            regs.add(r)
            out.append(f'r_{r} = (u8 *)(void *)' + ('this' if src == 'this' else f'&{src}') + ';')
            continue
        d, s = args[0], args[1]
        dx, sx = xr(d), xr(s)
        if op in ('movups', 'movaps'):
            if dx and sx: out.append(f'{dx} = {sx};')
            elif dx: out.append(f'{dx} = fsse_ld( {mem(s, regs)} );')
            else: out.append(f'fsse_st( {mem(d, regs)}, {sx} );')
        elif op == 'movss':
            if dx and sx: out.append(f'{dx} = fsse_movss( {dx}, {sx} );')
            elif dx: out.append(f'{dx} = fsse_ldss( {mem(s, regs)} );')
            else: out.append(f'fsse_stss( {mem(d, regs)}, {sx} );')
        elif op == 'shufps':
            assert dx and sx, ins
            out.append(f'{dx} = fsse_shuf( {dx}, {sx}, {args[2]} );')
        elif op in ('mulps', 'addps', 'subps', 'andps', 'xorps', 'mulss'):
            fn = {'mulps':'mul','addps':'add','subps':'sub','andps':'and','xorps':'xor','mulss':'mulss'}[op]
            assert dx, ins
            if sx: src = sx
            elif op == 'mulss': src = f'fsse_ldss( {mem(s, regs)} )'
            else: src = f'fsse_ld( {mem(s, regs)} )'
            out.append(f'{dx} = fsse_{fn}( {dx}, {src} );')
        else:
            raise SystemExit(f'unsupported instruction: {ins}')
        for a in args[:2]:
            if xr(a): used.add(xr(a))
    decl = []
    if used: decl.append('FSseReg ' + ', '.join(sorted(used)) + ';')
    if regs: decl.append('u8 ' + ', '.join(f'*r_{r}' for r in sorted(regs)) + ';')
    return decl + out

def main():
    f = sys.argv[1]; lines = sorted({int(x) for x in sys.argv[2:]}, reverse=True)
    txt = open(f, encoding='latin1', newline='').read()
    eol = '\r\n' if '\r\n' in txt else '\n'
    L = txt.split(eol)
    for n in lines:
        i = n - 1; assert '__asm' in L[i], (n, L[i])
        j, body = parse_block(L, i)
        ind = re.match(r'\s*', L[i]).group(0)
        gen = translate(body)
        new = ['#if FANG_X86_ASM'] + L[i:j+1] + ['#else', ind + '{'] + [ind + '\t' + g for g in gen] + [ind + '}', '#endif']
        L[i:j+1] = new
    open(f, 'w', encoding='latin1', newline='').write(eol.join(L))
    print(f'{f}: {len(lines)} block(s) translated')

if __name__ == '__main__':
    main()
