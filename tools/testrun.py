"""Batch test runner: plays a list of minigames (or a board) unattended and ends with one HTML report.

python -I testrun.py [--minigames all|01,02,...] [--chars 4,0,1,2] [--costumes 0,-1,-1,-1] [--cpu 1,1,1,1]
                     [--level 1] [--board N --turns N] [--per-game SECS=240] [--out DIR] [--copy DIR] [--refresh]
                     [--shot-delay SECS=4]  (a flagged moment's screenshot is taken this long after the flag)
                     [--speed K=1]  (fast-forward: the game's clock runs K times faster, see test_log.c speed_install)

- Runs in its own portable test copy of the game (default D:\\Projects\\mp3-test\\copy0; made on first use or with
  --refresh, like np_testcopy.py), with exactly these mods on: unlock_all (installed), costume_swap, test_log and
  quick_start_test (from the repo's build folders). The real install is only read, never changed.
- Writes config.txt for mp3_test_log.dll (chars, computer players, costumes: -1 = none, 0 = Toad; minigame numbers
  = overlay numbers 0x01-0x46, 'all' leaves out 0x41 and 0x46, which can't start from the rules screen).
- Starts the game, follows its event log (events.jsonl) as it is written and checks it (testcheck.py). The window is
  grabbed a few times a second but only saved when the checker flags something. A minigame that makes no progress
  for --per-game seconds is 'stuck'; a game that closes without finishing is a 'crash'. Either way the runner starts
  the game again with the rest of the list.
- Output (game screenshots and logs: never git): D:\\Projects\\mp3-crashes\\test-<time>\\ report.html, run-NN\\
  (config.txt, events.jsonl, game.log), shots\\.
"""
import json, os, shutil, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import watch
import testcheck
from np_testcopy import PROGRAM, SETTINGS, SETTING_DIRS, GAME_DIR, APPDATA, copy_any

EXE = 'MarioParty3Recompiled.exe'
MODS = [  # (source file, mod id or None for a DLL)
    (os.path.join(APPDATA, 'mods', 'mp3_unlock_all.nrm'), 'mp3_unlock_all'),
    (os.path.join(REPO, 'mods', 'costume_swap', 'build', 'mp3_costume_swap.nrm'), 'mp3_costume_swap'),
    (os.path.join(REPO, 'mods', 'test_log', 'build', 'mp3_test_log.nrm'), 'mp3_test_log'),
    (os.path.join(REPO, 'mods', 'test_log', 'build', 'mp3_test_log.dll'), None),
    (os.path.join(REPO, 'mods', 'quick_start', 'build', 'mp3_quick_start_test.nrm'), 'mp3_quick_start_test'),
]
SHOT_DELAY = float(sys.argv[sys.argv.index('--shot-delay') + 1]) if '--shot-delay' in sys.argv else 4.0
SPEED = float(sys.argv[sys.argv.index('--speed') + 1]) if '--speed' in sys.argv else 1.0
MAX_LIST = 64  # minigames per launch (test_log.c TlogConfig: words 2-65)
ALL_MINIGAMES = [n for n in range(0x01, 0x47) if n not in (0x41, 0x46)]


def arg(name, default=None):
    a = sys.argv
    return a[a.index(name) + 1] if name in a else default


def ints(s):
    return [int(x, 16) if x.strip().lower().startswith('0x') else int(x) for x in s.split(',') if x.strip()]


def prepare_copy(dest, refresh):
    """A portable test copy with only the test mods (made once; mods refreshed every run)."""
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
    for src, mid in MODS:
        shutil.copy2(src, md)
        if mid:
            ids.append(mid)
    json.dump({'enabled_mods': ids, 'latest_game_mode': '', 'mod_order': ids},
              open(os.path.join(dest, 'mods.json'), 'w'), indent=4)
    # Light graphics: original resolution and frame rate, no anti-aliasing (less GPU work per frame, so fast runs
    # keep up). Only the test copy's settings; the real install's are never touched.
    gp = os.path.join(dest, 'graphics.json')
    g = json.load(open(gp)) if os.path.exists(gp) else {}
    g.update({'res_option': 'Original', 'msaa_option': 'None', 'rr_option': 'Original'})
    json.dump(g, open(gp, 'w'), indent=4)


def write_config(run_dir, mgs, opts):
    lines = ['# written by tools/testrun.py',
             'minigames=' + ','.join('0x%02x' % m for m in mgs),
             'chars=' + opts['chars'], 'cpu=' + opts['cpu'], 'level=' + opts['level'],
             'costumes=' + opts['costumes'], 'board=' + opts['board'], 'turns=' + opts['turns'], 'flags=1']
    open(os.path.join(run_dir, 'config.txt'), 'w').write('\n'.join(lines) + '\n')


