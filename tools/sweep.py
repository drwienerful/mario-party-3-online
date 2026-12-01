"""Full check of one costume (part 8d): every minigame and one board game on each base, leak checks, one report.

python -I sweep.py --costume K [--minigames all|01,02,...] [--turns 20] [--speed 16] [--parallel 3]
                   [--no-minigames] [--no-boards] [--out DIR] [--refresh] [--report-only --out DIR]

K = the costume's number in gCostumes[] (costume.c; Toad = 0). Uses the mods as they are in the repo's build folders
(build costume_swap first). Runs tools/testrun.py with the costume worn on each of the three bases:

  base      seat  minigame players               board game (board, players, seed)
  Wario     P1    Wario*, Mario, Luigi, Peach    Chilly Waters (0), same players, seed 11
  Luigi     P2    Mario, Luigi*, Yoshi, DK       Woody Woods (3), same players, seed 22
  Waluigi   P4    Daisy, Wario, Peach, Waluigi*  Waluigi's Island (5), same players, seed 33

(* = the costume. P1 is the "one" in 1-vs-3 minigames, so the costume plays both sides; the Waluigi game has the real
Wario playing too.) All computer players, muted test copies, fast-forwarded.

1. Minigames: one testrun per base, all minigames, --parallel copies at once, pictures 8 and 20 seconds in.
2. Boards: the three board games at the same time (copy0-2).

Leak checks (testcheck.py, the same rules for every costume): the base's model or per-character files loading,
the base's voice clips playing, the base's name in on-screen text, a costume asked for that nobody wears, crashes,
stuck or frozen games. Things the log can't see (faces drawn on pictures, sizes, how animations look) are in the
key-moment pictures. Every run keeps its own report; this one puts them together:
D:\\Projects\\mp3-crashes\\sweep-<costume>-<time>\\report.html (ROM-made pictures: never git).

Rough time at --speed 16 with 3 copies: minigames ~6-8 min per base, boards ~12 min: about 35 min in all.
"""
import html, json, os, re, subprocess, sys, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import testcheck

BASES = [  # name, chars, costume seat, board, seed
    ('Wario', '4,0,1,2', 0, 0, 11),
    ('Luigi', '0,1,3,5', 1, 3, 22),
    ('Waluigi', '7,4,2,6', 3, 5, 33),
]
COPIES = r'D:\Projects\mp3-test'


def arg(name, default=None):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


def costumes_for(k, seat):
    c = ['-1'] * 4
    c[seat] = str(k)
    return ','.join(c)


def run(cmd, tag, say):
    """One testrun.py; its lines printed with a tag. Returns the exit code."""
    p = subprocess.Popen([sys.executable, '-I', os.path.join(HERE, 'testrun.py')] + cmd, stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, text=True, errors='replace')
    for line in p.stdout:
        line = line.rstrip()
        bare = line.split('] ', 1)[-1].strip()  # '[c0] run 1: ...' with --parallel
        if 'FLAG' in line or 'done in' in line or 'crash' in line or 'stuck' in line or bare.startswith('run '):
            say('[%s] %s' % (tag, line.strip()))
    return p.wait()


def load(folder, label):
    """A finished testrun's results.json as (label, checker-like, planned list) with picture paths from here."""
    p = os.path.join(folder, 'results.json')
    if not os.path.exists(p):
        return None
    r = json.load(open(p))
    sub = os.path.basename(folder)
    runs = []
    started = set()
    for run_ in r['runs']:
        for s in run_['scen']:
            started.add(s['key'])
            # Runs made before testcheck knew the silent placeholder: drop its voice key moments.
            s['flags'] = [f for f in s['flags'] if not (f['rule'] == 'voice' and
                          str(f['event'].get('sample', '')).lower() == hex(testcheck.SILENT_SAMPLE))]
            for f in s['flags']:
                f['shot'] = f['shot'] and sub + '/' + f['shot']
                f['shots'] = [sub + '/' + x for x in f.get('shots') or []]

        class C:
            scen = run_['scen']
        runs.append(('%s, %s' % (label, run_['label']), C))
    # Minigames asked for that never started: 'not run' under this run's label (write_report can't tell bases apart).
    skipped = {int(k, 16): v for k, v in r.get('skipped', {}).items()}
    missing = []
    for m in r.get('planned') or []:
        if 'mg%02x' % m not in started:
            why = skipped.get(m)
            missing.append({'key': 'mg%02x' % m, 'title': '%02X %s' % (m, testcheck.mg_name(m)),
                            'status': 'skipped' if why else 'notrun', 'why': why, 'flags': [], 'players': None})
    if missing:
        class M:
            scen = missing
        runs.append((label, M))
    return r, runs


