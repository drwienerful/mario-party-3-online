"""Checks a test run's event log (mods/test_log's events.jsonl) and writes the HTML report.

python -I testcheck.py RUN_DIR [RUN_DIR...] [--out REPORT_DIR]   (re-check finished runs; tools/testrun.py does this live)

Rules ("the base character leaked" = something of the character Toad borrows shows while Toad wears that slot):
  base-model   the base's own model (its folder's files 0xA0-0xA2) loaded
  base-file    a per-character file of the base outside its folder that costume_swap swaps for a stand-in
  known-issue  a per-character minigame model with no Toad version yet (CLAUDE.md Milestone 4 step 1): reported,
               not counted as a failure
  base-voice   a sound whose sample is one of the base's voice clips
  base-name    the base's name in text shown on screen
  no-costume   a costume was asked for but no slot wears it
  crash        the game closed without finishing; stuck = no progress for too long (testrun.py)
Pictures costume_swap redraws as they load (board panel, portraits, banners, rules-screen stars, Chance Time faces)
load as the base's file and are not flagged. Only folder/file and sound numbers here, nothing from the ROM.
"""
import html, json, os, re, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
try:
    from memwatch import ovl_names
    OVL = ovl_names()
except Exception:
    OVL = []

CHR = ['Mario', 'Luigi', 'Peach', 'Yoshi', 'Wario', 'DK', 'Waluigi', 'Daisy']
FOLDER = {0: 0x02, 1: 0x03, 2: 0x07, 3: 0x04, 4: 0x05, 5: 0x06, 6: 0x08, 7: 0x09}
BASES = (4, 1, 6)  # Wario, Luigi, Waluigi: the slots a costume can borrow (gBases order)


def _f(d, f):
    return '%02x:%03x' % (d, f)


# Per base: files that must never load while it is costumed (costume_swap points them at a stand-in).
SWAPPED = {b: set() for b in BASES}
for d, files in [(0x13, (0x0B7, 0x0B4, 0x0B9)), (0x13, (0x0CB, 0x0C8, 0x0CD)), (0x32, (0x008, 0x005, 0x00A)),
                 (0x32, (0x010, 0x00D, 0x012)), (0x5E, (0x019, 0x016, 0x01B)), (0x00, (0x06E, 0x06B, 0x070)),
                 (0x21, (0x014, 0x011, 0x016))]:
    for b, f in zip(BASES, files):
        SWAPPED[b].add(_f(d, f))
# Per-character minigame models with no Toad version yet (known issues, the user's call).
KNOWN = {b: {} for b in BASES}
for d, files, what in [(0x22, (0x010, 0x00D, 0x012), "Hand, Line and Sinker fish"),
                       (0x25, (0x008, 0x005, 0x00A), "Boulder Ball ball"),
                       (0x38, (0x010, 0x00D, 0x012), "Aces High plane"),
                       (0x44, (0x00D, 0x00A, 0x00F), "boat (Dizzy Dinghies / Water Whirled)"),
                       (0x4D, (0x005, 0x002, 0x00C), "Rockin' Raceway horse rider")]:
    for b, f in zip(BASES, files):
        KNOWN[b][_f(d, f)] = what
# The base's voice clips (sample numbers, CLAUDE.md Milestone 5 step 1).
VOICE = {4: set(range(0x101, 0x108)) | {0x128, 0x12E}, 1: set(range(0xEB, 0xF2)) | {0x126, 0x12C},
         6: set(range(0x108, 0x10F)) | {0x129, 0x12F}}
# Text that may mention a base by name without being about the player (board names etc.).
NAME_OK = [r"Waluigi'?s Island"]


def mg_name(n):
    return OVL[n].replace('_', ' ').title() if 0 < n < len(OVL) else 'overlay %#x' % n


