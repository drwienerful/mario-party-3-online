"""Find code that references absolute addresses (lui hi + addiu/lw/lh/lb/sw lo).
python3 -I xref.py ADDR [ADDR...] [--exact]  -> lines 'section:function addr'
Without --exact an address also matches anything up to 0x40 bytes past it (fields of a struct)."""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from paths import ROM, SYMS, DATASYMS
import re, struct, sys, collections
rom = open(ROM, 'rb').read()
secs = []
for s in open(SYMS).read().split('[[section]]')[1:]:
    n = re.search(r'name = "([^"]*)"', s).group(1); r = re.search(r'rom = (\S+)', s)
    if not r: continue
    funcs = [(m.group(1), int(m.group(2), 16), int(m.group(3), 16)) for m in
             re.finditer(r'name = "([^"]+)", vram = (0x[0-9A-Fa-f]+), size = (0x[0-9A-Fa-f]+)', s)]
    secs.append((n, int(r.group(1), 0), int(re.search(r'vram = (\S+)', s).group(1), 0),
                 int(re.search(r'size = (\S+)', s).group(1), 0), funcs))
exact = '--exact' in sys.argv
targets = [int(a, 0) for a in sys.argv[1:] if a != '--exact']
res = collections.defaultdict(set)
for n, r, v, z, funcs in secs:
    for fname, fv, fs in funcs:
        hi = {}
        for va in range(fv, fv + fs, 4):
            off = r + va - v
            w = struct.unpack('>I', rom[off:off + 4])[0]
            op, rs, rt, imm = w >> 26, (w >> 21) & 31, (w >> 16) & 31, w & 0xFFFF
            if op == 0x0F:
                hi[rt] = imm << 16
            elif rs in hi and op in (0x09, 0x20, 0x21, 0x23, 0x24, 0x25, 0x28, 0x29, 0x2B, 0x31, 0x35, 0x39, 0x3D):
                full = (hi[rs] + (imm - 0x10000 if imm & 0x8000 else imm)) & 0xFFFFFFFF
                for t in targets:
                    if (full == t) if exact else (t <= full < t + 0x40):
                        res[hex(t)].add(f'{n}:{fname}')
for t in res:
    print(t, len(res[t]))
    for x in sorted(res[t]): print('   ', x)
