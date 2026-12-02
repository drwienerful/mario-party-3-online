"""Checks a test run's event log (mods/test_log's events.jsonl) and writes the HTML report.

python -I testcheck.py RUN_DIR [RUN_DIR...] [--out REPORT_DIR]   (re-check finished runs; tools/testrun.py does this live)

Rules ("the base character leaked" = something of the base character shows while a costume wears its slot):
  base-model   the base's own model (its folder's files 0xA0-0xA2) loaded
  base-file    a per-character file of the base outside its folder that costume_swap swaps for a stand-in
  known-issue  a per-character minigame model with no costume version yet (CLAUDE.md Milestone 4 step 1): reported,
               not counted as a failure
  base-voice   a sound whose sample is one of the base's voice clips
  base-name    the base's name in text shown on screen
  no-costume   a costume was asked for but no slot wears it
  crash        the game closed without finishing; stuck = no progress for too long (testrun.py)
Key moments (screenshots only, never a failure; the report's "Key moments" section):
  voice        a costumed seat's voice line played one of the costume's own clips (which line, which clip)
  screen       a special board screen started (Chance Time, the Genie lamp, Last 5 Turns, Koopa's event), or with
               testrun --mg-shots any minigame (pictures a few seconds in)
  event        a board event's text (Boo, Game Guy, the Koopa Bank, Bowser) or an item's name was shown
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
# Per-character minigame models costume_swap rebuilds with the costume's parts (0.17.0, graft.c): their loading is a
# key moment (pictures a few seconds later, to see the rebuilt model), not a fault.
KNOWN = {b: {} for b in BASES}
for d, files, what in [(0x22, (0x010, 0x00D, 0x012), "Hand, Line and Sinker fish"),
                       (0x25, (0x008, 0x005, 0x00A), "Boulder Ball ball"),
                       (0x38, (0x010, 0x00D, 0x012), "Aces High plane"),
                       (0x44, (0x00D, 0x00A, 0x00F), "Water Whirled boat"),
                       (0x4D, (0x005, 0x002, 0x00C), "Rockin' Raceway horse rider")]:
    for b, f in zip(BASES, files):
        KNOWN[b][_f(d, f)] = what
# Minigames with a known costume problem the file log can't show (list number -> what), reported as known issues.
KNOWN_MG = {}  # 0x47 Dizzy Dinghies (rider + HUD face) fixed in costume_swap 0.16.0
# The base's voice clips (sample numbers, CLAUDE.md Milestone 5 step 1).
VOICE = {4: set(range(0x101, 0x108)) | {0x128, 0x12E}, 1: set(range(0xEB, 0xF2)) | {0x126, 0x12C},
         6: set(range(0x108, 0x10F)) | {0x129, 0x12F}}
# Key moments. Names of costumes' own voice clips the user named (sample -> name; others show as 'clip 0x...'), and
# the voice lines that play them (CLAUDE.md Milestone 5 step 1).
COSTUME_CLIPS = {0x115: 'Yeah!', 0x116: 'Ya ho!', 0x117: 'Wowowowo!', 0x118: 'Okay!', 0x11D: 'Koopa Kid growl'}
# costume_swap's VOICE_SILENT points a line at sound 0x1F, whose sample 0x147 is all zeros (checked 2026-12-01):
# silence as set, not a voice clip, so no key moment.
SILENT_SAMPLE = 0x147
VOICE_LINES = {0x274: 'dice hit', 0x27D: 'dice hit (2)', 0x28F: 'win cheer', 0x286: '"A...Jump" / action',
               0x26B: 'Chance Time reaction', 0x2AB: 'hit reaction', 0x262: 'Genie ride line 1',
               0x2B4: 'line 0x2B4', 0x2BD: 'Genie ride line 2', 0x2C6: 'story line 0x2C6', 0x1F: 'minigame shout',
               0x28: 'minigame grunt'}
# Screens worth pictures (overlay -> name, delays in game seconds after it starts).
KEY_SCREENS = {0x6A: ('Chance Time', (4, 8, 12, 16, 20)), 0x52: ('Genie / Magic Lamp', (3, 7)),
               0x51: ('Last 5 Turns event', (4, 10)), 0x50: ("Koopa's event", (4, 10))}
ITEMS = ['Mushroom', 'Skeleton Key', 'Poison Mushroom', 'Reverse Mushroom', 'Cellular Shopper', 'Warp Block',
         'Plunder Chest', 'Bowser Phone', 'Duel Glove', 'Lucky Lamp', 'Golden Mushroom', 'Boo Bell', 'Boo Repellent',
         'Bowser Suit', 'Magic Lamp', 'Koopa Kard', 'Barter Box', 'Lucky Charm', 'Wacky Watch']
# Board event words in text (checked after the item names are taken out, so "Boo Bell" isn't Boo).
EVENT_WORDS = [('Boo', r'\bBoo\b'), ('Game Guy', r'Game\s*Guy'), ('Koopa Bank', r'\bBank\b'),
               ('Bowser', r'\bBowser\b'), ('Star (Toad / Baby Bowser)', r'\bstar\b.*\bcoins\b')]
KEY_TEXT_DELAY = 1.0
KEY_VOICE_DELAY = 0.3


def voice_line(se):
    """(line block, chr) for a sound number inside a per-character voice block, or (None, None)."""
    for b in VOICE_LINES:
        if b + 1 <= se <= b + 8:
            return b, se - b - 1
    return None, None


# Text that may mention a base by name without being about the player (board names etc.).
NAME_OK = [r"Waluigi'?s Island", r"Waluigi'?s\s+Big\s+Blast", r"color is\s+Wario"]  # a board and its event; MPIQ's quiz question (sentences stay as written)


def mg_ovl(n):
    """The overlay a minigame-list number runs. The game's list (GwSystem +0x10, D_800A6D44_main) has an entry for
    Chance Time at 0x41 (no overlay of its own), so from 0x42 on the list number is the overlay + 1: 0x42 Stardust
    Battle (overlay 0x41), 0x43-0x46 Game Guy's four games, 0x47 Dizzy Dinghies (overlay 0x46). Seen 2026-11-30: the
    board picked 0x46 and Game Guy's Sweet Surprise (overlay 0x45) ran."""
    return n if n <= 0x40 else None if n == 0x41 else n - 1


