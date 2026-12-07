"""Rehearse the launcher (netplay Phase 4 step 2) on this PC: two launcher copies (host + guest) made from this PC's
normal game, codes swapped by files; then the guest lacks a mod, gets it, closes, the launcher installs it and Start
(sent to the window) rejoins. Copies hold a ROM copy: the folder is deleted at the end.
Launcher 0.2.0 (Phase 5): the guest joins with the short invite code only (no player number), through a local
mailbox (tools/fake_ntfy.py); the host asks a pretend router (tools/fake_igd.py) for its forward, and round 3 checks
that the host's launcher removes it once the host's game closes. Screenshots of both launcher windows (their own
windows only) go to D:\\Projects\\mp3-online-test\\launcher-shots.
python -I np_launcher_test.py TOOLS_DIR LAUNCHER_EXE"""
import ctypes, glob, json, os, shutil, subprocess, sys, time, zipfile
from ctypes import wintypes as wt

TOOLS, EXE = sys.argv[1], sys.argv[2]
sys.path.insert(0, TOOLS)
import watch  # our own tool: to_side_monitor

ROOT = r'D:\Projects\mp3-online-test\launcher-rehearse'
H, G = os.path.join(ROOT, 'H'), os.path.join(ROOT, 'G')
GAME = os.environ.get('MP3_GAME_EXE', os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), 'MarioParty3Recompiled.exe'))  # the normal game (this repo sits in its folder)
CODES = os.path.join(ROOT, 'codes')
u32 = ctypes.windll.user32
SHOTS = r'D:\Projects\mp3-online-test\launcher-shots'
MB_PORT, IGD_PORT = 8890, 19400
# Launcher 0.3.0: the online copy's game program is the tested version from the recomp's GitHub release (gamever.c).
# Here the same zip is served from this PC (GAME_ZIPS: the folder it was downloaded to), so rehearsals don't download
# it from GitHub each time; the launcher checks its SHA-256 all the same.
ZIP_PORT, GAME_ZIPS, GAME_ZIP = 8891, r'D:\Projects\mp3-recomp-releases\v0.2.59-dl', 'MarioParty3Recompiled-v0.2.59-windows-x64.zip'
ROUTER = os.path.join(ROOT, 'router.json')


def log(*a):
    print(time.strftime('%H:%M:%S'), *a, flush=True)


def pids_of(path):
    out = subprocess.run(['powershell', '-NoProfile', '-Command',
                          "Get-CimInstance Win32_Process | Where-Object { $_.ExecutablePath } | "
                          "ForEach-Object { \"$($_.ProcessId)|$($_.ExecutablePath)\" }"],
                         capture_output=True, text=True).stdout
    return [int(l.split('|')[0]) for l in out.splitlines() if '|' in l and l.split('|', 1)[1].lower() == path.lower()]


def game_pids(folder):
    return pids_of(os.path.join(folder, 'MP3 Online', 'MarioParty3Recompiled.exe'))


def windows_of(pids):
    found = []

    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def cb(h, _):
        pid = wt.DWORD()
        u32.GetWindowThreadProcessId(h, ctypes.byref(pid))
        if pid.value in pids and u32.IsWindowVisible(h):
            found.append(h)
        return True
    u32.EnumWindows(cb, 0)
    return found


def side(pids):
    for h in windows_of(pids):
        watch.to_side_monitor(h)


def launcher_win(folder):
    for h in windows_of(pids_of(os.path.join(folder, os.path.basename(EXE)))):
        buf = ctypes.create_unicode_buffer(64)
        u32.GetClassNameW(h, buf, 64)
        if buf.value == 'mp3online_launcher':
            return h
    return None


def launcher_status(folder):
    h = launcher_win(folder)
    texts = []
    if not h:
        return ''

    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def cb(c, _):
        buf = ctypes.create_unicode_buffer(2048)
        u32.GetWindowTextW(c, buf, 2048)
        texts.append(buf.value)
        return True
    u32.EnumChildWindows(h, cb, 0)
    return max(texts, key=len) if texts else ''


def all_logs(folder):
    text = ''
    for f in glob.glob(os.path.join(folder, 'MP3 Online', 'netplay-logs', '*', '*.txt')):
        text += open(f, encoding='utf-8', errors='replace').read()
    return text


