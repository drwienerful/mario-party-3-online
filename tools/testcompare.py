"""Compare two test runs' event logs (e.g. normal speed vs fast-forward) and say where they part ways.

python -I testcompare.py RUN_A RUN_B [--all]

RUN_A / RUN_B: a testrun.py output folder (all its run-NN\\events.jsonl, in order) or one events.jsonl.
Compares what the game did, not when: the screens (overlay calls / gotos / returns and the overlay running), the
players, the text shown and the notes, in order. Frame numbers are compared too (same frame = the game took the same
path frame for frame); wall-clock times are not. --all also compares files loaded and sounds started.
Prints the first difference per minigame, a summary line, and the real time each run took.
"""
import glob, json, os, sys

KEYS = {'ovl_call', 'ovl_goto', 'ovl_return', 'running', 'players', 'text', 'note', 'done'}
SKIP_FIELDS = {'t', 'f', 'text_raw', 'pid', 'addr'}


def load(path):
    files = [path] if path.endswith('.jsonl') else sorted(glob.glob(os.path.join(path, 'run-*', 'events.jsonl')))
    evs = []
    for p in files:
        for line in open(p, encoding='utf-8', errors='replace'):
            try:
                evs.append(json.loads(line))
            except ValueError:
                pass
    return evs


def span(evs):
    ts = [e['t'] for e in evs if 't' in e]
    return (max(ts) - min(ts)) / 1000.0 if ts else 0.0


def key(e):
    return json.dumps({k: v for k, v in e.items() if k not in SKIP_FIELDS}, sort_keys=True)


def segments(evs, kinds):
    """Split into (label, [events]) at each overlay start, so one minigame's drift doesn't hide the rest."""
    segs, cur = [], ('boot', [])
    for e in evs:
        if e.get('ev') not in kinds:
            continue
        if e['ev'] == 'running':
            segs.append(cur)
            cur = ('overlay %02X' % e.get('ovl', 0), [])
        cur[1].append(e)
    segs.append(cur)
    return segs


def main():
    a_path, b_path = sys.argv[1], sys.argv[2]
    kinds = KEYS | ({'file', 'sound', 'charfx'} if '--all' in sys.argv else set())
    a, b = load(a_path), load(b_path)
    sa, sb = segments(a, kinds), segments(b, kinds)
    same = differ = frame_shift = 0
    for i in range(max(len(sa), len(sb))):
        la, ea = sa[i] if i < len(sa) else ('(missing)', [])
        lb, eb = sb[i] if i < len(sb) else ('(missing)', [])
        ka, kb = [key(e) for e in ea], [key(e) for e in eb]
        if ka != kb or la != lb:
            differ += 1
            j = next((j for j in range(min(len(ka), len(kb))) if ka[j] != kb[j]), min(len(ka), len(kb)))
            print('DIFFERENT  %-11s / %-11s  first at event %d:' % (la, lb, j))
            print('   A:', ka[j] if j < len(ka) else '(ends)')
            print('   B:', kb[j] if j < len(kb) else '(ends)')
            continue
        same += 1
        fa = [e.get('f') for e in ea]
        fb = [e.get('f') for e in eb]
        if fa != fb:
            frame_shift += 1
            d = [y - x for x, y in zip(fa, fb) if x is not None and y is not None]
            print('same       %-11s  (%d events; frame numbers shift %+d..%+d)' % (la, len(ea), min(d), max(d)))
        else:
            print('same       %-11s  (%d events, same frames)' % (la, len(ea)))
    print('\n%d section(s) the same (%d with shifted frames), %d different' % (same, frame_shift, differ))
    ta, tb = span(a), span(b)
    fa = max((e.get('f', 0) for e in a), default=0)
    fb = max((e.get('f', 0) for e in b), default=0)
    print('A: %.0f s real time, %d game frames | B: %.0f s, %d frames%s' % (
        ta, fa, tb, fb, ' | B took %.2fx less time' % (ta / tb) if tb else ''))


if __name__ == '__main__':
    main()
