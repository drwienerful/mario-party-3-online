"""Start Mario Party 3: Recompiled and watch which game screen (overlay) is running; record the game settings when a
board starts.

Usage: python -I memwatch.py [OUT_DIR]   (default D:\\Projects\\mp3-crashes\\boardstart-<time>)

Play as usual. Every screen change is printed (overlay number + name). The first time the board launcher
(`boardcall`, overlay 0x47) starts, it saves into OUT_DIR:
  - gw_before.json / gw_after.json: GwCommon, GwSystem, GwStory, GwPlayer as hex, from the last poll before the
    board launcher and the first poll inside it
  - rdram.bin: all 8 MB of N64 RAM at that moment (host word order, like crashcatch.py)
Reads memory only (no debugger). The dump is game memory: keep it out of mod source and git.
"""
import ctypes, json, os, re, struct, subprocess, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from crashcatch import k32, read, find_rdram, GAME_EXE, GAME_DIR, RDRAM_SIZE

OVL_TABLE = r'D:\Projects\marioparty3-decomp\include\ovl_table.h'
REGIONS = {'GwCommon': (0x800CC0C8, 0xA4), 'GwSystem': (0x800CD058, 0xA4), 'GwStory': (0x800D0308, 0x74),
           'GwPlayer': (0x800D1108, 0x118)}
OMOVLHISIDX, OMOVLHIS, BOARDCALL = 0x800A1768, 0x800D2010, 0x47


def ovl_names():
    try:
        return re.findall(r'OVL_DEFINE\((\w+)\)', open(OVL_TABLE).read())
    except OSError:
        return []


def n64(hp, rdram, vaddr, size):
    """Bytes at an N64 address, in N64 (big-endian) order. RDRAM words are host order, so byte a is at a ^ 3."""
    a0 = (vaddr - 0x80000000) & ~3
    a1 = (vaddr - 0x80000000 + size + 3) & ~3
    raw = read(hp, rdram + a0, a1 - a0)
    if raw is None:
        return None
    be = b''.join(raw[i:i + 4][::-1] for i in range(0, len(raw), 4))
    off = vaddr - 0x80000000 - a0
    return be[off:off + size]


def snapshot(hp, rdram):
    return {k: (n64(hp, rdram, a, s) or b'').hex() for k, (a, s) in REGIONS.items()}


def current_ovl(hp, rdram):
    idx = n64(hp, rdram, OMOVLHISIDX, 2)
    if not idx:
        return None
    i = struct.unpack('>h', idx)[0]
    if not 0 <= i < 12:
        return None
    rec = n64(hp, rdram, OMOVLHIS + 8 * i, 8)
    return struct.unpack('>ihh', rec) if rec else None


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(r'D:\Projects\mp3-crashes',
                                                             'boardstart-' + time.strftime('%Y%m%d-%H%M%S'))
    names = ovl_names()
    proc = subprocess.Popen([GAME_EXE], cwd=GAME_DIR)
    hp = k32.OpenProcess(0x0410, False, proc.pid)  # QUERY_INFORMATION | VM_READ
    print('Game started; waiting for its RAM...')
    rdram = None
    while rdram is None and proc.poll() is None:
        time.sleep(0.5)
        rdram = find_rdram(hp)
    if rdram is None:
        sys.exit('game closed before its RAM was found')
    print('RAM found. Play normally; screen changes are listed below.')
    last, prev_snap, saved = None, None, False
    while proc.poll() is None:
        cur = current_ovl(hp, rdram)
        if cur and cur != last:
            ovl, ev, st = cur
            name = names[ovl] if 0 <= ovl < len(names) else '?'
            print(f'{time.strftime("%H:%M:%S")}  overlay {ovl:#04x} {name:<16} event {ev} stat {st:#x}', flush=True)
            if ovl == BOARDCALL and not saved:
                after = snapshot(hp, rdram)
                os.makedirs(out, exist_ok=True)
                json.dump(prev_snap, open(os.path.join(out, 'gw_before.json'), 'w'), indent=1)
                json.dump(after, open(os.path.join(out, 'gw_after.json'), 'w'), indent=1)
                data = b''
                for off in range(0, RDRAM_SIZE, 0x10000):
                    data += read(hp, rdram + off, 0x10000) or bytes(0x10000)
                open(os.path.join(out, 'rdram.bin'), 'wb').write(data)
                print('Board start recorded in', out, flush=True)
                saved = True
            last = cur
        prev_snap = snapshot(hp, rdram)
        time.sleep(0.004)
    print('Game closed.')


if __name__ == '__main__':
    main()