def mg_name(n):
    if n == 0x41:
        return 'Chance Time (list entry, not a minigame)'
    o = mg_ovl(n)
    return OVL[o].replace('_', ' ').title() if o and 0 < o < len(OVL) else 'minigame %#x' % n


class Checker:
    """Feed events in order; collects scenarios (one per minigame, or 'board') and their flags."""

    mg_shots = ()  # testrun --mg-shots: pictures of every minigame this many game seconds after it starts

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

    def flag(self, rule, msg, ev, severity='fail', delays=None):
        k = (self.cur['key'], rule, msg)
        if k in self.seen:
            for f in self.cur['flags']:
                if f['rule'] == rule and f['msg'] == msg:
                    f['count'] += 1
            return None
        self.seen.add(k)
        f = {'rule': rule, 'msg': msg, 'severity': severity, 'count': 1, 'event': ev,
             'context': list(self.cur['lines'][-6:]), 'shot': None, 'shots': [], 'delays': delays}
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
                # the overlay up to 0x40; from 0x42 on it is the overlay + 1 (mg_ovl).
                m = ev.get('mg') or o
                self.start('mg%02x' % m, '%02X %s' % (m, mg_name(m)))
                if m in KNOWN_MG:
                    self.pending_known = KNOWN_MG[m]
                if self.mg_shots:
                    f = self.flag('screen', 'in the minigame', ev, 'key', self.mg_shots)
                    f and new.append(f)
            elif 0x48 <= o <= 0x4D and self.cur['key'] != 'board':  # a board overlay
                self.start('board', 'Board')
        self.cur['lines'].append(line)
        if e == 'running' and ev.get('ovl') in KEY_SCREENS:
            name, delays = KEY_SCREENS[ev['ovl']]
            f = self.flag('screen', name, ev, 'key', delays)
            f and new.append(f)
        if e == 'players' and getattr(self, 'pending_known', None):
            if any(p.get('costume', -1) >= 0 for p in ev['p']):
                f = self.flag('known-issue', self.pending_known, ev, 'known')
                f and new.append(f)
            self.pending_known = None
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
                    f = self.flag('grafted', "%s's %s (%s) loaded: rebuilt with %s's parts" % (CHR[b], KNOWN[b][fid], fid,
                                  cname), ev, 'key', (3, 8, 15))
                else:
                    f = None
                f and new.append(f)
        elif e == 'sound' and 'sample' in ev:
            s = int(ev['sample'], 16)
            blk, c = voice_line(int(ev['se'], 16) if isinstance(ev.get('se'), str) else ev.get('se', 0))
            if blk is not None and c in self.costumed and s not in VOICE.get(c, ()) and s != SILENT_SAMPLE:
                # Any costume: a voice line in a costumed seat that didn't play the base's clip played the costume's.
                clip = COSTUME_CLIPS.get(s)
                f = self.flag('voice', "%s's %s played %s in %s's seat" % (
                    self.costumed[c], VOICE_LINES[blk], '%s (clip %#x)' % (clip, s) if clip else 'clip %#x' % s,
                    CHR[c]), ev, 'key', (KEY_VOICE_DELAY,))
                f and new.append(f)
            for b, cname in self.costumed.items():
                if s in VOICE.get(b, ()):
                    f = self.flag('base-voice', "%s's voice (sound %s, clip %s) while %s wears the slot"
                                  % (CHR[b], ev['se'], ev['sample'], cname), ev)
                    f and new.append(f)
        elif e == 'text' and ev.get('text'):
            t = ev['text']
            rest = t if self.cur['key'] == 'board' else ''  # board events only (rules screens name Boo, Bowser...)
            for it in sorted(ITEMS, key=len, reverse=True):
                if re.search(re.escape(it), rest, re.I):
                    rest = re.sub(re.escape(it), ' ', rest, flags=re.I)
                    f = self.flag('event', 'item: ' + it, ev, 'key', (KEY_TEXT_DELAY,))
                    f and new.append(f)
            for name, pat in EVENT_WORDS:
                if re.search(pat, rest, re.I | re.S):
                    f = self.flag('event', name, ev, 'key', (KEY_TEXT_DELAY,))
                    f and new.append(f)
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