def run_once(copy, run_dir, shots, mgs, opts, checker, per_game, say):
    """One launch of the game. Returns the minigames still to play (after a crash or a stuck one), or []."""
    os.makedirs(run_dir, exist_ok=True)
    later, mgs = mgs[MAX_LIST:], mgs[:MAX_LIST]  # config.txt holds 64 minigames: the rest go in the next launch
    write_config(run_dir, mgs, opts)
    ev_path = os.path.join(run_dir, 'events.jsonl')
    open(ev_path, 'w').close()
    env = dict(os.environ, MP3TEST_DIR=os.path.abspath(run_dir), MP3TEST_SPEED=str(SPEED))
    gamelog = open(os.path.join(run_dir, 'game.log'), 'w')
    proc = subprocess.Popen([os.path.join(copy, EXE), '--boot', '--window', '640x480'], cwd=copy, stdout=gamelog,
                            stderr=subprocess.STDOUT, env=env)
    t0 = last_progress = time.time()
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
                if ev.get('ev') == 'running' and 0x01 <= ev.get('ovl', 0) <= 0x46:
                    started.append(ev.get('mg') or ev['ovl'])  # list numbers = minigame index (testcheck)
                    last_progress = time.time()
                    say('  %5.0fs  minigame %02X %s' % (time.time() - t0, started[-1], testcheck.mg_name(started[-1])))
                elif ev.get('ev') == 'running':
                    last_progress = time.time()
                for f in checker.feed(ev):
                    say('  %5.0fs  FLAG %s: %s' % (time.time() - t0, f['rule'], f['msg']))
                    pending.append((time.time() + SHOT_DELAY / max(SPEED, 1), f))  # files load before they're drawn
            if not alive and not chunk:
                break
            if hwnd is None and alive:
                hwnd = watch.find_window(proc.pid)
            if hwnd and alive:
                g = watch.grab(hwnd)
                frame = g if g else frame
                while pending and pending[0][0] <= time.time():
                    _, f = pending.pop(0)
                    g = watch.grab(hwnd, half=False)
                    if g:
                        name = 'shot-%03d.png' % len(os.listdir(shots))
                        watch.png(os.path.join(shots, name), *g)
                        f['shot'] = 'shots/' + name
            if alive and time.time() - last_progress > per_game:
                f = checker.crash('stuck: no progress for %d s' % per_game)
                if f and frame:
                    name = 'shot-%03d.png' % len(os.listdir(shots))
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
    if checker.done:
        return later
    if code != 0 or not checker.done:
        if checker.cur['status'] != 'crash':
            checker.crash('game closed without finishing (exit code %#x)' % (code & 0xFFFFFFFF))
            say('  crash: exit code %#x' % (code & 0xFFFFFFFF))
    # Start again after the minigame that was running (or the first not started).
    done_set = set(started)
    rest = [m for m in mgs if m not in done_set]
    return rest + later


def main():
    opts = {'chars': arg('--chars', '4,0,1,2'), 'cpu': arg('--cpu', '1,1,1,1'), 'level': arg('--level', '1'),
            'costumes': arg('--costumes', '0,-1,-1,-1'), 'board': arg('--board', '0'), 'turns': arg('--turns', '20')}
    m = arg('--minigames', 'all')
    mgs = ALL_MINIGAMES if m == 'all' else ([] if m == 'board' else ints(m) if 'x' in m else [int(x, 16) for x in m.split(',')])
    per_game = float(arg('--per-game', '240')) / max(SPEED, 1)  # game seconds -> real seconds
    copy = arg('--copy', r'D:\Projects\mp3-test\copy0')
    out = arg('--out', os.path.join(r'D:\Projects\mp3-crashes', 'test-' + time.strftime('%Y%m%d-%H%M%S')))
    shots = os.path.join(out, 'shots')
    os.makedirs(shots, exist_ok=True)
    log = open(os.path.join(out, 'runner.txt'), 'w')

    def say(*a):
        s = ' '.join(str(x) for x in a)
        print(s, flush=True)
        log.write(s + '\n')
        log.flush()

    prepare_copy(copy, '--refresh' in sys.argv)
    say('test copy:', copy)
    say('minigames:', ' '.join('%02X' % x for x in mgs) or 'board')
    expect = [int(x) for x in opts['costumes'].split(',')]
    t0 = time.time()
    checkers, todo, k = [], list(mgs), 0
    while True:
        k += 1
        ch = testcheck.Checker(expect)
        checkers.append(('run %d' % k, ch))
        say('run %d: %s' % (k, ' '.join('%02X' % x for x in todo) or 'board'))
        rest = run_once(copy, os.path.join(out, 'run-%02d' % k), shots, todo, opts, ch, per_game, say)
        if not rest or rest == todo or k >= 60:  # finished, or no minigame got started this time
            break
        todo = rest
    info = 'chars %s, costumes %s, computer %s, %d minigame(s), %.1f min, %d launch(es), speed %g' % (
        opts['chars'], opts['costumes'], opts['cpu'], len(mgs), (time.time() - t0) / 60, k, SPEED)
    rep = os.path.join(out, 'report.html')
    testcheck.write_report(rep, checkers, info)
    say('report:', rep)


if __name__ == '__main__':
    main()
