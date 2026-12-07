"""Batch test runner: plays a list of minigames (or a board) unattended and ends with one HTML report.

python -I testrun.py [--minigames all|01,02,...] [--chars 4,0,1,2] [--costumes 0,-1,-1,-1] [--cpu 1,1,1,1]
                     [--level 1] [--board N[,N...] --turns N]  (several boards = one board game per lane) [--per-game SECS=240] [--out DIR] [--copy DIR] [--refresh]
                     [--shot-delay SECS=4]  (a flagged moment's screenshot is taken this long after the flag)
                     [--speed K=1]  (fast-forward: the game's clock runs K times faster, see test_log.c speed_install)
                     [--parallel N=1]  (N game copies at once, copy0..copyN-1 next to --copy; the list is dealt out)
                     [--record] [--replay RUN_DIR|FILE] [--fake-pad]  (record / replay inputs, see below)
                     [--seed N[,N...]] [--items] [--coins N]  (board event helpers, test build only: a fixed random
                      seed per run (one per lane with --parallel, so each copy plays a different game), the next item
                      (all 19 in turn) in slot 1 at every turn start, every turn's player topped up to N coins)
                     [--mg-shots 8,20]  (key-moment pictures of every minigame, these many game seconds in)
                     [--hires]  (1280x960 window drawn at full size, for close-ups)
                     [--no-keys]  (no key-moment screenshots: voice clips, Chance Time, board events)

- Runs in its own portable test copy of the game (default D:\\Projects\\mp3-test\\copy0; made on first use or with
  --refresh, like np_testcopy.py), with exactly these mods on: unlock_all (installed), costume_swap, test_log and
  quick_start_test (from the repo's build folders). The real install is only read, never changed.
- Writes config.txt for mp3_test_log.dll (chars, computer players, costumes: -1 = none, 0 = Toad; minigame numbers
  = the game's minigame-list numbers 0x01-0x47: the overlay up to 0x40, then 0x41 = Chance Time's entry (not a
  minigame, left out), 0x42 Stardust Battle, 0x43-0x46 Game Guy, 0x47 Dizzy Dinghies; testcheck.mg_ovl).
- Starts the game, follows its event log (events.jsonl) as it is written and checks it (testcheck.py). The window is
  grabbed a few times a second but only saved when the checker flags something. A minigame still running after
  --per-game game seconds (counted in game frames, so it holds at any speed) is 'stuck'; a log that stops for 60 real
  seconds is 'frozen'; a game that closes without finishing is a 'crash'. Each way the runner starts the game again
  with the rest of the list. Lists over 64 minigames go in batches of 64 (one launch each).
- --parallel N: N copies at once (own mods.json, saves and logs each), the list dealt out round-robin, one report.
  On this PC (i7-10700, RTX 4070 Super) 3-4 at --speed 16 is the sweet spot (~13-14x real time combined).
- Output (game screenshots and logs: never git): D:\\Projects\\mp3-crashes\\test-<time>\\ report.html, run-NN\\
  (config.txt, events.jsonl, game.log), shots\\, results.json (the report as data, for sweep.py).
"""
import json, os, shutil, subprocess, sys, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import watch
import testcheck
from np_testcopy import PROGRAM, SETTINGS, SETTING_DIRS, GAME_DIR, APPDATA, copy_any, program_stale

EXE = 'MarioParty3Recompiled.exe'
# Record / replay (step 7): the netplay mod makes the game deterministic and owns the input point, so both go
# through it. --record saves each launch's inputs + seed to run-NN/inputs.rec; --replay plays one back (a file, or a
# run folder: its run-01/inputs.rec). --fake-pad = player 1 is a person whose controller plays a fixed pattern
# (MP3NET_FAKE_PAD), so a recording has real inputs in it. These runs are one copy, one launch.
RECORD = '--record' in sys.argv
REPLAY = sys.argv[sys.argv.index('--replay') + 1] if '--replay' in sys.argv else None
if REPLAY and os.path.isdir(REPLAY):
    REPLAY = os.path.join(REPLAY, 'run-01', 'inputs.rec')