def chr_name(c):
    return CHR[c] if isinstance(c, int) and 0 <= c < len(CHR) else 'chr %s' % c


def describe(ev):
    """One log event as a short readable line (for the report)."""
    e = ev.get('ev', '?')
    head = 'frame %6s  ' % ev.get('f', '')
    if e == 'file':
        extra = ''
        if 'chr' in ev:
            extra = '  (%s %s)' % (chr_name(ev['chr']), ev.get('kind', ''))
        return head + 'file %s loaded%s' % (ev.get('file', '?'), extra)
    if e == 'sound':
        return head + 'sound %s plays sample %s' % (ev.get('se'), ev.get('sample'))
    if e == 'charfx':
        return head + 'character sound %s for %s' % (ev.get('se'), chr_name(ev.get('chr')))
    if e == 'text':
        return head + 'text in window %s: "%s"' % (ev.get('win'), ev.get('text', '')[:100].replace('\n', ' / '))
    if e == 'running':
        mg = ''
        if 0 < ev.get('ovl', 0) <= 0x46 and ev.get('mg'):
            mg = ' (minigame %02X %s)' % (ev['mg'], mg_name(ev['mg']))
        return head + 'screen %02X running%s' % (ev.get('ovl', 0), mg)
    if e in ('ovl_call', 'ovl_goto'):
        return head + '%s screen %02X' % ('call' if e == 'ovl_call' else 'go to', ev.get('ovl', 0))
    if e == 'ovl_return':
        return head + 'return from screen'
    if e == 'players':
        return head + 'players: ' + players_text(ev.get('p', []))
    if e == 'crash':
        return 'the game closed or stopped here'
    return head + json.dumps({k: v for k, v in ev.items() if k not in ('f', 't')})


def players_text(ps):
    out = []
    for i, p in enumerate(ps or []):
        who = p.get('name', '?')
        if p.get('costume', -1) >= 0:
            who = "%s in %s's seat" % (p.get('costume_name') or 'costume %d' % p['costume'], who)
        out.append('P%d %s%s' % (i + 1, who, ' (computer)' if p.get('cpu') else ''))
    return ', '.join(out)