def main():
    k = int(arg('--costume', '0'))
    speed = arg('--speed', '16')
    lanes = arg('--parallel', '3')
    mgs = arg('--minigames', 'all')
    turns = arg('--turns', '20')
    out = arg('--out', os.path.join(r'D:\Projects\mp3-crashes', 'sweep-%d-%s' % (k, time.strftime('%Y%m%d-%H%M%S'))))
    os.makedirs(out, exist_ok=True)
    log = open(os.path.join(out, 'sweep.txt'), 'w')
    lock = threading.Lock()

    def say(*a):
        s = ' '.join(str(x) for x in a)
        with lock:
            print(s, flush=True)
            log.write(s + '\n')
            log.flush()

    refresh = ['--refresh'] if '--refresh' in sys.argv else []
    t0 = time.time()
    parts = []  # (folder, label)
    report_only = '--report-only' in sys.argv  # rebuild report.html from the run folders already in --out
    if report_only:
        for name, *_ in BASES:
            for kind, what in (('mg', 'minigames'), ('board', 'board game')):
                folder = os.path.join(out, '%s-%s' % (kind, name.lower()))
                if os.path.isdir(folder):
                    parts.append((folder, "%s's seat, %s" % (name, what)))
    if '--no-minigames' not in sys.argv and not report_only:
        for name, chars, seat, board, seed in BASES:
            folder = os.path.join(out, 'mg-' + name.lower())
            say('minigames on %s\'s seat (P%d): %s' % (name, seat + 1, mgs))
            run(['--minigames', mgs, '--chars', chars, '--costumes', costumes_for(k, seat), '--speed', speed,
                 '--parallel', lanes, '--copy', os.path.join(COPIES, 'copy0'), '--mg-shots', '8,20',
                 '--out', folder] + refresh, name, say)
            refresh = []
            parts.append((folder, "%s's seat, minigames" % name))
    if '--no-boards' not in sys.argv and not report_only:
        say('board games (%s turns), all three at once' % turns)
        threads = []
        for i, (name, chars, seat, board, seed) in enumerate(BASES):
            folder = os.path.join(out, 'board-' + name.lower())
            cmd = ['--minigames', 'board', '--board', str(board), '--turns', turns, '--chars', chars,
                   '--costumes', costumes_for(k, seat), '--seed', str(seed), '--speed', speed, '--mg-shots', '8,20',
                   '--copy', os.path.join(COPIES, 'copy%d' % i), '--out', folder] + refresh
            threads.append(threading.Thread(target=run, args=(cmd, name + ' board', say)))
            parts.append((folder, "%s's seat, board game" % name))
        for t in threads:
            t.start()
            time.sleep(2.0)
        for t in threads:
            t.join()

    # One report: the per-run results merged, plus a table with each run's own report.
    checkers, rows, cname = [], [], None
    for folder, label in parts:
        got = load(folder, label)
        if not got:
            rows.append((label, folder, None))
            say('no results from', folder)
            continue
        r, runs = got
        checkers += runs
        counts = {}
        for _, c in runs:
            for s in c.scen:
                if s['key'] == 'boot' and not s['flags']:
                    continue
                counts[s['status']] = counts.get(s['status'], 0) + 1
                for p in s.get('players') or []:
                    if p.get('costume', -1) == k and p.get('costume_name'):
                        cname = p['costume_name']
        rows.append((label, folder, counts))
    rep = os.path.join(out, 'report.html')
    mins = '' if report_only else ', %.0f min' % ((time.time() - t0) / 60)
    info = ('costume %d%s, speed %s%s. Each base: the costume in that seat for all minigames and one %s-turn '
            'board game.' % (k, ' (%s)' % cname if cname else '', speed, mins, turns))
    testcheck.write_report(rep, checkers, info)
    # The overview table goes right under the title.
    table = ['<h2>Runs</h2><table style="border-collapse:collapse"><tr>'
             + ''.join('<th style="text-align:left;padding:4px 10px">%s</th>' % h for h in
                       ('Run', 'passed', 'flagged', 'crashed / stuck', 'not run', 'known', 'own report'))
             + '</tr>']
    for label, folder, c in rows:
        sub = os.path.basename(folder)
        if c is None:
            table.append('<tr><td style="padding:4px 10px">%s</td><td colspan=6 class="bad">no results (the run '
                         'failed to start or finish)</td></tr>' % html.escape(label))
            continue
        table.append('<tr>%s<td style="padding:4px 10px"><a href="%s/report.html">open</a></td></tr>' % (
            ''.join('<td style="padding:4px 10px">%s</td>' % x for x in (
                html.escape(label), c.get('pass', 0), c.get('flagged', 0), c.get('crash', 0), c.get('notrun', 0),
                c.get('known', 0))), sub))
    table.append('</table><div class="mute">Leak checks on every run: base model/files, base voice, base name on '
                 'screen, costume missing, crash/stuck/frozen. Faces, sizes and animations: look at the key-moment '
                 'pictures.</div>')
    page = open(rep, encoding='utf-8').read()
    page = page.replace('<title>Test run report</title>', '<title>Costume sweep</title>', 1)
    page = page.replace('<h1>Test run report</h1>', '<h1>Costume sweep: %s</h1>' % html.escape(cname or 'costume %d' % k), 1)
    # write_report shows the first run's players; each run has its own (in its own report and the table above).
    page = re.sub(r'<div>P1 [^<]*</div>\n', '', page, count=1)
    i = page.find('<h2>')
    page = page[:i] + '\n'.join(table) + '\n' + page[i:] if i >= 0 else page + '\n'.join(table)
    open(rep, 'w', encoding='utf-8').write(page)
    say('done in %.0f min' % ((time.time() - t0) / 60))
    say('report:', rep)


if __name__ == '__main__':
    main()