class Checker:
    """Feed events in order; collects scenarios (one per minigame, or 'board') and their flags."""

    def __init__(self, expect_costumes=None):
        self.expect = [c for c in (expect_costumes or []) if c is not None and c >= 0]
        self.costumed = {}   # base chr -> costume name
        self.scen = []       # {'key', 'title', 'flags': [...], 'lines': [...], 'status'}
        self.cur = None
        self.seen = set()
        self.done = False
        self.players = None
        self.start('boot', 'Start-up (boot, before the first minigame)')

    def start(self, key, title):
        self.cur = {'key': key, 'title': title, 'flags': [], 'lines': [], 'status': 'pass', 'players': None}
        self.scen.append(self.cur)

    def flag(self, rule, msg, ev, severity='fail'):
        k = (self.cur['key'], rule, msg)
        if k in self.seen:
            for f in self.cur['flags']:
                if f['rule'] == rule and f['msg'] == msg:
                    f['count'] += 1
            return None
        self.seen.add(k)
        f = {'rule': rule, 'msg': msg, 'severity': severity, 'count': 1, 'event': ev,
             'context': list(self.cur['lines'][-6:]), 'shot': None}
        self.cur['flags'].append(f)
        if severity == 'fail' and self.cur['status'] != 'crash':
            self.cur['status'] = 'flagged'
        elif severity == 'known' and self.cur['status'] == 'pass':
            self.cur['status'] = 'known'
        return f

    def feed(self, ev):
        """Returns the new flags this event raised (for the runner's screenshots)."""
        new = []
        line = json.dumps(ev)
        e = ev.get('ev')
        if e == 'running':
            o = ev.get('ovl', 0)
            if 0x01 <= o <= 0x46:
                # Named by the minigame-table index (GwSystem +0x10), which is what the test lists use: it equals
                # the overlay up to 0x40, but index 0x42-0x45 (Game Guy's games) run overlays 0x41-0x44.
                m = ev.get('mg') or o
                self.start('mg%02x' % m, '%02X %s' % (m, mg_name(m)))
            elif 0x48 <= o <= 0x4D and self.cur['key'] != 'board':  # a board overlay
                self.start('board', 'Board')
        self.cur['lines'].append(line)
        if e == 'players':
            self.players = ev['p']
            self.costumed = {}
            for p in ev['p']:
                if p.get('costume', -1) >= 0:
                    self.costumed[p['chr']] = p.get('costume_name') or 'costume %d' % p['costume']
            if self.cur['players'] is None and self.cur['key'] != 'boot':
                self.cur['players'] = ev['p']
            if self.expect and not self.costumed and self.cur['key'] != 'boot':
                f = self.flag('no-costume', 'a costume was asked for but nobody wears it', ev)
                f and new.append(f)
        elif e == 'file' and 'file' in ev:
            fid = ev['file']
            for b, cname in self.costumed.items():
                d, n = (int(x, 16) for x in fid.split(':'))
                if d == FOLDER[b] and 0xA0 <= n <= 0xA2:
                    f = self.flag('base-model', "%s's model %s loaded while %s wears the slot" % (CHR[b], fid, cname), ev)
                elif b in SWAPPED and fid in SWAPPED[b]:
                    f = self.flag('base-file', "%s's file %s loaded (should be the stand-in)" % (CHR[b], fid), ev)
                elif b in KNOWN and fid in KNOWN[b]:
                    f = self.flag('known-issue', "%s's %s (%s): no %s version yet" % (CHR[b], KNOWN[b][fid], fid, cname),
                                  ev, 'known')
                else:
                    f = None
                f and new.append(f)
        elif e == 'sound' and 'sample' in ev:
            s = int(ev['sample'], 16)
            for b, cname in self.costumed.items():
                if s in VOICE.get(b, ()):
                    f = self.flag('base-voice', "%s's voice (sound %s, clip %s) while %s wears the slot"
                                  % (CHR[b], ev['se'], ev['sample'], cname), ev)
                    f and new.append(f)
        elif e == 'text' and ev.get('text'):
            t = ev['text']
            for pat in NAME_OK:
                t = re.sub(pat, '', t, flags=re.I)
            for b, cname in self.costumed.items():
                if re.search(r'\b%s\b' % CHR[b], t, re.I):
                    f = self.flag('base-name', '"%s" shown: %s' % (CHR[b], ev['text'][:120]), ev)
                    f and new.append(f)
        elif e == 'done':
            self.done = True
        return new

    def crash(self, why):
        self.cur['status'] = 'crash'
        f = self.flag('crash', why, {'ev': 'crash'})
        self.cur['status'] = 'crash'
        return f


