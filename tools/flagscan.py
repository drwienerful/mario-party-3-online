"""Find every _CheckFlag/_SetFlag/_ClearFlag call in the MP3 ROM and the flag number passed in a0.
Usage: python3 -I flagscan.py ROM SYMS_TOML"""
import re, struct, sys, collections

rom = open(sys.argv[1], 'rb').read()
txt = open(sys.argv[2]).read()
TARGETS = {0x80035EB0: 'check', 0x80035EF4: 'set', 0x80035F44: 'clear'}

secs = []
for s in txt.split('[[section]]')[1:]:
    g = lambda k: re.search(k + r'\s*=\s*"?([^"\n]+)"?', s).group(1)
    funcs = [(m.group(1), int(m.group(2), 16), int(m.group(3), 16))
             for m in re.finditer(r'name = "([^"]+)", vram = (0x[0-9A-Fa-f]+), size = (0x[0-9A-Fa-f]+)', s)]
    secs.append((g('name'), int(g('rom'), 0), int(g('vram'), 0), int(g('size'), 0), funcs))

def word(off):
    return struct.unpack('>I', rom[off:off + 4])[0]

def a0_value(off, start):
    # delay slot first, then walk back up to 12 instructions
    cands = [off + 4] + [off - 4 * i for i in range(1, 13)]
    for c in cands:
        if c < start:
            break
        w = word(c)
        op, rs, rt, imm = w >> 26, (w >> 21) & 31, (w >> 16) & 31, w & 0xFFFF
        if rt == 4 and rs == 0 and op in (0x09, 0x0D):  # addiu/ori a0, zero, imm
            return imm if op == 0x0D else (imm - 0x10000 if imm & 0x8000 else imm)
        if rt == 4 and op in (0x09, 0x0D, 0x0F, 0x23, 0x21, 0x20, 0x24, 0x25):
            return None  # a0 set some other way
        if op == 0 and (w >> 11) & 31 == 4:
            return None  # a0 written by an R-type op
    return None

res = collections.defaultdict(lambda: collections.defaultdict(set))
for name, r, v, sz, funcs in secs:
    for off in range(r, r + sz, 4):
        w = word(off)
        if w >> 26 != 3:
            continue
        tgt = 0x80000000 | ((w & 0x3FFFFFF) << 2)
        if tgt not in TARGETS:
            continue
        va = v + off - r
        fn = next((f[0] for f in funcs if f[1] <= va < f[1] + f[2]), '?')
        fstart = next((r + f[1] - v for f in funcs if f[1] <= va < f[1] + f[2]), r)
        val = a0_value(off, fstart)
        res[val][TARGETS[tgt]].add(f'{name}:{fn}')

for val in sorted(res, key=lambda x: (x is None, x if x is not None else 0)):
    print('flag', hex(val) if val is not None else '??')
    for kind in ('check', 'set', 'clear'):
        if res[val][kind]:
            print(f'  {kind:5}', ', '.join(sorted(res[val][kind])))