REPORT_CSS = """
:root{--bg:#fff;--fg:#1b1d22;--mute:#636a75;--line:#e2e5ea;--card:#f6f7f9;--pass:#1f8a4c;--known:#a26b00;
--flag:#c4312b;--crash:#7d2bc4;--notrun:#5b6472}
@media (prefers-color-scheme:dark){:root{--bg:#15171b;--fg:#e8eaee;--mute:#9aa1ab;--line:#2c3038;--card:#1d2026;
--pass:#4cc17f;--known:#e0a530;--flag:#f0675f;--crash:#b77cf0;--notrun:#9aa1ab}}
*{box-sizing:border-box}
body{background:var(--bg);color:var(--fg);font:15px/1.45 system-ui,sans-serif;margin:0 auto;padding:24px 16px;
max-width:1100px}
h1{font-size:22px;margin:0 0 6px}h2{font-size:17px;margin:28px 0 10px}.mute{color:var(--mute)}
.verdict{font-size:18px;font-weight:600;margin:14px 0 6px}.ok{color:var(--pass)}.bad{color:var(--flag)}
.chip{display:inline-block;padding:1px 8px;border-radius:10px;font-size:13px;font-weight:600;color:#fff;
white-space:nowrap}
.pass{background:var(--pass)}.known{background:var(--known)}.flagged{background:var(--flag)}
.crash{background:var(--crash)}.notrun,.skipped{background:var(--notrun)}
.sum{display:flex;flex-wrap:wrap;gap:6px 16px;margin:8px 0}
.card{background:var(--card);border-radius:8px;padding:12px 14px;margin:10px 0;border-left:4px solid var(--line)}
.card.flagged{border-left-color:var(--flag)}.card.crash{border-left-color:var(--crash)}
.card.notrun,.card.skipped{border-left-color:var(--notrun)}.card.known{border-left-color:var(--known)}
.card h3{font-size:16px;margin:0 0 6px;display:flex;gap:8px;align-items:center;flex-wrap:wrap}
.card h3 small{font-weight:400;font-size:13px;color:var(--mute)}
.flag{margin:10px 0 0}.flag b{font-weight:600}
.shot{display:block;max-width:100%;width:560px;border-radius:6px;margin:8px 0}.thumb{width:240px}
pre{white-space:pre-wrap;word-break:break-word;font-size:12px;margin:6px 0 0;color:var(--mute)}
.passed{display:flex;flex-wrap:wrap;gap:6px}.shots{display:flex;flex-wrap:wrap;gap:8px}.shots .shot{margin:4px 0}
.passed span{background:var(--card);border-radius:6px;padding:3px 8px;font-size:13px}
details summary{cursor:pointer}a{color:inherit}
"""
STATUS_NAMES = {'crash': 'crashed or stuck', 'flagged': 'flagged', 'notrun': 'not run', 'known': 'known issue only',
                'pass': 'passed', 'skipped': "can't test here"}


def _key_card(label, s, f):
    shots = f.get('shots') or ([f['shot']] if f.get('shot') else [])
    imgs = ''.join('<a href="%s"><img class="shot thumb" src="%s" loading="lazy" alt="screenshot"></a>' % (
        html.escape(x), html.escape(x)) for x in shots)
    return ('<div class="card"><h3>%s<small>%s &middot; %s%s</small></h3>%s<div class="shots">%s</div>'
            '<details><summary class="mute">log line</summary><pre>%s</pre></details></div>') % (
        html.escape(f['msg']), html.escape(s['title']), html.escape(label),
        ' &middot; %d times' % f['count'] if f['count'] > 1 else '', '', imgs or '<span class="mute">no picture</span>',
        html.escape(describe(f['event'])))


def _card(label, s, big):
    h = ['<div class="card %s"><h3><span class="chip %s">%s</span>%s<small>%s</small></h3>' % (
        s['status'], s['status'], STATUS_NAMES[s['status']], html.escape(s['title']), html.escape(label))]
    if s['status'] == 'notrun':
        h.append('<div class="mute">This minigame never started (the run ended or kept failing before it).</div>')
    elif s['status'] == 'skipped':
        h.append('<div class="mute">Not played: %s</div>' % html.escape(s.get('why', '')))
    for f in s['flags']:
        if f['severity'] == 'key':
            continue
        img = ''
        if f.get('shot'):
            img = '<a href="%s"><img class="shot%s" src="%s" loading="lazy" alt="screenshot"></a>' % (
                html.escape(f['shot']), '' if big else ' thumb', html.escape(f['shot']))
        lines = []
        for raw in f['context'][-5:]:
            try:
                lines.append(describe(json.loads(raw)))
            except ValueError:
                pass
        lines.append(describe(f['event']) + '   <- flagged')
        log = '<pre>%s</pre>' % html.escape('\n'.join(lines))
        what = '<div class="flag"><b>%s</b>%s<br><span class="mute">rule: %s</span></div>' % (
            html.escape(f['msg']), ' (%d times)' % f['count'] if f['count'] > 1 else '', html.escape(f['rule']))
        h.append(what + img + (log if big else '<details><summary class="mute">log lines</summary>%s</details>' % log))
    h.append('</div>')
    return ''.join(h)