FAKE_PAD = '--fake-pad' in sys.argv
NO_KEYS = '--no-keys' in sys.argv
HIRES = '--hires' in sys.argv  # window 1280x960 at window resolution (sharper close-ups; slower)
if '--mg-shots' in sys.argv:  # --mg-shots 8,20: pictures of each minigame 8 and 20 game seconds in
    testcheck.Checker.mg_shots = tuple(float(x) for x in sys.argv[sys.argv.index('--mg-shots') + 1].split(','))
NETPLAY_MODS = [
    (os.path.join(REPO, 'mods', 'netplay', 'build', 'mp3_netplay.nrm'), 'mp3_netplay'),
    (os.path.join(REPO, 'mods', 'netplay', 'build', 'mp3_netplay.dll'), None),
]
MODS = [  # (source file, mod id or None for a DLL)
    (os.path.join(APPDATA, 'mods', 'mp3_unlock_all.nrm'), 'mp3_unlock_all'),
    (os.path.join(REPO, 'mods', 'costume_swap', 'build', 'mp3_costume_swap.nrm'), 'mp3_costume_swap'),
    (os.path.join(REPO, 'mods', 'costume_swap', 'build', 'mp3_costume_swap.dll'), None),
    (os.path.join(REPO, 'mods', 'test_log', 'build', 'mp3_test_log.nrm'), 'mp3_test_log'),
    (os.path.join(REPO, 'mods', 'test_log', 'build', 'mp3_test_log.dll'), None),
    (os.path.join(REPO, 'mods', 'quick_start', 'build', 'mp3_quick_start_test.nrm'), 'mp3_quick_start_test'),
]
SHOT_DELAY = float(sys.argv[sys.argv.index('--shot-delay') + 1]) if '--shot-delay' in sys.argv else 4.0
SPEED = float(sys.argv[sys.argv.index('--speed') + 1]) if '--speed' in sys.argv else 1.0
FPS = 30  # game frames (FlushController calls) per game second
FROZEN = 60  # real seconds without a new log line = the game froze
MAX_LIST = 64  # minigames per launch (test_log.c TlogConfig: words 2-65)
ALL_MINIGAMES = list(range(0x01, 0x48))  # 0x41 (Chance Time's list entry) is listed as can't-test (main)


def arg(name, default=None):
    a = sys.argv
    return a[a.index(name) + 1] if name in a else default


def ints(s):
    return [int(x, 16) if x.strip().lower().startswith('0x') else int(x) for x in s.split(',') if x.strip()]


def prepare_copy(dest, refresh):
    """A portable test copy with only the test mods (made once; mods refreshed every run)."""
    if not refresh and os.path.exists(os.path.join(dest, EXE)) and program_stale(dest):  # another game version
        for name in PROGRAM:
            if name == 'assets' and os.path.isdir(os.path.join(dest, name)):
                shutil.rmtree(os.path.join(dest, name))
            copy_any(os.path.join(GAME_DIR, name), os.path.join(dest, name))
    if refresh or not os.path.exists(os.path.join(dest, EXE)):
        os.makedirs(dest, exist_ok=True)
        for name in PROGRAM:
            copy_any(os.path.join(GAME_DIR, name), os.path.join(dest, name))
        open(os.path.join(dest, 'portable.txt'), 'w').close()
        for name in SETTINGS + SETTING_DIRS:
            copy_any(os.path.join(APPDATA, name), os.path.join(dest, name))
    md = os.path.join(dest, 'mods')
    os.makedirs(md, exist_ok=True)
    for f in os.listdir(md):  # only our test mods in a test copy
        os.remove(os.path.join(md, f))
    ids = []
    for src, mid in MODS + (NETPLAY_MODS if RECORD or REPLAY else []):
        shutil.copy2(src, md)
        if mid:
            ids.append(mid)
    json.dump({'enabled_mods': ids, 'latest_game_mode': '', 'mod_order': ids},
              open(os.path.join(dest, 'mods.json'), 'w'), indent=4)
    # Light graphics: original resolution and frame rate, no anti-aliasing (less GPU work per frame, so fast runs
    # keep up). Only the test copy's settings; the real install's are never touched.
    gp = os.path.join(dest, 'graphics.json')
    g = json.load(open(gp)) if os.path.exists(gp) else {}
    g.update({'res_option': 'Auto' if HIRES else 'Original', 'msaa_option': 'None', 'rr_option': 'Original'})
    json.dump(g, open(gp, 'w'), indent=4)
    # Muted (the user's ask: fast runs are loud). The event log still has every sound: it hooks the game's calls.
    sp = os.path.join(dest, 'sound.json')
    snd = json.load(open(sp)) if os.path.exists(sp) else {}
    snd['main_volume'] = 0
    json.dump(snd, open(sp, 'w'), indent=4)


