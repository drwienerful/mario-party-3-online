"""One-command netplay determinism test: two (or more) copies of the game play side by side in step, and the first
frame where they differ is taken apart automatically.

python -I np_test.py [SECONDS=200] [--build] [--seats N] [--every MS=1000] [--out DIR] [--no-noise] [--fake-pad 0,1] [--fake-mode M] [--idle-pad 1] [--mods a,b]
                  [--speed K] [--delay D] [--loose] [--net] [--break-at F] [--chaos PROFILE] [--outage S:MS]
                  [--drop SEAT:S] [--give-up SECS] [--seat-mods SEAT:+a,-b] [--seat-option SEAT:key=value]
                  [--seat-config SEAT:modid] [--seat-save SEAT:new|FILE] [--no-host-save]
                  [--seat-rm SEAT:file] [--auto-accept 1|0] [--keep-copies]

--fake-pad SEATS: those seats' controller 1 plays itself (MP3NET_FAKE_PAD: A/B taps, stick left/right); seat N's
controller is player N on every copy.
--fake-mode M: the fake pad's pattern (default 1; 2 = also taps Start on the rules screen, which waits for a person's
Start: use it when a fake seat plays a person, e.g. --mods mp3_quick_start, whose player 1 is a person).
--idle-pad SEATS: those seats' controller 1 is plugged in but untouched (MP3NET_FAKE_PAD=3). For the one-person test:
the game reads controllers in the background, so without it every copy would send that person's presses.
--mods a,b: exactly these mods on (plus mp3_netplay); default: watch.py's usual set (unlock_all, costume_swap,
quick_start_watch) plus mp3_netplay.
--speed K: fast-forward, the game's clock runs K times faster (mp3_test_log mod + DLL on, MP3TEST_SPEED=K, light
graphics in the copies; see docs/testing-tools.md). SECONDS stay real seconds, so a run covers about K times more game.
The netplay DLL's own waits use GetTickCount, which fast-forward leaves alone.
--delay D: input delay of D frames (MP3NET_DELAY, 0-30): what a seat reports at frame N is used at frame N + D.
--loose: with --delay, each copy waits only for the reports it needs (MP3NET_LOOSE), as over a network, so copies run
up to D frames apart; differences are still found, but no memory is saved (rerun without --loose for that).
--net: the copies talk over UDP on 127.0.0.1 instead of shared memory (MP3NET_HOST on seat 0, MP3NET_JOIN on the
others, a random MP3NET_KEY), as they will over the internet; the host picks the input delay from the measured
ping unless --delay D (--delay auto = the same). Copies run up to D frames
apart; the host compares fingerprints, and every copy keeps its last 48 frames of memory (MP3NET_SNAPS) so that
the first differing frame is saved everywhere for rdiff.
--chaos PROFILE: with --net, the guests reach the host through coop-anything's chaos relay (MIT, used where it is:
D:/Projects/mp3-netplay-refs/coop-anything/tools/chaos; profiles lan, good_wifi, bad_wifi, mobile_tether,
transatlantic, hell: lag each way, jitter, loss, reordering, duplicates; fixed seed so runs repeat). Its delays are
real milliseconds, so use normal speed (no --speed) to see what players would feel. The report adds the relay's
packet counts and each seat's time spent waiting.
--codes: with --net, the players join with invite / reply codes (Phase 4: MP3NET_CODES on the host, the codes
swapped through files in OUT/codes, MP3NET_CODE_DIR), the host listening on all addresses. Phase 5: the invite is
the short code and the rest goes through the mailbox (--mailbox local = tools/fake_ntfy.py on this PC, the default;
ntfy = the real ntfy.sh; off = the Phase 4 long codes; or a server address. --mailbox-drop N: the local mailbox
loses every Nth note).
--upnp-fake [MODE]: with --codes, the host asks tools/fake_igd.py (a pretend router on this PC) for its port forward
(Phase 5 step 2): MODE ok (default: reports this PC's real internet address), taken (the port is someone else's),
permanent (only permanent forwards), private (behind another router), vpn (a different internet address). The
report says what's left on the pretend router after the run. --upnp: the real router (changes it!). Without either,
UPnP is off (MP3NET_UPNP=0).
--manual-codes: with --codes, the host uses the short code + mailbox but the players join with its long manual code
(the "Manual codes" fallback) and reply codes.
--auto-seats: with --codes, the players don't pick their numbers: the host gives them in join order (--seat-want
COPY:N: that copy asks for seat N, 1-3 = player 2-4). The report says which player each copy became; seatN = player N+1.
--outage S:MS: with --chaos, cut the connection for MS milliseconds, S seconds after the copies start.
--drop SEAT:S: that copy's game is closed after S seconds (its watch.py runs S seconds), as if the player left.
--rejoin SEAT:S: that copy's game closes after S seconds and starts again 3 s later (its usual mods: e.g. after
getting the host's mods with --seat-mods and --auto-accept 1); its second game's output is seatN, the first's seatNfirst.
--aspect Original|Expand: every copy's Aspect Ratio setting.
--window SEAT:WxH[,SEAT:WxH...]: that copy's game window is W x H (default 640x480 for all), e.g. 1:854x480 for a 16:9 window
(the test copies' Aspect Ratio is Expand, so the picture takes the window's shape).
--give-up SECS: with --net, how long a copy waits for a missing player before the match ends (MP3NET_GIVE_UP;
the game's default is 60).
--seat-mods SEAT:+a,-b / --seat-option SEAT:key=value / --seat-config SEAT:modid (Phase 3 game-set tests, each
may be given more than once): that copy gets mod a turned on and b off, a general.json option changed (e.g.
board_movement=Fast), or a made-up mod_config/modid.json (as if that mod's options were changed). The copy's
general.json and mod_config are put back afterwards. With --net the host must refuse to start: the report prints
each copy's "game set" lines and what differs.
--seat-save SEAT:new / SEAT:FILE (Phase 3 step 2): that copy starts with no save at all (new), or with FILE as its
save; put back afterwards. Every copy's own save is checked before and after: a guest's must be unchanged (it
plays on the host's save, in saves/mp3_netplay/online.bin). --no-host-save: guests keep their own saves
(MP3NET_NO_HOST_SAVE, to show the checker catches different saves).
--seat-rm SEAT:file (Phase 3 step 3): delete that file from the copy's mods folder before the run (a missing mod).
--auto-accept 1|0: guests answer the "get the host's mods?" window Yes / No without showing it (MP3NET_AUTO_ACCEPT).
--keep-copies: don't refresh the copies' mods first (to run again on what a guest installed from the host).
--break-at F: checker test: seat 1 changes its random seed at frame F (MP3NET_BREAK_AT); the report must FAIL there.
--record: every seat also records the run (MP3NET_RECORD -> seatN\\inputs.rec: the agreed inputs + flags + seed each
frame); the report checks that all seats' recordings are the same.
--replay FILE: no pairing; one copy (A) plays FILE back (MP3NET_REPLAY) for SECONDS, into DIR\\replay. Compare its
digest with the recording run's: tools/digest_cmp.py.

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
import glob, hashlib, json, os, random, re, shutil, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
CHAOS = r'D:\Projects\mp3-netplay-refs\coop-anything\tools\chaos\chaos.py'
REPO = os.path.dirname(HERE)
COPIES = r'D:\Projects\mp3-netplay-test'
NOISE = os.path.join(REPO, 'mods', 'netplay', 'noise.txt')


def main():
    args = sys.argv[1:]
    secs = args[0] if args and not args[0].startswith('--') else '200'
    seats = int(args[args.index('--seats') + 1]) if '--seats' in args else 2
    every = args[args.index('--every') + 1] if '--every' in args else '1000'
    fake = args[args.index('--fake-pad') + 1].split(',') if '--fake-pad' in args else []
    fake_mode = args[args.index('--fake-mode') + 1] if '--fake-mode' in args else '1'
    idle = args[args.index('--idle-pad') + 1].split(',') if '--idle-pad' in args else []
    # Mods: watch.py's usual set + netplay, or --mods a,b = exactly those (netplay is always added).
    mods = (['--only', ','.join(sorted(set(args[args.index('--mods') + 1].split(',')) | {'mp3_netplay'}))]
            if '--mods' in args else ['--also', 'mp3_netplay'])
    speed = args[args.index('--speed') + 1] if '--speed' in args else None
    if speed:
        mods = [mods[0], mods[1] + ',mp3_test_log']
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
        if '--keep-copies' in args and os.path.exists(os.path.join(c, 'MarioParty3Recompiled.exe')):
            continue
        extra = ['--mods-only'] if os.path.exists(os.path.join(c, 'MarioParty3Recompiled.exe')) else []
        subprocess.run([sys.executable, '-I', os.path.join(HERE, 'np_testcopy.py'), c] + extra, check=True,
                       capture_output=True)
    for c in copies:  # test copies play muted (the user's ask); the fingerprints don't include the sound output
        sp = os.path.join(c, 'sound.json')
        if os.path.exists(sp):
            snd = json.load(open(sp))
            snd['main_volume'] = 0
            json.dump(snd, open(sp, 'w'), indent=4)
        if speed:  # light graphics (as testrun.py): less GPU work per frame so fast runs keep up
            gp = os.path.join(c, 'graphics.json')
            g = json.load(open(gp)) if os.path.exists(gp) else {}
            g.update({'res_option': 'Original', 'msaa_option': 'None', 'rr_option': 'Original'})
            json.dump(g, open(gp, 'w'), indent=4)
        gp = os.path.join(c, 'graphics.json')  # --aspect Original|Expand: the copies' Aspect Ratio (default: as copied)
        if '--aspect' in args:
            g = json.load(open(gp)) if os.path.exists(gp) else {}
            g['ar_option'] = args[args.index('--aspect') + 1]
            json.dump(g, open(gp, 'w'), indent=4)
    pair = 'nptest%d' % os.getpid()
    net_port = 27000 + os.getpid() % 1000
    net_key = '%016x' % random.getrandbits(64)
    procs = []
    rejoins = []  # --rejoin: (when, copy, watch.py command, env)
    join_port = net_port
    chaos = None
    if '--chaos' in args:  # the lag box: guests -> relay -> host (one relay socket per guest, like a router)
        info = os.path.join(out, 'chaos.json')
        if os.path.exists(info):
            os.remove(info)
        chaos = subprocess.Popen([sys.executable, '-I', CHAOS, 'relay', '--target', '127.0.0.1:%d' % net_port,
                                  '--profile', args[args.index('--chaos') + 1], '--info-file', info,
                                  '--log', os.path.join(out, 'chaos.jsonl')],
                                 stdout=open(os.path.join(out, 'chaos.log'), 'w'), stderr=subprocess.STDOUT)
        for _ in range(100):
            if os.path.exists(info) and os.path.getsize(info):
                break
            time.sleep(0.1)
        chaos_info = json.load(open(info))
        join_port = chaos_info['listen']
    # The mailbox for short codes (Phase 5): local = tools/fake_ntfy.py on this PC (default: saves ntfy.sh's daily
    # limits), ntfy = the real https://ntfy.sh, off = none (long codes), or a server's address.
    mailbox = args[args.index('--mailbox') + 1] if '--mailbox' in args else 'local'
    mailbox_proc = None
    igd_proc, igd_state = None, os.path.join(out, 'router.json')
    if '--upnp-fake' in args and '--codes' in args:
        mode = args[args.index('--upnp-fake') + 1] if args.index('--upnp-fake') + 1 < len(args) else 'ok'
        mode = mode if mode in ('ok', 'taken', 'permanent', 'private', 'vpn') else 'ok'
        igd_port = 19000 + os.getpid() % 500 * 2
        extra = {'ok': ['--ext', 'stun'], 'taken': ['--ext', 'stun', '--taken', str(net_port)],
                 'permanent': ['--ext', 'stun', '--permanent-only'], 'private': ['--private'], 'vpn': []}[mode]
        igd_proc = subprocess.Popen([sys.executable, '-I', os.path.join(HERE, 'fake_igd.py'), str(igd_port), '--log',
                                     os.path.join(out, 'router.log'), '--state', igd_state] + extra,
                                    stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
        say('pretend router (%s) for the host' % mode)
        time.sleep(3)
    if mailbox == 'local' and '--codes' in args:
        mport = 8790 + os.getpid() % 100
        mailbox_proc = subprocess.Popen([sys.executable, '-I', os.path.join(HERE, 'fake_ntfy.py'), str(mport), '--log',
                                         os.path.join(out, 'mailbox.log')] +
                                        (['--drop', args[args.index('--mailbox-drop') + 1]] if '--mailbox-drop' in args
                                         else []), stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
        mailbox = 'http://127.0.0.1:%d' % mport
        time.sleep(0.5)
    elif mailbox == 'ntfy':
        mailbox = 'https://ntfy.sh'
    if '--replay' in args:
        rec =os.path.abspath(args[args.index('--replay') + 1])
        d = os.path.join(out, 'replay')
        os.makedirs(d, exist_ok=True)
        env = dict(os.environ, MP3NET_REPLAY=rec, MP3NET_LOG=os.path.abspath(d))
        if speed:
            env['MP3TEST_SPEED'] = speed
        if '--no-noise' not in args and os.path.exists(NOISE):
            env['MP3NET_NOISE'] = NOISE
        say('replaying %s in copy %s for %s s ...' % (rec, copies[0], secs))
        subprocess.run([sys.executable, '-I', os.path.join(HERE, 'watch.py'), secs, '--every', every, '--game-dir',
                        copies[0], '--out', d] + mods, env=env, stdout=open(os.path.join(out, 'replay.log'), 'w'),
                       stderr=subprocess.STDOUT)
        rt = os.path.join(d, 'replay.txt')
        for line in (open(rt).read().splitlines() if os.path.exists(rt) else ['no replay.txt (did the game start?)']):
            say('   ', line)
        return
    def per_seat(flag):  # every "--flag SEAT:value" given, as (seat, value)
        return [(int(a.split(':', 1)[0]), a.split(':', 1)[1]) for i, a in enumerate(args[:-1])
                for a in [args[i + 1]] if args[i] == flag]
    restore = []  # (path, old bytes or None) to put back after the run
    for s, v in per_seat('--seat-option'):
        gp = os.path.join(copies[s], 'general.json')
        old = open(gp, 'rb').read() if os.path.exists(gp) else None
        restore.append((gp, old))
        g = json.loads(old) if old else {}
        k, val = v.split('=', 1)
        g[k] = val
        json.dump(g, open(gp, 'w'), indent=4)
        say('seat %d: %s set to %s' % (s, k, val))
    for s, v in per_seat('--seat-config'):
        cp = os.path.join(copies[s], 'mod_config', v + '.json')
        os.makedirs(os.path.dirname(cp), exist_ok=True)
        restore.append((cp, open(cp, 'rb').read() if os.path.exists(cp) else None))
        json.dump({'storage': {'np_test_changed': 1}}, open(cp, 'w'), indent=4)
        say('seat %d: made-up options for mod %s' % (s, v))
    for s, v in per_seat('--seat-rm'):  # a missing mod (the next run's copy refresh puts it back)
        p = os.path.join(copies[s], 'mods', v)
        if os.path.exists(p):
            os.remove(p)
        say('seat %d: removed mods/%s' % (s, v))
    own_save = [os.path.join(c, 'saves', 'marioparty3.n64.us.1.0.bin') for c in copies]
    for s, v in per_seat('--seat-save'):
        for p in (own_save[s], own_save[s] + '.bak'):
            restore.append((p, open(p, 'rb').read() if os.path.exists(p) else None))
            if os.path.exists(p):
                os.remove(p)
        if v != 'new':
            shutil.copyfile(v, own_save[s])
        say('seat %d: save %s' % (s, 'none (a new player)' if v == 'new' else v))

    def save_code(p):
        return hashlib.sha256(open(p, 'rb').read()).hexdigest()[:16] if os.path.exists(p) else 'none'
    save_before = [save_code(p) for p in own_save]
    for c in copies:  # the last run's online save: gone, so this run's must come from the host
        p = os.path.join(c, 'saves', 'mp3_netplay', 'online.bin')
        if os.path.exists(p):
            os.remove(p)
    for s, c in enumerate(copies):
        d = os.path.join(out, 'seat%d' % s)
        os.makedirs(d, exist_ok=True)
        env = dict(os.environ, MP3NET_PAIR=pair, MP3NET_SEAT=str(s), MP3NET_SEATS=str(seats))
        if '--net' in args:  # UDP on this PC instead of shared memory
            del env['MP3NET_PAIR']
            env['MP3NET_KEY'] = net_key
            env['MP3NET_SNAPS'] = '48'  # the last 48 frames' memory, saved for rdiff when the host finds a difference
            if '--codes' in args:  # invite / reply codes (Phase 4), swapped through files in OUT\codes
                codes = os.path.join(out, 'codes')
                os.makedirs(codes, exist_ok=True)
                if s == 0:
                    for f in os.listdir(codes):
                        os.remove(os.path.join(codes, f))
                env['MP3NET_CODE_DIR'] = codes
                del env['MP3NET_KEY']
                if s == 0:
                    env.update(MP3NET_HOST=str(net_port), MP3NET_CODES='1')
                else:
                    env['MP3NET_JOIN'] = '@' + os.path.join(codes, 'invite-manual.txt' if '--manual-codes' in args
                                                            else 'invite.txt')
                    if '--codes-no-lan' in args:  # only the host's internet address (needs the router to loop back)
                        env['MP3NET_CODES_NO_LAN'] = '1'
                    if '--auto-seats' in args:  # short codes: the host gives the numbers (asked-for ones: --seat-want)
                        del env['MP3NET_SEAT']
                        for ss, v in per_seat('--seat-want'):
                            if ss == s:
                                env['MP3NET_SEAT'] = v
                env['MP3NET_MAILBOX'] = mailbox
                if igd_proc and s == 0:
                    env['MP3NET_UPNP_SSDP'] = '127.0.0.1:%d' % igd_port
                elif '--upnp' not in args:
                    env['MP3NET_UPNP'] = '0'
            elif s == 0:
                env.update(MP3NET_HOST=str(net_port), MP3NET_BIND='127.0.0.1')
            else:
                env['MP3NET_JOIN'] = '127.0.0.1:%d' % join_port
        if '--delay' in args:
            env['MP3NET_DELAY'] = args[args.index('--delay') + 1]
        if '--loose' in args:
            env['MP3NET_LOOSE'] = '1'
        if '--give-up' in args:
            env['MP3NET_GIVE_UP'] = args[args.index('--give-up') + 1]
        if '--auto-accept' in args:
            env['MP3NET_AUTO_ACCEPT'] = args[args.index('--auto-accept') + 1]
        if '--no-host-save' in args:
            env['MP3NET_NO_HOST_SAVE'] = '1'
        if '--break-at' in args and s == 1:
            env['MP3NET_BREAK_AT'] = args[args.index('--break-at') + 1]
        if speed:
            env['MP3TEST_SPEED'] = speed
        if str(s) in fake:
            env['MP3NET_FAKE_PAD'] = fake_mode
        elif str(s) in idle:
            env['MP3NET_FAKE_PAD'] = '3'
        if '--record' in args:
            env['MP3NET_RECORD'] = os.path.join(os.path.abspath(d), 'inputs.rec')
        if '--no-noise' not in args and os.path.exists(NOISE):
            env['MP3NET_NOISE'] = NOISE
        log = open(os.path.join(out, 'seat%d.log' % s), 'w')
        run_secs = secs
        size = []
        for w in (args[args.index('--window') + 1].split(',') if '--window' in args else []):  # SEAT:WxH[,SEAT:WxH]
            if w.split(':')[0] == str(s):
                size = ['--size', w.split(':')[1]]
        if '--drop' in args and args[args.index('--drop') + 1].split(':')[0] == str(s):
            run_secs = args[args.index('--drop') + 1].split(':')[1]  # this player leaves early
        seat_mods = list(mods)
        for ss, v in per_seat('--seat-mods'):
            if ss == s:
                add = [m[1:] for m in v.split(',') if m.startswith('+')]
                off = [m[1:] for m in v.split(',') if m.startswith('-')]
                if add:
                    seat_mods[1] = ','.join([seat_mods[1]] + add)
                if off:
                    seat_mods += ['--off', ','.join(off)]
                say('seat %d: mods %s' % (s, v))
        for ss, v in per_seat('--rejoin'):  # this copy closes after V s, then starts again (its usual mods)
            if ss == s:
                run_secs = v
                rejoins.append((time.time() + float(v) + 3, s, [sys.executable, '-I', os.path.join(HERE, 'watch.py'),
                                str(max(30, int(float(secs) - float(v) - 3))), '--every', every, '--game-dir', c,
                                '--out', d + 'r'] + mods + size, dict(env)))
        procs.append(subprocess.Popen([sys.executable, '-I', os.path.join(HERE, 'watch.py'), run_secs, '--every', every,
                                       '--game-dir', c, '--out', d] + seat_mods + size,
                                      env=env, stdout=log, stderr=subprocess.STDOUT))
        time.sleep(2)  # let the first one take its window before the next starts
    say('running %d copies for %s s (pair %s)%s%s%s ...' % (
        seats, secs, pair, ' at speed ' + speed if speed else '',
        ', input delay ' + args[args.index('--delay') + 1] if '--delay' in args else '',
        ', loose' if '--loose' in args else '') + (' over UDP port %d' % net_port if '--net' in args else ''))
    if chaos and '--outage' in args:  # cut the connection for MS ms, S s after the copies started
        at, ms = args[args.index('--outage') + 1].split(':')
        time.sleep(max(0.0, float(at) - 2 * (seats - 1)))
        subprocess.run([sys.executable, '-I', CHAOS, 'call', '--rpc-port', str(chaos_info['rpc']), 'disconnect',
                        json.dumps({'duration_ms': int(ms)})], capture_output=True)
        say('outage: connection cut for %s ms' % ms)
    for at, s, cmd, env in sorted(rejoins):  # (after the copy's first game closed)
        procs[s].wait()
        time.sleep(max(0.0, at - time.time()))
        say('copy %s starts its game again' % chr(65 + s))
        procs.append(subprocess.Popen(cmd, env=env, stdout=open(os.path.join(out, 'seat%dr.log' % s), 'w'),
                                      stderr=subprocess.STDOUT))
    for p in procs:
        p.wait()
    for _, s, _, _ in rejoins:  # the second game's folder becomes the copy's (the first: seatNfirst)
        os.rename(os.path.join(out, 'seat%d' % s), os.path.join(out, 'seat%dfirst' % s))
        os.rename(os.path.join(out, 'seat%dr' % s), os.path.join(out, 'seat%d' % s))
    if igd_proc:
        time.sleep(1)
        say('pretend router after the run holds: %s' % open(igd_state).read().replace('\n', ' ').replace('  ', ''))
        igd_proc.kill()
    if mailbox_proc:
        mailbox_proc.kill()
    if '--auto-seats' in args:  # which player each copy became; the out folders renamed to match (seatN = player N+1)
        got = {}
        for s in range(seats):
            found = glob.glob(os.path.join(out, 'seat%d' % s, 'autopsy-seat*.txt'))
            n = int(re.search(r'autopsy-seat(\d+)', found[0]).group(1)) if len(found) == 1 else -1
            say('copy %s became player %s%s' % (chr(65 + s), n + 1 if n >= 0 else '?',
                                                 '' if len(found) == 1 else ' (%d reports)' % len(found)))
            got[s] = n
        if sorted(got.values()) != list(range(seats)):
            say('FAIL: the player numbers given out are not 1 to %d once each' % seats)
        elif any(n != s for s, n in got.items()):
            for s in range(seats):
                os.rename(os.path.join(out, 'seat%d' % s), os.path.join(out, 'tmp%d' % s))
            for s, n in got.items():
                os.rename(os.path.join(out, 'tmp%d' % s), os.path.join(out, 'seat%d' % n))
            copies = [copies[[s for s in got if got[s] == n][0]] for n in range(seats)]
            own_save = [own_save[[s for s in got if got[s] == n][0]] for n in range(seats)]
            save_before = [save_before[[s for s in got if got[s] == n][0]] for n in range(seats)]
    if chaos:
        r = subprocess.run([sys.executable, '-I', CHAOS, 'call', '--rpc-port', str(chaos_info['rpc']), 'stats'],
                           capture_output=True, text=True)
        try:
            for direction, st in json.loads(r.stdout).items():
                say('lag box %s: %s' % (direction, ', '.join('%s %s' % kv for kv in st.items())))
        except ValueError:
            say('lag box: no stats (%s)' % r.stderr.strip()[-200:])
        subprocess.run([sys.executable, '-I', CHAOS, 'call', '--rpc-port', str(chaos_info['rpc']), 'shutdown'],
                       capture_output=True)
        chaos.wait(10)
    for s, c in enumerate(copies):  # own saves: a guest's must not change; the online save the host's
        after = save_code(own_save[s])
        online = os.path.join(c, 'saves', 'mp3_netplay', 'online.bin')
        say('seat %d own save: %s -> %s (%s)%s' % (
            s, save_before[s], after, 'unchanged' if after == save_before[s] else 'CHANGED',
            '; online save %s' % save_code(online) if os.path.exists(online) else ''))
        if s > 0 and '--net' in args and '--no-host-save' not in args and after != save_before[s]:
            say('FAIL: seat %d (a guest) changed its own save' % s)
    for path, old in restore:
        if old is None:
            if os.path.exists(path):  # (a guest may have moved it aside itself, getting the host's mods)
                os.remove(path)
        else:
            open(path, 'wb').write(old)
    for s in range(seats):  # each copy's game set (Phase 3) and what differed, if anything
        path = os.path.join(out, 'seat%d' % s, 'autopsy-seat%d.txt' % s)
        lines = open(path).read().splitlines() if os.path.exists(path) else []
        for i, line in enumerate(lines):
            if line.startswith('game set') or 'game differs' in line:
                say('seat %d %s' % (s, line))
                for more in lines[i + 1:]:
                    if not more.startswith('    '):
                        break
                    say('seat %d %s' % (s, more))
            elif 'game set matches' in line or 'game set DIFFERS' in line:
                say('seat %d %s' % (s, line))
            elif line.startswith('network: ') and any(w in line for w in (
                    'mod files', 'mods to get', 'the player said', 'AUTO_ACCEPT', 'got mods/', 'got mod_config/',
                    'installed', 'mods.json', 'our mods', 'install', 'mods_incoming', 'changed game set', "can't move", 'damaged',
                    "isn't a mod file")):
                say('seat %d %s' % (s, line))
    for s in range(seats):  # how long each copy waited for the network (network mode logs it every 900 frames)
        path = os.path.join(out, 'seat%d' % s, 'autopsy-seat%d.txt' % s)
        hs = re.findall(r'network: (pings.*|ping .*)', open(path).read()) if os.path.exists(path) else []
        if hs:
            say('seat %d %s' % (s, hs[0].strip()))
        waits = re.findall(r'waited for the network on (\d+) frames, (\d+) ms in all, longest (\d+) ms',
                           open(path).read()) if os.path.exists(path) else []
        if waits:
            say('seat %d waited for the network on %s frames, %s ms in all, longest %s ms (after the first 2 s, up to '
                'its last 900-frame mark)' % ((s,) + waits[-1]))

    # ---- Report ----
    seat0 = os.path.join(out, 'seat0')
    reports = sorted(glob.glob(os.path.join(out, 'seat*', 'autopsy-seat*.txt')))
    first = None
    for path in reports:
        text = open(path).read()
        if 'playing offline' in text:
            say('NOTE (%s): this copy never played together with the others (it went on offline)' %
                os.path.basename(path))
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
    if '--record' in args:
        recs = [open(os.path.join(out, 'seat%d' % s, 'inputs.rec'), 'rb').read() for s in range(seats)
                if os.path.exists(os.path.join(out, 'seat%d' % s, 'inputs.rec'))]
        n = min(len(r) for r in recs) if recs else 0
        same = len(recs) == seats and all(r[:n] == recs[0][:n] for r in recs)
        say('recordings: %d seat(s), %d common frames, %s' % (len(recs), (n - 8) // 60 if n else 0,
                                                             'identical' if same else 'DIFFERENT'))
    if first is None:
        say('PASS: all copies identical on every compared frame')
        return
    frame, ovl, ms, what = first
    m = re.search(r'vs seat (\d+)', what)  # network mode names the seat that differed: compare that one
    other = int(m.group(1)) if m else 1
    say('FAIL: first difference at frame %d (screen %s, %.1f s into the game):%s' % (frame, ovl, ms / 1000, ''))
    say('   ', what)
    dumps = [sorted(glob.glob(os.path.join(out, 'seat%d' % s, 'autopsy-f%d-seat%d.bin' % (frame, s)))) for s in range(seats)]
    if dumps[0] and dumps[other]:
        say('memory differences (rdiff.py, seat 0 vs seat %d):' % other)
        r = subprocess.run([sys.executable, '-I', os.path.join(HERE, 'rdiff.py'), dumps[0][0], dumps[other][0], '--noise',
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
