r"""Disassemble every function of one overlay/section into a text file, with jal targets named.

python -I dumpsec.py SECTION OUT.txt   (e.g. .msetup). The output is game code: keep it out of git (write it outside
the repo, e.g. the scratchpad or D:\Projects\mp3-crashes).
"""
import os, re, subprocess, sys, tempfile
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from paths import ROM, SYMS
from disasm import BIN

def main():
    want, outp = sys.argv[1], sys.argv[2]
    names, funcs, sec_rom = {}, [], None
    for s in open(SYMS).read().split('[[section]]')[1:]:
        sec = re.search(r'name = "([^"]*)"', s).group(1)
        fl = [(m.group(1), int(m.group(2), 16), int(m.group(3), 16)) for m in
              re.finditer(r'name = "([^"]+)", vram = (0x[0-9A-Fa-f]+), size = (0x[0-9A-Fa-f]+)', s)]
        for n, v, z in fl:
            if sec in (want, 'main') or not v & 0x80100000 == 0x80100000:
                names.setdefault(v, n)
        if sec == want:
            r = re.search(r'rom = (\S+)', s)
            sec_rom = (int(r.group(1), 0), int(re.search(r'vram = (\S+)', s).group(1), 0))
            funcs = fl
    rom = open(ROM, 'rb').read()
    out = open(outp, 'w')
    with tempfile.TemporaryDirectory() as d:
        for n, v, z in sorted(funcs, key=lambda f: f[1]):
            off = sec_rom[0] + v - sec_rom[1]
            b, e = os.path.join(d, 'f.bin'), os.path.join(d, 'f.elf')
            open(b, 'wb').write(rom[off:off + z])
            subprocess.run([os.path.join(BIN, 'llvm-objcopy'), '-I', 'binary', '-O', 'elf32-tradbigmips', b, e], check=True)
            txt = subprocess.run([os.path.join(BIN, 'llvm-objdump'), '-D', '--no-show-raw-insn', '--triple=mips',
                                  '--mcpu=mips2', '--adjust-vma=%#x' % v, e], capture_output=True, text=True).stdout
            out.write('\n==== %s %#x size %#x\n' % (n, v, z))
            hi = {}
            for line in txt.splitlines():
                m = re.match(r'\s*([0-9a-f]{8}):\s+(.*)', line)
                if not m:
                    continue
                t = re.sub(r'\s*<[^>]*>', '', m.group(2)).strip()
                note = ''
                mm = re.match(r'lui\s+\$(\w+), (0x[0-9a-f]+)', t)
                if mm:
                    hi[mm.group(1)] = int(mm.group(2), 16) << 16
                mm = re.match(r'(addiu|lw|lh|lhu|lb|lbu|sw|sh|sb|lwc1|swc1)\s+\$(\w+), (-?0x[0-9a-f]+|-?\d+)\(\$(\w+)\)', t) \
                    or re.match(r'(addiu)\s+\$(\w+), \$(\w+), (-?0x[0-9a-f]+|-?\d+)', t)
                if mm:
                    if mm.group(1) == 'addiu' and t.count('$') == 2:
                        base, imm = mm.group(3), int(mm.group(4), 0)
                    else:
                        base, imm = mm.group(4), int(mm.group(3), 0)
                    if base in hi:
                        note = '   ; = %#010x' % ((hi[base] + imm) & 0xFFFFFFFF)
                mm = re.match(r'jal\s+(0x[0-9a-f]+)', t)
                if mm:
                    a = 0x80000000 | int(mm.group(1), 16)
                    note = '   ; -> %s' % names.get(a, hex(a))
                out.write('%s: %s%s\n' % (m.group(1), t, note))
    print(len(funcs), 'functions ->', outp)

if __name__ == '__main__':
    main()