def write_report(path, checkers, info, planned=None, links=None, reasons=None):
    """checkers: list of (run label, Checker); planned: the minigame numbers asked for (ones that never started are
    listed as 'not run'); links: [(label, relative path)] to raw logs. Screenshot paths are relative to the report.
    Order: what needs a look (crash, flagged, not run; open, big screenshots), known issues, then the passed list."""
    scen = []
    for label, ch in checkers:
        for s in ch.scen:
            if s['key'] == 'boot' and not s['flags']:
                continue
            scen.append((label, s))
    started = {s['key'] for _, s in scen}
    for m in planned or []:
        if 'mg%02x' % m not in started:
            why = (reasons or {}).get(m)
            scen.append(('', {'key': 'mg%02x' % m, 'title': '%02X %s' % (m, mg_name(m)),
                              'status': 'skipped' if why else 'notrun', 'why': why, 'flags': [], 'players': None}))

    keys = [(l, s, f) for l, s in scen for f in s['flags'] if f['severity'] == 'key']

    def order(item):
        k = item[1]['key']
        return -1 if k == 'boot' else int(k[2:], 16) if k.startswith('mg') else 999
    scen.sort(key=order)
    counts = {k: sum(1 for _, s in scen if s['status'] == k) for k in STATUS_NAMES}
    bad = counts['crash'] + counts['flagged'] + counts['notrun']
    players = next((s['players'] for _, s in scen if s.get('players')), None)
    out = ['<!doctype html><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">',
           '<title>Test run report</title><style>%s</style>' % REPORT_CSS, '<h1>Test run report</h1>',
           '<div class="mute">%s</div>' % html.escape(info)]
    if players:
        out.append('<div>%s</div>' % html.escape(players_text(players)))
    if bad:
        out.append('<div class="verdict bad">%d need%s a look</div>' % (bad, 's' if bad == 1 else ''))
    else:
        out.append('<div class="verdict ok">Nothing new to look at%s</div>' % (
            ' (only known issues)' if counts['known'] else ''))
    out.append('<div class="sum">' + ''.join(
        '<span><span class="chip %s">%d</span> %s</span>' % (k, v, STATUS_NAMES[k])
        for k, v in counts.items() if v or k in ('flagged', 'crash')) + '</div>')
    need = [(l, s) for l, s in scen if s['status'] in ('crash', 'flagged', 'notrun')]
    if need:
        out.append('<h2>Needs a look</h2>')
        out += [_card(l, s, True) for l, s in need]
    known = [(l, s) for l, s in scen if s['status'] == 'known']
    if known:
        out.append('<h2>Known issues</h2>')
        out += [_card(l, s, False) for l, s in known]
    skipped = [(l, s) for l, s in scen if s['status'] == 'skipped']
    if skipped:
        out.append("<h2>Can't test here</h2>")
        out += [_card(l, s, False) for l, s in skipped]
    if keys:
        out.append('<h2>Key moments</h2><div class="mute">Not problems: pictures of moments worth seeing (a costume\'s '
                   'voice playing, special screens, board events and items). Click a picture for full size.</div>')
        out += [_key_card(l, s, f) for l, s, f in keys]
    passed = [s for _, s in scen if s['status'] == 'pass']
    if passed:
        out.append('<h2>Passed</h2><div class="passed">%s</div>' % ''.join(
            '<span>%s</span>' % html.escape(s['title']) for s in passed))
    if links:
        out.append('<h2>Raw logs</h2><div class="mute">%s</div>' % ' &middot; '.join(
            '<a href="%s">%s</a>' % (html.escape(p), html.escape(l)) for l, p in links))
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
