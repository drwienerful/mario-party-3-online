"""Disassemble one game function from the ROM by its symbol name.

python -I disasm.py FUNC_NAME [SECTION]   (SECTION like .shared_board when a name exists in several overlays)

Uses MSYS2's llvm-objcopy/llvm-objdump (MP3_CLANG_BIN overrides C:\\msys64\\clang64\\bin). Addresses are the
function's vram; 'lui+addiu' pairs are folded into '; = 0x8010xxxx' comments so table addresses are readable.
"""
import os, re, subprocess, sys, tempfile
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from paths import ROM, SYMS

BIN = os.environ.get('MP3_CLANG_BIN', r'C:\msys64\clang64\bin')


def find(name, section=None):
    for s in open(SYMS).read().split('[[section]]')[1:]:
        sec = re.search(r'name = "([^"]*)"', s).group(1)
        r = re.search(r'rom = (\S+)', s)
        if not r or (section and sec != section):
            continue
        m = re.search(r'name = "%s", vram = (0x[0-9A-Fa-f]+), size = (0x[0-9A-Fa-f]+)' % re.escape(name), s)
        if m:
            vram, size = int(m.group(1), 16), int(m.group(2), 16)
            svram = int(re.search(r'vram = (\S+)', s).group(1), 0)
            return sec, int(r.group(1), 0) + vram - svram, vram, size
    sys.exit('not found: ' + name)


def main():
    sec, rom_off, vram, size = find(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
    code = open(ROM, 'rb').read()[rom_off:rom_off + size]
    with tempfile.TemporaryDirectory() as d:
        b, e = os.path.join(d, 'f.bin'), os.path.join(d, 'f.elf')
        open(b, 'wb').write(code)
        subprocess.run([os.path.join(BIN, 'llvm-objcopy'), '-I', 'binary', '-O', 'elf32-tradbigmips', b, e], check=True)
        out = subprocess.run([os.path.join(BIN, 'llvm-objdump'), '-D', '--no-show-raw-insn', '--triple=mips',
                              '--mcpu=mips2', '--adjust-vma=%#x' % vram, e], capture_output=True, text=True).stdout
    print(f'{sec}:{sys.argv[1]} vram {vram:#x} size {size:#x}')
    hi = {}
    for line in out.splitlines():
        m = re.match(r'\s*([0-9a-f]{8}):\s+(.*)', line)
        if not m:
            continue
        text = re.sub(r'\s*<[^>]*>', '', m.group(2)).strip()
        note = ''
        mm = re.match(r'lui\s+\$(\w+), (0x[0-9a-f]+)', text)
        if mm:
            hi[mm.group(1)] = int(mm.group(2), 16) << 16
        mm = re.match(r'(addiu|lw|lh|lhu|lb|lbu|sw|sh|sb|lwc1|swc1)\s+\$(\w+), (-?0x[0-9a-f]+|-?\d+)\(\$(\w+)\)', text) \
            or re.match(r'(addiu)\s+\$(\w+), \$(\w+), (-?0x[0-9a-f]+|-?\d+)', text)
        if mm:
            if mm.group(1) == 'addiu' and text.count('$') == 2:
                base, imm = mm.group(3), int(mm.group(4), 0)
            else:
                base, imm = mm.group(4), int(mm.group(3), 0)
            if base in hi:
                note = '   ; = %#010x' % ((hi[base] + imm) & 0xFFFFFFFF)
        mm = re.match(r'jal\s+(0x[0-9a-f]+)', text)
        if mm:
            note = '   ; -> %#010x' % (0x80000000 | int(mm.group(1), 16))
        print(f'{m.group(1)}: {text}{note}')


if __name__ == '__main__':
    main()
