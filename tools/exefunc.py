"""Which game function a crash address in MarioParty3Recompiled.exe belongs to.
python3 -I exefunc.py EXE_OFFSET      (crashcatch.py's info.json "exe_offset", e.g. 0x3eaffe)

1. .pdata (x64 unwind table) gives the host function holding that offset.
2. The recomp keeps, per code section, a table of {u64 host function pointer, u32 offset in the section, u32 size};
   find the entry pointing at that host function.
3. The section is the one whose symbols (syms/) have a function at section vram + offset with that size.
Reads only the exe and the symbol files."""
import os, re, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from paths import SYMS
from crashcatch import GAME_EXE

off = int(sys.argv[1], 0)
exe = open(GAME_EXE, 'rb').read()
pe = struct.unpack_from('<I', exe, 0x3C)[0]
nsec = struct.unpack_from('<H', exe, pe + 6)[0]
optsz = struct.unpack_from('<H', exe, pe + 20)[0]
imagebase = struct.unpack_from('<Q', exe, pe + 24 + 24)[0]
secs = []
for i in range(nsec):
    o = pe + 24 + optsz + 40 * i
    name = exe[o:o + 8].rstrip(b'\0').decode()
    vsize, va, rsize, raw = struct.unpack_from('<IIII', exe, o + 8)
    secs.append((name, va, vsize, raw, rsize))
def sec(n):
    return next(s for s in secs if s[0] == n)

_, pva, psz, praw, _ = sec('.pdata')
start = None
for i in range(0, psz, 12):
    b, e, _u = struct.unpack_from('<III', exe, praw + i)
    if b <= off < e:
        start = b
        break
if start is None:
    sys.exit('offset %#x is in no .pdata function' % off)
host = imagebase + start
print('host function at exe offset %#x (+%#x into it)' % (start, off - start))

pat = struct.pack('<Q', host)
syms = open(SYMS).read()
blocks = re.findall(r'name = "([^"]+)"\s*\nrom = 0x[0-9A-Fa-f]+\s*\nvram = (0x[0-9A-Fa-f]+)\s*\nsize = 0x[0-9A-Fa-f]+\s*\n\s*functions = \[(.*?)\n\]', syms, re.S)
funcs = {}
for name, vram, body in blocks:
    for fn, fv, fs in re.findall(r'name = "([^"]+)", vram = (0x[0-9A-Fa-f]+), size = (0x[0-9A-Fa-f]+)', body):
        funcs.setdefault((int(fv, 16) - int(vram, 16), int(fs, 16)), []).append((name, fn, fv))
found = False
for m in re.finditer(re.escape(pat), exe):
    sec_off, size = struct.unpack_from('<II', exe, m.start() + 8)
    for name, fn, fv in funcs.get((sec_off, size), []):
        print('  %s %s (vram %s, size %#x)' % (name, fn, fv, size))
        found = True
if not found:
    print('no function table entry found (a runtime/library function, not game code)')
