"""Find every call (jal) to a function in the ROM's code and the constant each one passes in an argument register.

python -I callargs.py FUNC_NAME REG [--sections a,b,...]
  REG: a0..a3. Prints 'section:caller  call_vram  REG=value' per call site (value '?' when not a nearby constant).

Looks back up to 12 instructions before the jal and at its delay slot for 'addiu/ori REG, zero, imm' or 'lui+ori'.
Overlays share address ranges, so a jal is attributed by the section it sits in; the target matches by address only,
which is right for calls into main and into the section's own code (and for shared_board, which board overlays
sit beside). Reads the ROM and syms through paths.py.
"""
import os, re, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from paths import ROM, SYMS

REGS = {'a0': 4, 'a1': 5, 'a2': 6, 'a3': 7}


def load_sections():
    secs = []
    for s in open(SYMS).read().split('[[section]]')[1:]:
        n = re.search(r'name = "([^"]*)"', s).group(1)
        r = re.search(r'rom = (\S+)', s)
        if not r:
            continue
        funcs = [(m.group(1), int(m.group(2), 16), int(m.group(3), 16)) for m in
                 re.finditer(r'name = "([^"]+)", vram = (0x[0-9A-Fa-f]+), size = (0x[0-9A-Fa-f]+)', s)]
        secs.append((n, int(r.group(1), 0), int(re.search(r'vram = (\S+)', s).group(1), 0),
                     int(re.search(r'size = (\S+)', s).group(1), 0), funcs))
    return secs


def main():
    name, reg = sys.argv[1], REGS[sys.argv[2]]
    only = None
    if '--sections' in sys.argv:
        only = set(sys.argv[sys.argv.index('--sections') + 1].split(','))
    rom = open(ROM, 'rb').read()
    secs = load_sections()
    target = next(v for _, _, _, _, fs in secs for n, v, _ in fs if n == name)
    jal = 0x0C000000 | ((target >> 2) & 0x3FFFFFF)
    for sname, srom, svram, ssize, funcs in secs:
        if only and sname not in only:
            continue
        code = rom[srom:srom + ssize]
        words = struct.unpack('>%dI' % (len(code) // 4), code[:len(code) // 4 * 4])
        for i, w in enumerate(words):
            if w != jal:
                continue
            vram = svram + 4 * i
            caller = next((n for n, v, sz in funcs if v <= vram < v + sz), '?')
            val = '?'
            # delay slot first (it executes before the call), then walk back
            for j in [i + 1] + list(range(i - 1, max(i - 13, -1), -1)):
                ins = words[j]
                op, rs, rt, imm = ins >> 26, (ins >> 21) & 31, (ins >> 16) & 31, ins & 0xFFFF
                if rt != reg:
                    if j == i + 1:
                        continue
                    if op == 3 or (op == 0 and (ins & 0x3F) in (8, 9)):  # another call/jr: stop
                        break
                    continue
                if op in (9, 8) and rs == 0:      # addiu/addi rt, zero, imm
                    val = '%#x' % (imm - 0x10000 if imm & 0x8000 else imm)
                elif op == 13 and rs == 0:         # ori rt, zero, imm
                    val = '%#x' % imm
                elif op == 13 and rs == reg:       # ori rt, rt, lo  (look for lui)
                    for k in range(j - 1, max(j - 6, -1), -1):
                        p = words[k]
                        if p >> 26 == 15 and ((p >> 16) & 31) == reg:
                            val = '%#x' % (((p & 0xFFFF) << 16) | imm)
                            break
                elif op == 15:                     # lui rt, hi
                    val = '%#x' % (imm << 16)
                else:
                    val = '?'
                if j != i + 1 or val != '?':
                    break
            print(f'{sname}:{caller}  {vram:#010x}  {sys.argv[2]}={val}')


if __name__ == '__main__':
    main()
