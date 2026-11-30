"""One-command netplay determinism test: two (or more) copies of the game play side by side in step, and the first
frame where they differ is taken apart automatically.

python -I np_test.py [SECONDS=200] [--build] [--seats N] [--every MS=1000] [--out DIR] [--no-noise] [--fake-pad 0,1] [--mods a,b]

--fake-pad SEATS: those seats' controller 1 plays itself (MP3NET_FAKE_PAD: A/B taps, stick left/right); seat N's
controller is player N on every copy.
--mods a,b: exactly these mods on (plus mp3_netplay); default: watch.py's usual set (unlock_all, costume_swap,
quick_start_watch) plus mp3_netplay.

1. --build: rebuilds mods/netplay (mod + DLL).
2. Makes or refreshes the portable test copies D:\\Projects\\mp3-netplay-test\\A, B, ... (tools/np_testcopy.py).
3. Starts one tools/watch.py per copy at the same time (all-computer Quick Start, mp3_netplay on), linked through
   shared memory (MP3NET_PAIR): each frame every copy waits for the others, then compares fingerprints. Noise ranges
   from mods/netplay/noise.txt are left out (--no-noise: compare everything).
4. Report: PASS, or the first differing frame with what differed, the screen, the time, rdiff.py's list of what the
   differing memory is, and the screenshot taken nearest that moment.
Output: DIR (default D:\\Projects\\mp3-crashes\\nptest-<time>)\\seat0, seat1, ... and report.txt. Holds game memory and
screenshots: never in git.
"""
import glob, os, re, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
COPIES = r'D:\Projects\mp3-netplay-test'
NOISE = os.path.join(REPO, 'mods', 'netplay', 'noise.txt')