def write_config(run_dir, mgs, opts):
    lines = ['# written by tools/testrun.py',
             'minigames=' + ','.join('0x%02x' % m for m in mgs),
             'chars=' + opts['chars'], 'cpu=' + opts['cpu'], 'level=' + opts['level'],
             'costumes=' + opts['costumes'], 'board=' + opts['board'], 'turns=' + opts['turns'],
             'flags=%d' % (3 if '--try-special' in sys.argv else 1),
             'seed=%d' % opts.get('seed', 0), 'items=%d' % opts.get('items', 0), 'coins=%d' % opts.get('coins', 0)]
    open(os.path.join(run_dir, 'config.txt'), 'w').write('\n'.join(lines) + '\n')


def run_once(copy, run_dir, shots, mgs, opts, checker, per_game, say, tag=''):
    """One launch of the game. Returns the minigames still to play (after a crash or a stuck one), or []."""
    os.makedirs(run_dir, exist_ok=True)
    later, mgs = mgs[MAX_LIST:], mgs[:MAX_LIST]  # config.txt holds 64 minigames: the rest go in the next launch
    write_config(run_dir, mgs, opts)
    ev_path = os.path.join(run_dir, 'events.jsonl')
    open(ev_path, 'w').close()
    env = dict(os.environ, MP3TEST_DIR=os.path.abspath(run_dir), MP3TEST_SPEED=str(SPEED))
    if RECORD or REPLAY:
        env['MP3NET_LOG'] = os.path.abspath(run_dir)
        env['MP3NET_NOISE'] = os.path.join(REPO, 'mods', 'netplay', 'noise.txt')
    if RECORD:
        env['MP3NET_RECORD'] = os.path.join(os.path.abspath(run_dir), 'inputs.rec')
    if REPLAY:
        env['MP3NET_REPLAY'] = os.path.abspath(REPLAY)
    if FAKE_PAD and not REPLAY:
        env['MP3NET_FAKE_PAD'] = '2'  # pattern + Start on the rules screen
    gamelog = open(os.path.join(run_dir, 'game.log'), 'w')
    proc = subprocess.Popen([os.path.join(copy, EXE), '--boot', '--window', '1280x960' if HIRES else '640x480'], cwd=copy, stdout=gamelog,
                            stderr=subprocess.STDOUT, env=env)
    # Timers in game frames (FlushController calls, ~30 a game second), so they hold at any speed and under load:
    # a minigame running longer than per_game game seconds is stuck; a log that stops moving for FROZEN real
    # seconds is a frozen game.
    t0 = last_event = time.time()
    cur_f = progress_f = 0
    hwnd, frame, pos, started, buf, pending = None, None, 0, [], b'', []
    ev_file = open(ev_path, 'rb')
    try:
        while True:
            alive = proc.poll() is None
            chunk = ev_file.read()
            buf += chunk
            *lines, buf = buf.split(b'\n')
            for raw in lines:
                try:
                    ev = json.loads(raw)
                except ValueError:
                    continue
                last_event = time.time()
                cur_f = max(cur_f, ev.get('f', 0))
                if ev.get('ev') == 'running' and 0x01 <= ev.get('ovl', 0) <= 0x46:
                    started.append(ev.get('mg') or ev['ovl'])  # list numbers = minigame index (testcheck)
                    progress_f = cur_f
                    say('  %5.0fs  minigame %02X %s' % (time.time() - t0, started[-1], testcheck.mg_name(started[-1])))
                elif ev.get('ev') == 'running':
                    progress_f = cur_f
                for f in checker.feed(ev):
                    if f['severity'] == 'key':
                        if NO_KEYS:
                            continue
                        say('  %5.0fs  key: %s' % (time.time() - t0, f['msg']))
                        for d in f['delays'] or (1.0,):
                            pending.append((cur_f + int(d * FPS), f))
                    else:
                        say('  %5.0fs  FLAG %s: %s' % (time.time() - t0, f['rule'], f['msg']))
                        pending.append((cur_f + int(SHOT_DELAY * FPS), f))  # files load before they're drawn
                pending.sort(key=lambda x: x[0])
            if not alive and not chunk:
                break
            if hwnd is None and alive:
                hwnd = watch.find_window(proc.pid)
            if hwnd and alive:
                g = watch.grab(hwnd)
                frame = g if g else frame
                while pending and (pending[0][0] <= cur_f or not alive):
                    _, f = pending.pop(0)
                    g = watch.grab(hwnd, half=False)
                    if g:
                        name = 'shot-%s%03d.png' % (tag, len(os.listdir(shots)))
                        watch.png(os.path.join(shots, name), *g)
                        f['shot'] = f['shot'] or 'shots/' + name
                        f['shots'].append('shots/' + name)
            frozen = time.time() - last_event > FROZEN
            if alive and (cur_f - progress_f > per_game * FPS or frozen):
                f = checker.crash('frozen: the game stopped for %d s' % FROZEN if frozen else
                                  'stuck: no new screen for %d game seconds' % per_game)
                if f and frame:
                    name = 'shot-%s%03d.png' % (tag, len(os.listdir(shots)))
                    watch.png(os.path.join(shots, name), *frame)
                    f['shot'] = 'shots/' + name
                say('  stuck, closing the game')
                proc.kill()
                break
            time.sleep(0.25)
    finally:
        if proc.poll() is None:
            proc.kill()
        proc.wait()
        ev_file.close()
    code = proc.returncode
    if checker.done:  # finished; anything on the list that never started gets another launch (run_lane stops
        return [m for m in mgs if m not in set(started)] + later  # when a launch makes no progress)
    if code != 0 or not checker.done:
        if checker.cur['status'] != 'crash':
            checker.crash('game closed without finishing (exit code %#x)' % (code & 0xFFFFFFFF))
            say('  crash: exit code %#x' % (code & 0xFFFFFFFF))
    # Start again after the minigame that was running (or the first not started).
    done_set = set(started)
    rest = [m for m in mgs if m not in done_set]
    return rest + later


