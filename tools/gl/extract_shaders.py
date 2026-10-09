#!/usr/bin/env python3
"""extract_shaders.py <shader-header-dir> <out-dir>: writes each DWORD array of the build's
CompiledVShader*.h / CompiledPShader*.h headers (tools/build_shaders.py output) as <name>.bin."""
import glob, os, re, struct, sys
src, out = sys.argv[1], sys.argv[2]
os.makedirs(out, exist_ok=True)
n = 0
for f in glob.glob(os.path.join(src, "*.h")):
    for m in re.finditer(r"const DWORD (\w+)\[\]\s*=\s*\{(.*?)\};", open(f).read(), re.S):
        vals = [int(x, 16) for x in re.findall(r"0x[0-9a-fA-F]+", m.group(2))]
        open(os.path.join(out, m.group(1) + ".bin"), "wb").write(struct.pack("<%dI" % len(vals), *vals))
        n += 1
print(n, "shaders")