def main():
    args = sys.argv[1:]
    secs = args[0] if args and not args[0].startswith('--') else '200'
    seats = int(args[args.index('--seats') + 1]) if '--seats' in args else 2
    every = args[args.index('--every') + 1] if '--every' in args else '1000'
    fake = args[args.index('--fake-pad') + 1].split(',') if '--fake-pad' in args else []
    # Mods: watch.py's usual set + netplay, or --mods a,b = exactly those (netplay is always added).
    mods = (['--only', ','.join(sorted(set(args[args.index('--mods') + 1].split(',')) | {'mp3_netplay'}))]
            if '--mods' in args else ['--also', 'mp3_netplay'])
    out = args[args.index('--out') + 1] if '--out' in args else os.path.join(
        r'D:\Projects\mp3-crashes', 'nptest-' + time.strftime('%Y%m%d-%H%M%S'))
    os.makedirs(out, exist_ok=True)
    report = open(os.path.join(out, 'report.txt'), 'w')

    def say(*a):
        line = ' '.join(str(x) for x in a)
        print(line, flush=True)
        report.write(line + '\n')
        report.flush()

    if '--build' in args:
        r = subprocess.run(['powershell', '-ExecutionPolicy', 'Bypass', '-File',
                            os.path.join(REPO, 'mods', 'netplay', 'build.ps1')], capture_output=True, text=True)
        if r.returncode != 0:
            sys.exit('build failed:\n' + r.stdout + r.stderr)
        say('built mods/netplay')
    copies = [os.path.join(COPIES, chr(ord('A') + s)) for s in range(seats)]
    for c in copies:
        extra = ['--mods-only'] if os.path.exists(os.path.join(c, 'MarioParty3Recompiled.exe')) else []
        subprocess.run([sys.executable, '-I', os.path.join(HERE, 'np_testcopy.py'), c] + extra, check=True,
                       capture_output=True)
    pair = 'nptest%d' % os.getpid()
    procs = []
    for s, c in enumerate(copies):
        d = os.path.join(out, 'seat%d' % s)
        os.makedirs(d, exist_ok=True)
        env = dict(os.environ, MP3NET_PAIR=pair, MP3NET_SEAT=str(s), MP3NET_SEATS=str(seats))
        if str(s) in fake:
            env['MP3NET_FAKE_PAD'] = '1'
        if '--no-noise' not in args and os.path.exists(NOISE):
            env['MP3NET_NOISE'] = NOISE
        log = open(os.path.join(out, 'seat%d.log' % s), 'w')
        procs.append(subprocess.Popen([sys.executable, '-I', os.path.join(HERE, 'watch.py'), secs, '--every', every,
                                       '--game-dir', c, '--out', d] + mods,
                                      env=env, stdout=log, stderr=subprocess.STDOUT))
        time.sleep(2)  # let the first one take its window before the next starts
    say('running %d copies for %s s (pair %s) ...' % (seats, secs, pair))
    for p in procs:
        p.wait()

    # ---- Report ----
    seat0 = os.path.join(out, 'seat0')
    reports = sorted(glob.glob(os.path.join(out, 'seat*', 'autopsy-seat*.txt')))
    first = None
    for path in reports:
        text = open(path).read()
        m = re.search(r'^frame (\d+) \(overlay (0x[0-9a-f]+|0), (\d+) ms\): DIFFERENT:(.*)$', text, re.M)
        if m and (first is None or int(m.group(1)) < first[0]):
            first = (int(m.group(1)), m.group(2), int(m.group(3)), m.group(4).strip())
        if 'stopped answering' in text:
            say('WARNING (%s): a copy stopped answering; the comparison after that is incomplete' % os.path.basename(path))
    digests = [sorted(glob.glob(os.path.join(out, 'seat%d' % s, 'digest-*.bin'))) for s in range(seats)]
    frames = []
    for d in digests:
        frames.append(os.path.getsize(d[-1]) // 2100 if d else 0)
    say('frames recorded per copy (about): %s' % frames)
    if not all(frames):
        say('FAIL: a copy recorded nothing (did the game start? see seatN.log and seatN/game.log)')
        return
    if first is None:
        say('PASS: all copies identical on every compared frame')
        return
    frame, ovl, ms, what = first
    say('FAIL: first difference at frame %d (screen %s, %.1f s into the game):%s' % (frame, ovl, ms / 1000, ''))
    say('   ', what)
    dumps = [sorted(glob.glob(os.path.join(out, 'seat%d' % s, 'autopsy-f%d-seat%d.bin' % (frame, s)))) for s in range(seats)]
    if all(dumps):
        say('memory differences (rdiff.py, seat 0 vs seat 1):')
        r = subprocess.run([sys.executable, '-I', os.path.join(HERE, 'rdiff.py'), dumps[0][0], dumps[1][0], '--noise',
                            NOISE if os.path.exists(NOISE) else os.devnull, '--top', '30'],
                           capture_output=True, text=True)
        for line in r.stdout.splitlines():
            say('   ', line)
    # Later saves: memory where a new area started to differ (the DLL saves up to 8).
    later = sorted({int(m) for m in re.findall(r'autopsy-f(\d+)-seat0\.bin', ' '.join(os.listdir(seat0)))} - {frame})
    for f in later:
        a = os.path.join(out, 'seat0', 'autopsy-f%d-seat0.bin' % f)
        b = os.path.join(out, 'seat1', 'autopsy-f%d-seat1.bin' % f)
        if os.path.exists(b):
            say('new area differing at frame %d (rdiff, leaving out noise):' % f)
            r = subprocess.run([sys.executable, '-I', os.path.join(HERE, 'rdiff.py'), a, b, '--noise',
                                NOISE if os.path.exists(NOISE) else os.devnull, '--top', '12'],
                               capture_output=True, text=True)
            for line in r.stdout.splitlines()[1:]:
                if 'noise (' not in line and 'framebuffer' not in line:
                    say('   ', line)
    # Screenshot nearest that moment: watch.py starts its clock a moment before the game's first frame.
    shots = sorted(glob.glob(os.path.join(seat0, 'frames', '*.png')))
    if shots:
        k = min(len(shots) - 1, int((ms / 1000 + 2) * 1000 / int(every)))
        say('screenshot near that moment:', shots[k])
    say('full report:', os.path.join(out, 'report.txt'))


if __name__ == '__main__':
    main()
