"""Mario Party 3 (USA) mainfs reader, ported from the decomp's data.c / decode.c.
  python3 -I mainfs.py ROM list            -> every dir: file count
  python3 -I mainfs.py ROM list DIR        -> each file in DIR: size, compression, first bytes
  python3 -I mainfs.py ROM extract DIR OUT -> decompressed files to OUT/DIR_FILE.bin
"""
import struct, sys, os

FS = 0x557E20
rom = open(sys.argv[1], 'rb').read()
u32 = lambda o: struct.unpack('>I', rom[o:o + 4])[0]

def dirs():
    n = u32(FS)
    return [FS + u32(FS + 4 + 4 * i) for i in range(n)]

def files(d):
    n = u32(d)
    return [d + u32(d + 4 + 4 * i) for i in range(n)]

def decode(off):
    size, ctype = u32(off), u32(off + 4)
    src = off + 8
    out = bytearray()
    if ctype == 0:
        return bytes(rom[src:src + size]), ctype
    if ctype == 1:  # LZSS, 1 KiB window starting at 958
        win = bytearray(1024); wp = 958; flag = 0; p = src
        while len(out) < size:
            flag >>= 1
            if not flag & 0x100:
                flag = 0xFF00 | rom[p]; p += 1
            if flag & 1:
                b = rom[p]; p += 1
                out.append(b); win[wp] = b; wp = (wp + 1) & 0x3FF
            else:
                b1, ln = rom[p], rom[p + 1]; p += 2
                b1 |= (ln & 0xC0) << 2
                ln = 3 + (ln & 0x3F)
                for i in range(ln):
                    v = win[(b1 + i) & 0x3FF]
                    out.append(v); win[wp] = v; wp = (wp + 1) & 0x3FF
        return bytes(out[:size]), ctype
    if ctype in (2, 3, 4):  # slide (yaz0-like), skip 4 bytes
        p = src + 4; bits = 0; code = 0
        while len(out) < size:
            if bits == 0:
                code = u32(p); p += 4; bits = 32
            if code & 0x80000000:
                out.append(rom[p]); p += 1
            else:
                b, b2 = rom[p], rom[p + 1]; p += 2
                back = ((b << 8) | b2) & 0xFFF
                cnt = b >> 4
                if cnt == 0:
                    cnt = 0x12 + rom[p]; p += 1
                else:
                    cnt += 2
                start = len(out) - back
                for i in range(cnt):
                    j = start + i - 1
                    out.append(out[j] if j >= 0 else 0)
            code = (code << 1) & 0xFFFFFFFF; bits -= 1
        return bytes(out[:size]), ctype
    if ctype == 5:  # RLE
        p = src
        while len(out) < size:
            c = rom[p]; p += 1
            if c < 0x80:
                out += bytes([rom[p]]) * c; p += 1
            else:
                c -= 0x80; out += rom[p:p + c]; p += c
        return bytes(out[:size]), ctype
    raise ValueError(f'compression {ctype}')

cmd = sys.argv[2]
D = dirs()
if cmd == 'list' and len(sys.argv) == 3:
    for i, d in enumerate(D):
        print(f'dir {i:3d} (0x{i:02X}): {u32(d)} files')
elif cmd == 'list':
    di = int(sys.argv[3], 0)
    for j, f in enumerate(files(D[di])):
        data, ct = decode(f)
        print(f'{di:02X}:{j:03X} size {len(data):7d} comp {ct} head {data[:16].hex()}')
elif cmd == 'extract':
    di = int(sys.argv[3], 0); outd = sys.argv[4]; os.makedirs(outd, exist_ok=True)
    for j, f in enumerate(files(D[di])):
        data, ct = decode(f)
        open(os.path.join(outd, f'{di:02X}_{j:03X}.bin'), 'wb').write(data)
