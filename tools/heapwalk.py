"""Walk the game's heaps in an RDRAM dump from crashcatch.py and report broken block headers.

Usage: python -I heapwalk.py DUMP_DIR [--around VADDR]

RDRAM in the dump is the recomp's layout: 32-bit words in host (little-endian) order, so a byte at address a is at
file offset (a - 0x80000000) ^ 3. HeapNode (decomp include/common_structs.h): s32 size, u8 heap_constant (0xA5),
u8 active, HeapNode *prev @8, HeapNode *next @0xC; the block's data follows the 16-byte header.
"""
import os, struct, sys

HEAPS = {'perm': 0x800B1A10, 'temp': 0x800B1A20}  # perm_heap_addr / temp_heap_addr (datasyms)


class Rdram:
    def __init__(self, path):
        self.b = open(path, 'rb').read()

    def ok(self, a):
        return 0x80000000 <= a < 0x80000000 + len(self.b)

    def w(self, a):
        return struct.unpack_from('<I', self.b, (a - 0x80000000) & ~3)[0]

    def byte(self, a):
        return self.b[(a - 0x80000000) ^ 3]

    def bytes_be(self, a, n):
        return bytes(self.byte(a + i) for i in range(n))


def walk(r, name, head, limit=20000):
    print(f'== {name} heap, first node {head:#x}')
    cur, prev_node, used, n = head, None, 0, 0
    while n < limit:
        if not r.ok(cur):
            print(f'  BROKEN: node pointer {cur:#x} (from {prev_node:#x}) is not in RDRAM')
            return prev_node
        size, const, active, prv, nxt = r.w(cur), r.byte(cur + 4), r.byte(cur + 5), r.w(cur + 8), r.w(cur + 12)
        bad = []
        if const != 0xA5: bad.append(f'constant {const:#x}')
        if prev_node is not None and prv != prev_node: bad.append(f'prev {prv:#x} != {prev_node:#x}')
        if prev_node is not None and cur != head and prev_node + r.w(prev_node) != cur:
            bad.append('not adjacent to previous block')
        if bad:
            print(f'  BROKEN node {cur:#x}: size {size:#x} active {active} prev {prv:#x} next {nxt:#x}: ' + ', '.join(bad))
            return cur
        used += size if active else 0
        prev_node, cur, n = cur, nxt, n + 1
        if cur == head:
            print(f'  ok: {n} nodes, {used:#x} bytes in use')
            return None
    print('  too many nodes'); return cur


def dump(r, a, n=0x80):
    a &= ~0xF
    for row in range(a, a + n, 16):
        bs = r.bytes_be(row, 16)
        print(f'  {row:08X}: {bs.hex(" ", 4)}  {"".join(chr(c) if 32 <= c < 127 else "." for c in bs)}')


def main():
    d = sys.argv[1]
    r = Rdram(os.path.join(d, 'rdram.bin'))
    for name, ptr in HEAPS.items():
        head = r.w(ptr)
        broken = walk(r, name, head)
        if broken:
            # The last good node, and what sits where the broken header should be.
            print('  bytes around the broken spot:')
            dump(r, broken - 0x40, 0xC0)
    if '--around' in sys.argv:
        dump(r, int(sys.argv[sys.argv.index('--around') + 1], 16), 0x100)


if __name__ == '__main__':
    main()