def run_lane(copy, out, shots, mgs, opts, per_game, say, tag, results):
    """One copy of the game working through its share of the list, relaunching after a crash or a stuck one."""
    if opts.get('seed'):
        say('seed %d' % opts['seed'])
    expect = [int(x) for x in opts['costumes'].split(',')]
    todo, k = list(mgs), 0
    while True:
        k += 1
        ch = testcheck.Checker(expect)
        results.append(('%srun %d' % (tag and tag + ' ', k), ch))
        say('run %d: %s' % (k, ' '.join('%02X' % x for x in todo) or 'board'))
        rest = run_once(copy, os.path.join(out, '%srun-%02d' % (tag and tag + '-', k)), shots, todo, opts, ch,
                        per_game, say, tag)
        if not rest or rest == todo or k >= 60 or RECORD or REPLAY:  # finished, no progress, or a recording
            return k
        todo = rest


def main():
    opts = {'chars': arg('--chars', '4,0,1,2'), 'cpu': arg('--cpu', '1,1,1,1'), 'level': arg('--level', '1'),
            'costumes': arg('--costumes', '0,-1,-1,-1'), 'board': arg('--board', '0'), 'turns': arg('--turns', '20'),
            'items': 1 if '--items' in sys.argv else 0, 'coins': int(arg('--coins', '0'))}
    m = arg('--minigames', 'all')
    mgs = ALL_MINIGAMES if m == 'all' else ([] if m == 'board' else ints(m) if 'x' in m else [int(x, 16) for x in m.split(',')])
    planned = list(mgs)
    # 0x41 is Chance Time's entry in the minigame list (no minigame): the rules screen can't start it, and trying also uses up the
    # next list entry (CLAUDE.md, Milestone 4 step 2): left out, and listed in the report as not run with the reason.
    skipped = {m: "Chance Time's entry in the minigame list, not a minigame" for m in mgs if m == 0x41}
    mgs = [m for m in mgs if m not in skipped]
    per_game = float(arg('--per-game', '240'))  # game seconds
    copy = arg('--copy', r'D:\Projects\mp3-test\copy0')
    lanes = max(1, int(arg('--parallel', '1')))
    if RECORD or REPLAY:
        lanes = 1  # a recording is one game from start to end
    if FAKE_PAD or REPLAY:
        c = opts['cpu'].split(',')
        opts['cpu'] = ','.join(['0'] + c[1:])  # player 1 is the person (the recorded / fake controller)
    if not mgs:
        lanes = 1  # a board game can't be split
    out = arg('--out', os.path.join(r'D:\Projects\mp3-crashes', 'test-' + time.strftime('%Y%m%d-%H%M%S')))
    shots = os.path.join(out, 'shots')
    os.makedirs(shots, exist_ok=True)
    log = open(os.path.join(out, 'runner.txt'), 'w')
    lock = threading.Lock()

    def sayer(tag):
        def say(*a):
            s = ' '.join(str(x) for x in a)
            s = '[%s] %s' % (tag, s) if tag else s
            with lock:
                print(s, flush=True)
                log.write(s + '\n')
                log.flush()
        return say

    say = sayer('')
    copies = [copy] if lanes == 1 else [os.path.join(os.path.dirname(copy), 'copy%d' % i) for i in range(lanes)]
    for c in copies:
        prepare_copy(c, '--refresh' in sys.argv)
    say('test copies:', ', '.join(copies))
    say('minigames:', ' '.join('%02X' % x for x in mgs) or 'board')
    t0 = time.time()
    shares = [mgs[i::lanes] for i in range(lanes)] if mgs else [[]]
    results = [[] for _ in range(lanes)]
    launches = [0] * lanes

    seeds = ints(arg('--seed', '0'))
    if not mgs and len(seeds) < len(opts['board'].split(',')):
        seeds = (seeds * 9)[:len(opts['board'].split(','))]
    if not mgs and len(seeds) > 1:
        lanes = min(len(seeds), max(lanes, len(seeds)))  # several seeds = that many board games at once
        copies = [os.path.join(os.path.dirname(copy), 'copy%d' % i) for i in range(lanes)]
        for c in copies:
            prepare_copy(c, False)
        shares = [[] for _ in range(lanes)]
        results = [[] for _ in range(lanes)]
        launches = [0] * lanes

    def lane(i):
        tag = 'c%d' % i if lanes > 1 else ''
        o = dict(opts, seed=seeds[i % len(seeds)] if seeds else 0)
        bl = opts['board'].split(',')
        o['board'] = bl[i % len(bl)].strip()  # --board a,b,c: one board per lane
        launches[i] = run_lane(copies[i], out, shots, shares[i], o, per_game, sayer(tag), tag, results[i])

    threads = [threading.Thread(target=lane, args=(i,)) for i in range(lanes)]
    for i, t in enumerate(threads):
        t.start()
        time.sleep(1.0)  # stagger the launches a little
    for t in threads:
        t.join()
    checkers = [c for r in results for c in r]
    info = ('chars %s, costumes %s, computer %s, %d minigame(s), %.1f min, %d launch(es), speed %g, %d at once'
            % (opts['chars'], opts['costumes'], opts['cpu'], len(mgs), (time.time() - t0) / 60, sum(launches),
               SPEED, lanes))
    rep = os.path.join(out, 'report.html')
    links = [('runner log', 'runner.txt')] + sorted(
        (d + ' events', d + '/events.jsonl') for d in os.listdir(out) if 'run-' in d and os.path.isdir(os.path.join(out, d)))
    testcheck.write_report(rep, checkers, info, planned=planned, links=links, reasons=skipped)
    # The same results as data (tools/sweep.py merges several runs into one report).
    json.dump({'info': info, 'opts': opts, 'planned': planned, 'skipped': {'%02x' % k: v for k, v in skipped.items()},
               'runs': [{'label': l, 'scen': c.scen} for l, c in checkers]},
              open(os.path.join(out, 'results.json'), 'w'), default=list)
    say('done in %.0f s' % (time.time() - t0))
    say('report:', rep)


if __name__ == '__main__':
    main()
