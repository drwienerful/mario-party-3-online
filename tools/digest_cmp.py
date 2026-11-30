"""Compare two netplay digest files (digest-<pid>.bin from mp3_netplay.dll) frame by frame.

python -I digest_cmp.py A.bin B.bin [--ignore 0x12,0x13,...] [--detail N]

Prints the first frame where the game state differs: which named block (GwPlayer, GwSystem, GwCommon, GwStory),
the random seed, the refresh counter (vi), the running overlay, and which 32 KB RDRAM pieces (bucket b = RDRAM
0x80000000 + b * 0x8000). Then, for every bucket, on how many of the shared frames it differed, so pieces that
differ all the time (screen buffers, audio) can go on an --ignore list. --detail N lists the first N differing frames.
"""
import struct, sys

HDR = b'MP3NDG1\0'
REC = struct.Struct('<IIIi4Q256Q')
NAMES = ['GwPlayer', 'GwSystem', 'GwCommon', 'GwStory']


def load(path):
    data = open(path, 'rb').read()
    if not data.startswith(HDR):
        sys.exit('%s: not a digest file' % path)
    n = (len(data) - len(HDR)) // REC.size
    out = []
    for i in range(n):
        v = REC.unpack_from(data, len(HDR) + i * REC.size)
        out.append({'frame': v[0], 'vi': v[1], 'seed': v[2], 'ovl': v[3], 'named': v[4:8], 'bucket': v[8:]})
    return out


def diff(a, b, ignore):
    d = []
    if a['seed'] != b['seed']:
        d.append('rnd_seed %08x/%08x' % (a['seed'], b['seed']))
    if a['ovl'] != b['ovl']:
        d.append('overlay %#x/%#x' % (a['ovl'], b['ovl']))
    for k in range(4):
        if a['named'][k] != b['named'][k]:
            d.append(NAMES[k])
    bk = [i for i in range(256) if i not in ignore and a['bucket'][i] != b['bucket'][i]]
    return d, bk


def main():
    args = sys.argv[1:]
    if len(args) < 2:
        sys.exit(__doc__)
    ignore = set()
    if '--ignore' in args:
        ignore = {int(x, 0) for x in args[args.index('--ignore') + 1].split(',') if x}
    detail = int(args[args.index('--detail') + 1]) if '--detail' in args else 3
    A, B = load(args[0]), load(args[1])
    n = min(len(A), len(B))
    print('frames: %d / %d, comparing %d' % (len(A), len(B), n))
    vi_diff = sum(1 for i in range(n) if A[i]['vi'] - A[0]['vi'] != B[i]['vi'] - B[0]['vi'])
    print('refresh counter (vi, from each run\'s start) differs on %d of %d frames' % (vi_diff, n))
    first = None
    count = [0] * 256
    shown = 0
    for i in range(n):
        d, bk = diff(A[i], B[i], ignore)
        for b in range(256):
            if A[i]['bucket'][b] != B[i]['bucket'][b]:
                count[b] += 1
        if (d or bk) and first is None:
            first = i
        if (d or bk) and shown < detail:
            shown += 1
            print('frame %d (overlay %#x): %s; buckets %s' % (i, A[i]['ovl'], ', '.join(d) or 'named same',
                  ' '.join('%02x' % x for x in bk[:24]) + (' ...' if len(bk) > 24 else '')))
    if first is None:
        print('IDENTICAL on all %d frames (ignoring %d buckets)' % (n, len(ignore)))
    else:
        print('first difference: frame %d' % first)
    for label, key in (('rnd_seed', 'seed'), ('overlay', 'ovl')):
        k = next((i for i in range(n) if A[i][key] != B[i][key]), None)
        print('first %s difference: %s' % (label, 'none' if k is None else 'frame %d' % k))
    for j, name in enumerate(NAMES):
        k = next((i for i in range(n) if A[i]['named'][j] != B[i]['named'][j]), None)
        print('first %s difference: %s' % (name, 'none' if k is None else 'frame %d' % k))
    print('buckets that ever differ (bucket: frames differing):')
    print('  ' + ' '.join('%02x:%d' % (b, count[b]) for b in range(256) if count[b]))


if __name__ == '__main__':
    main()