def write_report(path, checkers, info):
    """checkers: list of (run label, Checker). Screenshots are paths relative to the report."""
    rows, counts = [], {'pass': 0, 'known': 0, 'flagged': 0, 'crash': 0}
    for label, ch in checkers:
        for s in ch.scen:
            if s['key'] == 'boot' and not s['flags']:
                continue
            counts[s['status']] = counts.get(s['status'], 0) + 1
            rows.append((label, s))
    css = """
:root{--bg:#fff;--fg:#1b1d22;--mute:#636a75;--line:#e2e5ea;--card:#f6f7f9;--pass:#1f8a4c;--known:#a26b00;--flag:#c4312b;--crash:#7d2bc4}
@media (prefers-color-scheme:dark){:root{--bg:#15171b;--fg:#e8eaee;--mute:#9aa1ab;--line:#2c3038;--card:#1d2026;--pass:#4cc17f;--known:#e0a530;--flag:#f0675f;--crash:#b77cf0}}
body{background:var(--bg);color:var(--fg);font:15px/1.45 system-ui,sans-serif;margin:0;padding:24px 16px;max-width:1100px;margin:auto}
h1{font-size:22px;margin:0 0 4px} .mute{color:var(--mute)} table{border-collapse:collapse;width:100%;margin-top:16px}
th,td{text-align:left;padding:8px;border-bottom:1px solid var(--line);vertical-align:top}
.chip{display:inline-block;padding:1px 8px;border-radius:10px;font-size:13px;font-weight:600;color:#fff}
.pass{background:var(--pass)}.known{background:var(--known)}.flagged{background:var(--flag)}.crash{background:var(--crash)}
.sum span{margin-right:14px} details{margin:6px 0;background:var(--card);border-radius:6px;padding:6px 10px}
pre{white-space:pre-wrap;font-size:12px;margin:6px 0;color:var(--mute)} img{max-width:320px;border-radius:4px;display:block;margin:6px 0}
"""
    out = ['<!doctype html><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">',
           '<title>Test run report</title><style>%s</style>' % css, '<h1>Test run report</h1>',
           '<div class="mute">%s</div>' % html.escape(info),
           '<p class="sum">' + ''.join('<span><span class="chip %s">%s</span> %d</span>' % (k, k, v)
                                       for k, v in counts.items()) + '</p>',
           '<table><tr><th>Scenario</th><th>Players</th><th>Result</th><th>Details</th></tr>']
    for label, s in rows:
        ps = ''
        if s['players']:
            ps = ', '.join(('%s%s' % (p.get('costume_name') + ' on ' if p.get('costume', -1) >= 0 and p.get('costume_name')
                                       else '', p['name'])) for p in s['players'])
        det = []
        for f in s['flags']:
            img = '<img src="%s">' % html.escape(f['shot']) if f.get('shot') else ''
            ctx = '\n'.join(f['context'][-4:] + [json.dumps(f['event'])])
            det.append('<details%s><summary>%s %s%s</summary>%s<pre>%s</pre></details>'
                       % (' open' if f['severity'] == 'fail' else '', html.escape(f['rule']), html.escape(f['msg']),
                          ' (x%d)' % f['count'] if f['count'] > 1 else '', img, html.escape(ctx)))
        out.append('<tr><td>%s<div class="mute">%s</div></td><td>%s</td><td><span class="chip %s">%s</span></td><td>%s</td></tr>'
                   % (html.escape(s['title']), html.escape(label), html.escape(ps), s['status'], s['status'],
                      ''.join(det) or '<span class="mute">nothing flagged</span>'))
    out.append('</table>')
    open(path, 'w', encoding='utf-8').write('\n'.join(out))


def check_file(path, expect=None):
    ch = Checker(expect)
    for line in open(path, encoding='utf-8', errors='replace'):
        try:
            ch.feed(json.loads(line))
        except ValueError:
            pass
    return ch


if __name__ == '__main__':
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    out = sys.argv[sys.argv.index('--out') + 1] if '--out' in sys.argv else args[0]
    chs = [(os.path.basename(a), check_file(os.path.join(a, 'events.jsonl'))) for a in args]
    write_report(os.path.join(out, 'report.html'), chs, 're-checked from ' + ', '.join(args))
    print('report:', os.path.join(out, 'report.html'))
