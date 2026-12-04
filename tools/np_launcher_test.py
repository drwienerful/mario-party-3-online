"""Rehearse the launcher (netplay Phase 4 step 2) on this PC: two launcher copies (host + guest) made from this PC's
normal game, codes swapped by files; then the guest lacks a mod, gets it, closes, the launcher installs it and Start
(sent to the window) rejoins. Copies hold a ROM copy: the folder is deleted at the end.
python -I np_launcher_test.py TOOLS_DIR LAUNCHER_EXE"""
import ctypes, glob, os, shutil, subprocess, sys, time
from ctypes import wintypes as wt

TOOLS, EXE = sys.argv[1], sys.argv[2]
sys.path.insert(0, TOOLS)
import watch  # our own tool: to_side_monitor

ROOT = r'D:\Projects\mp3-online-test\launcher-rehearse'
H, G = os.path.join(ROOT, 'H'), os.path.join(ROOT, 'G')
GAME = os.environ.get('MP3_GAME_EXE', os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), 'MarioParty3Recompiled.exe'))  # the normal game (this repo sits in its folder)
CODES = os.path.join(ROOT, 'codes')
u32 = ctypes.windll.user32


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
             MP3NET_CODE_DIR=CODES, **env)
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
ok = True
invite = os.path.join(CODES, 'invite.txt')
try:
    log('--- round 1: first run (makes the copies), host + join by code')
    start(H, ['--host', '2'], {})
    ok &= wait_for(lambda: os.path.exists(invite), 60, 'host made its invite code')
    code = open(invite).read().strip()
    log('host launcher says:', launcher_status(H).replace('\n', ' / '))
    start(G, ['--join', code, '--player', '2'], {'MP3NET_AUTO_ACCEPT': '1'})
    ok &= wait_for(lambda: "seat 1's game set matches" in all_logs(H), 60, 'match started')
    time.sleep(35)
    log('guest launcher says:', launcher_status(G).replace('\n', ' / '))
    kill_all()
    time.sleep(2)

    log('--- round 2: the guest lacks a mod the host has: download, close, install, Start again')
    os.remove(invite)
    os.remove(os.path.join(G, 'MP3 Online', 'mods', 'mp3_unlock_all.nrm'))
    start(H, ['--host', '2'], {})
    ok &= wait_for(lambda: os.path.exists(invite), 60, 'host made its invite code')
    code = open(invite).read().strip()
    start(G, ['--join', code, '--player', '2'], {'MP3NET_AUTO_ACCEPT': '1'})
    ok &= wait_for(lambda: os.path.exists(os.path.join(G, 'MP3 Online', 'mods_incoming', 'install.cmd')), 90,
                   'guest got the mods')
    time.sleep(3)
    log('guest game closes')
    kill(G)
    ok &= wait_for(lambda: 'mods are in place' in launcher_status(G), 120, 'launcher put the mods in place')
    log('guest launcher says:', launcher_status(G).replace('\n', ' / '))
    ok &= os.path.exists(os.path.join(G, 'MP3 Online', 'mods', 'mp3_unlock_all.nrm'))
    log('mod file in place:', ok)
    u32.PostMessageW(launcher_win(G), 0x0111, 15, 0)  # WM_COMMAND ID_START
    ok &= wait_for(lambda: bool(game_pids(G)), 30, 'guest game started again from the launcher')
    side(game_pids(G))
    ok &= wait_for(lambda: 'back with a changed game set' in all_logs(H), 90, 'host sees the guest back')
    ok &= wait_for(lambda: all_logs(H).count("game set matches") >= 2, 30, 'game sets match')
    time.sleep(35)
finally:
    kill_all()
for name, d in (('HOST', H), ('GUEST', G)):
    print('=====', name)
    for line in all_logs(d).splitlines():
        if 'network:' in line or 'DIFFERENT' in line or 'frames' in line.lower():
            print('  ', line[:200])
shutil.rmtree(ROOT, ignore_errors=True)  # (the copies hold a ROM copy)
print("RESULT", "ok" if ok else "FAILED")