def start(folder, args, env):
    e = dict(os.environ, MP3_EXTRA='--boot --window 640x480', MP3NET_GIVE_UP='60', MP3NET_FAKE_PAD='1',
             MP3NET_CODE_DIR=CODES, MP3NET_MAILBOX='http://127.0.0.1:%d' % MB_PORT,
             MP3NET_UPNP_SSDP='127.0.0.1:%d' % IGD_PORT,
             MP3ONLINE_GAME_URL='http://127.0.0.1:%d/%s' % (ZIP_PORT, GAME_ZIP),
             MP3ONLINE_TEST_MUTE='1', SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS='0', **env)
    for k in [k for k in e if k.startswith('MP3NET_') and k in ('MP3NET_HOST', 'MP3NET_JOIN', 'MP3NET_KEY')]:
        del e[k]
    subprocess.Popen([os.path.join(folder, os.path.basename(EXE)), '--game', GAME, '--yes', '--start'] + args, env=e)
    for _ in range(240):  # (the first start copies the game first)
        time.sleep(0.5)
        if launcher_win(folder):
            watch.to_side_monitor(launcher_win(folder))
            break
    for _ in range(240):
        p = game_pids(folder)
        if p:
            time.sleep(2)
            side(p)
            return p
        time.sleep(0.5)
    raise SystemExit('game did not start in ' + folder + ': ' + launcher_status(folder))


def shot(folder, name):  # the launcher's own window (PrintWindow), as a PNG
    import struct, zlib
    h = launcher_win(folder)
    if not h:
        return
    g32 = ctypes.windll.gdi32
    r = wt.RECT()
    u32.GetWindowRect(h, ctypes.byref(r))
    w, hh = r.right - r.left, r.bottom - r.top
    wdc = u32.GetDC(h)
    mdc = g32.CreateCompatibleDC(wdc)
    bmp = g32.CreateCompatibleBitmap(wdc, w, hh)
    g32.SelectObject(mdc, bmp)
    u32.PrintWindow(h, mdc, 2)
    bi = (ctypes.c_uint32 * 10)(40, w, (-hh) & 0xffffffff, 1 | (32 << 16), 0, 0, 0, 0, 0, 0)
    buf = ctypes.create_string_buffer(w * hh * 4)
    g32.GetDIBits(mdc, bmp, 0, hh, buf, bi, 0)
    g32.DeleteObject(bmp)
    g32.DeleteDC(mdc)
    u32.ReleaseDC(h, wdc)
    raw = buf.raw
    rows = b''.join(b'\0' + b''.join(raw[(y * w + x) * 4:(y * w + x) * 4 + 3][::-1] for x in range(w)) for y in range(hh))
    chunk = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    os.makedirs(SHOTS, exist_ok=True)
    open(os.path.join(SHOTS, name + '.png'), 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack(
        '>IIBBBBB', w, hh, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(rows, 6)) + chunk(b'IEND', b''))
    log('screenshot', name)


def wait_for(cond, secs, what):
    t = time.time()
    while time.time() - t < secs:
        if cond():
            log('ok:', what, '(%.0f s)' % (time.time() - t))
            return True
        time.sleep(1)
    log('TIMEOUT:', what)
    return False


def kill(path_or_folder, game=True):
    for p in (game_pids(path_or_folder) if game else pids_of(path_or_folder)):
        subprocess.run(['taskkill', '/PID', str(p), '/F'], capture_output=True)


def kill_all():
    for d in (G, H):
        kill(d)
        kill(os.path.join(d, os.path.basename(EXE)), game=False)


shutil.rmtree(ROOT, ignore_errors=True)
for d in (H, G):
    os.makedirs(d)
    shutil.copy2(EXE, d)
os.makedirs(CODES)
helpers = [subprocess.Popen([sys.executable, '-I', os.path.join(TOOLS, 'fake_ntfy.py'), str(MB_PORT)],
                            stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT),
           subprocess.Popen([sys.executable, '-I', os.path.join(TOOLS, 'fake_igd.py'), str(IGD_PORT), '--ext', 'stun',
                             '--state', ROUTER], stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT),
           subprocess.Popen([sys.executable, '-I', '-m', 'http.server', str(ZIP_PORT), '--bind', '127.0.0.1',
                             '--directory', GAME_ZIPS], stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)]
