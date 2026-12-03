"""Compare two RDRAM files (the netplay DLL's autopsy-f<frame>-seat<n>.bin, or crashcatch/watch dumps) and say
what each differing spot is.

python -I rdiff.py A.bin B.bin [--noise FILE] [--top N] [--gap BYTES]

RDRAM files are in the recomp's layout (32-bit words in host order: byte a is at (a - 0x80000000) ^ 3).
Differing bytes are merged into ranges (closer than --gap, default 16), biggest first, and each range is named:
- noise: inside a range of the noise list (mods/netplay/noise.txt), with its reason
- framebuffer N: one of the game's three 320x240 screen buffers (pointers at D_800A1240_main)
- perm/temp heap block: the heap block holding it (block start, size, offset)
- a data symbol: the nearest name in syms/marioparty3.us.datasyms.toml at or below it (+offset), when within 0x400
Then a few differing words, A vs B, so you can see what kind of value it is (counter, pointer, float...).
"""
import bisect, os, re, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
DATASYMS = os.path.join(HERE, '..', 'syms', 'marioparty3.us.datasyms.toml')
HEAPS = {'perm': 0x800B1A10, 'temp': 0x800B1A20}  # perm_heap_addr / temp_heap_addr
FRAMEBUFS = 0x800A1240                             # D_800A1240_main: 3 pointers
FB_SIZE = 320 * 240 * 2


class Rdram:
    def __init__(self, path):
        self.b = open(path, 'rb').read()

    def ok(self, a):
        return 0x80000000 <= a < 0x80000000 + len(self.b)

    def w(self, a):
        return struct.unpack_from('<I', self.b, (a - 0x80000000) & ~3)[0]

    def byte(self, a):
        return self.b[(a - 0x80000000) ^ 3]


def load_syms():
    syms = []
    for m in re.finditer(r'name = "([^"]+)", vram = (0x[0-9A-Fa-f]+)', open(DATASYMS).read()):
        if '.NON_MATCHING' not in m.group(1):
            syms.append((int(m.group(2), 16), m.group(1)))
    syms.sort()
    return syms


def load_noise(path):
    out = []
    if path:
        for line in open(path):
            reason = line.split('#', 1)[1].strip() if '#' in line else ''
            parts = line.split('#', 1)[0].split()
            if len(parts) >= 2:
                # "when=N" ranges apply only while that board loader runs (the DLL knows; a dump doesn't): say so.
                when = [p for p in parts[2:] if p.startswith('when=')]
                if when:
                    reason = 'only while loader %s runs: %s' % (when[0][5:], reason)
                out.append((int(parts[0], 16) & ~3, (int(parts[1], 16) + 3) & ~3, reason))  # whole words, like the DLL
    return out


def heap_blocks(r):
    blocks = []
    for name, ptr in HEAPS.items():
        head = r.w(ptr)
        cur, n = head, 0
        while r.ok(cur) and n < 20000:
            size, nxt = r.w(cur), r.w(cur + 12)
            blocks.append((cur, size, name, r.byte(cur + 5)))
            cur, n = nxt, n + 1
            if cur == head:
                break
    blocks.sort()
    return blocks


def ranges(a, b, gap, noise=()):
    # A range never mixes noise and non-noise words, so a real difference next to a noise one is not hidden.
    def is_noise(addr):
        return any(lo <= addr < hi for lo, hi, _ in noise)
    out = []
    n = min(len(a.b), len(b.b))
    # Compare 4 KB pages first (fast), then bytes inside differing pages.
    for page in range(0, n, 0x1000):
        if a.b[page:page + 0x1000] == b.b[page:page + 0x1000]:
            continue
        for i in range(page, min(page + 0x1000, n), 4):
            if a.b[i:i + 4] != b.b[i:i + 4]:
                addr = 0x80000000 + i
                nz = is_noise(addr)
                if out and addr - out[-1][1] <= gap and out[-1][2] == nz:
                    out[-1][1] = addr + 4
                else:
                    out.append([addr, addr + 4, nz])
    return [(lo, hi) for lo, hi, _ in out]


def describe(lo, hi, syms, noise, fbs, blocks):
    names = []
    for nlo, nhi, why in noise:
        if nlo <= lo < nhi:
            names.append('noise (%s)' % why)
    for k, fb in enumerate(fbs):
        if fb <= lo < fb + FB_SIZE:
            names.append('framebuffer %d' % k)
    i = bisect.bisect_right(blocks, (lo, 0xFFFFFFFF)) - 1
    if i >= 0:
        start, size, heap, active = blocks[i]
        if start <= lo < start + size:
            names.append('%s heap block %#x size %#x %s +%#x' % (heap, start, size, 'used' if active else 'free',
                                                                 lo - start - 16))
    j = bisect.bisect_right(syms, (lo, '\xff')) - 1
    if j >= 0 and lo - syms[j][0] < 0x400 and not names:
        names.append('%s+%#x' % (syms[j][1], lo - syms[j][0]))
    return '; '.join(names) or '?'


def main():
    args = sys.argv[1:]
    if len(args) < 2:
        sys.exit(__doc__)
    a, b = Rdram(args[0]), Rdram(args[1])
    top = int(args[args.index('--top') + 1]) if '--top' in args else 40
    gap = int(args[args.index('--gap') + 1], 0) if '--gap' in args else 16
    noise = load_noise(args[args.index('--noise') + 1] if '--noise' in args else None)
    syms = load_syms()
    fbs = [a.w(FRAMEBUFS + 4 * k) for k in range(3)]
    blocks = heap_blocks(a)
    rs = ranges(a, b, gap, noise)
    total = sum(hi - lo for lo, hi in rs)
    print('%d differing ranges, %d bytes in all; framebuffers at %s' % (len(rs), total, ' '.join('%#x' % f for f in fbs)))
    named = [(hi - lo, lo, hi, describe(lo, hi, syms, noise, fbs, blocks)) for lo, hi in rs]
    unexplained = [x for x in named if not x[3].startswith(('noise', 'framebuffer'))]
    print('%d ranges not noise or framebuffer' % len(unexplained))
    for size, lo, hi, what in sorted(named, key=lambda x: (x[3].startswith(('noise', 'framebuffer')), -x[0]))[:top]:
        words = []
        for addr in range(lo, min(hi, lo + 16), 4):
            words.append('%08x/%08x' % (a.w(addr), b.w(addr)))
        print('%#010x-%#010x %6d  %-60s %s' % (lo, hi, size, what[:60], ' '.join(words)))


if __name__ == '__main__':
    main()