time.sleep(3)
ok = True
invite = os.path.join(CODES, 'invite.txt')
try:
    log('--- round 1: first run (makes the copies), host + join by code')
    start(H, ['--host', '2', '--name', 'Mario'], {})
    ok &= wait_for(lambda: os.path.exists(invite), 60, 'host made its invite code')
    code = open(invite).read().strip()
    log('host launcher says:', launcher_status(H).replace('\n', ' / '))
    ok &= len(code) == 23
    log('invite code is short:', len(code) == 23, code)
    shot(H, 'host')
    start(G, ['--join', code, '--name', 'Luigi', '--ready'], {'MP3NET_AUTO_ACCEPT': '1'})
    shot(G, 'guest')
    ok &= wait_for(lambda: "seat 1's game set matches" in all_logs(H), 60, 'match started')
    ok &= wait_for(lambda: 'made this PC player 2' in all_logs(G), 5, 'guest got player 2 from the host')
    ok &= wait_for(lambda: 'forwards' in all_logs(H), 5, 'host used the (pretend) router forward')
    for d in (H, G):  # the tested game version, not the normal game's, and the same picture shape
        mo = os.path.join(d, 'MP3 Online')
        ver = open(os.path.join(mo, 'game_version.txt')).read().strip() if os.path.exists(os.path.join(mo, 'game_version.txt')) else '?'
        same = open(os.path.join(mo, 'MarioParty3Recompiled.exe'), 'rb').read() == \
            zipfile.ZipFile(os.path.join(GAME_ZIPS, GAME_ZIP)).read(GAME_ZIP[:-4] + '/MarioParty3Recompiled.exe')
        ar = json.load(open(os.path.join(mo, 'graphics.json'))).get('ar_option')
        log(os.path.basename(d), 'game version file:', ver, "| exe is the release's:", same, '| Aspect Ratio:', ar)
        ok &= ver == '0.2.59' and same and ar == 'Original'
    time.sleep(35)
    log('guest launcher says:', launcher_status(G).replace('\n', ' / '))
    kill_all()
    time.sleep(2)

    log('--- round 2: the guest lacks a mod the host has: download, close, install, Start again')
    os.remove(invite)
    os.remove(os.path.join(G, 'MP3 Online', 'mods', 'mp3_unlock_all.nrm'))
    start(H, ['--host', '2', '--name', 'Mario'], {})
    ok &= wait_for(lambda: os.path.exists(invite), 60, 'host made its invite code')
    code = open(invite).read().strip()
    start(G, ['--join', code, '--name', 'Luigi', '--ready'], {'MP3NET_AUTO_ACCEPT': '1'})
    # (launcher 0.4.0, the room: the guest's game closes by itself once it has the mods; the launcher puts them in
    # place and joins the same room again, no Start click)
    ok &= wait_for(lambda: os.path.exists(os.path.join(G, 'MP3 Online', 'mods', 'mp3_unlock_all.nrm')), 150,
                   'guest got the mod and the launcher put it in place')
    log('guest launcher says:', launcher_status(G).replace('\n', ' / '))
    ok &= wait_for(lambda: bool(game_pids(G)), 60, 'guest game started again by the launcher')
    side(game_pids(G))
    ok &= wait_for(lambda: 'back with a changed game set' in all_logs(H), 90, 'host sees the guest back')
    ok &= wait_for(lambda: all_logs(H).count("game set matches") >= 2, 30, 'game sets match')
    time.sleep(35)

    log('--- round 3: the host game closes: its launcher removes the router forward')
    upnp_txt = os.path.join(H, 'MP3 Online', 'saves', 'mp3_netplay', 'upnp.txt')
    log('router holds:', open(ROUTER).read().replace('\n', ' '), '| forward file there:', os.path.exists(upnp_txt))
    kill(H)
    ok &= wait_for(lambda: open(ROUTER).read().strip() == '{}' and not os.path.exists(upnp_txt), 20,
                   'forward removed and its file gone')
    shot(H, 'host-after')
finally:
    kill_all()
    for p in helpers:
        p.kill()
for name, d in (('HOST', H), ('GUEST', G)):
    print('=====', name)
    for line in all_logs(d).splitlines():
        if 'network:' in line or 'DIFFERENT' in line or 'frames' in line.lower():
            print('  ', line[:200])
if not os.environ.get('MP3_REHEARSE_KEEP'):  # (debugging: kept; delete it by hand after)
    shutil.rmtree(ROOT, ignore_errors=True)  # (the copies hold a ROM copy)
print("RESULT", "ok" if ok else "FAILED")
