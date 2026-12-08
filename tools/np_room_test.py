"""Rehearse the room (netplay UI milestone step 1) with real launchers on this PC: a host and up to 3 players, each in
its own folder (made from this PC's normal game: the copies hold a ROM copy, so the folder is deleted at the end).
The buttons are pressed by sending the launcher windows the same messages a click sends.

  round 1: host + 3 players join; two press Ready; the host removes the third; the second leaves; the host presses
           Start match: 2 players play for a while (the host's checker must find no difference)
  round 2: a player lacks a mod the host has: the room asks, Yes, the player's game closes, the launcher puts the mod
           in place and joins the same room again by itself, Ready, Start match
  round 3 (step 2): every way joining can fail, and the one sentence each shows: a typo, an old code, a room that
           never existed, a closed room, a host the player can't reach, another version, no room service
  round 6 (step 3): in-match boxes: a player leaves (Leave match) -> the host's box says so -> Close the game; the
           connection is cut -> both games show the waiting box: the host presses End match, the player Keep
           waiting; the host leaves -> the player's box says the host ended it -> Keep playing offline
  round 7 (Lobby v2 group 1): 4 in the room: joined lines in everyone's chat; the host and a player chat; a player
           on a (scripted) controller sends a quick message and presses Ready; the host opens Advanced (room info);
           the host removes a player with a reason (the player sees it, the chat says it); one leaves (the chat says
           it); Start match with 2 (no difference)
  round 8 (Lobby v2 group 2): Luigi's online copy has Board Movement Fast: his game restarts with the host's
           options by itself and comes back matching; Yoshi lacks a mod (asked; the game check table shows it red, for
           the host and for Peach); Yoshi says No; Check again (every PC looks at its files again: all match); a
           3-player match where Peach's game is put out of step on purpose (MP3NET_BREAK_AT): the out-of-step line
           reaches the host's and Luigi's chat during the match, and chat typed during the match too. Run it after
           a round that made the online copies (e.g. --round 7 --round 8).
  round 9 (Lobby v2 group 3): the host sets the buffer by hand in the room (Peach sees it); a 3-player match starts
           with it; the host changes it during the match from the launcher: "Buffer changed to N by Mario" in every
           chat, and every game switches on the same frame; Luigi's F6 box (opened by MP3NET_TEST_F6) sends a line
           and turns "Messages" off (his launcher's Advanced follows); the overlay windows (MP3NET_TEST_OV_SHOW);
           no difference anywhere.
  round 10 (Lobby v2 group 3): 2 minutes through the chaos relay (bad_wifi) while the host's game changes the
           buffer every 10 s (MP3NET_TEST_BUF): no difference, and both games switch on the same frames.
  round 11 (Lobby v2 group 4): the host picks "None (new save)": Luigi gets an empty save (the same code as the
           host's); then "Host's (kept)": Luigi gets the host's save; a 2-player match; the host's game plays on
           online.bin (its own save file isn't changed); the games are closed: both launchers keep a replay; the
           host's launcher keeps the match's save in the "normal save" (MP3ONLINE_TEST_NORMAL_SAVE: a file in the
           test folder, never the real one) after backing it up; the host's replay plays back (--replay) with the
           seed matching on every frame.
  round 12 (Lobby v2 group 5): 3 PCs; the host opens Ports and makes port 2 its own controller 2 (MP3NET_FAKE_PAD2)
           and port 3 Luigi's; port 4 a computer player; Peach watches; every chat says so; Start: every game counts
           3 controllers; during the match the host gives port 3 to Peach (every chat says so) and tries to make
           port 4 a player (refused); no difference; the host's recording shows every port's presses came from the
           right PC and controller on every frame (the test pads' patterns), switching on the frame the log says.
  round 13 (Lobby v2 group 5): 5 PCs in one room: ports 1-4 for the first four, Wario watches; a match, no
           difference, all 5 games running.
  round 14 (Lobby v2 group 6): mode Host, 3 PCs, Luigi through the chaos relay (bad_wifi): no difference; the host's
           recording shows the host's own presses with no delay at all; how late the players' presses land.
  round 15 (Lobby v2 group 6): mode Golf, 3 PCs: Luigi takes control (as F7), then Peach, then the host gives it back
           to Mario from its list; every chat says so; no difference; the recording shows whoever has control playing
           with no delay.
  round 16 (Lobby v2 group 6): mode Auto golf (Host between turns), 2 PCs, port 1 = Luigi (the board's human player
           with quick_start): on Luigi's turn his PC makes the frames, after it the host again; no difference.
  round 17 (Lobby v2 group 7): repair: 3 PCs, Luigi put out of step at frame 600, Peach at 700 (MP3NET_BREAK_AT):
           every chat says both were repaired; nothing differs after the repairs. Round 19: the same in Golf mode
           with Luigi having control. Round 18: a repair that can't work (MP3NET_TEST_REPAIR_SKIP): three
           "Couldn't repair" lines, the last one saying to leave and start a new match.
  round 20 (Lobby v2 group 7b): restart from the last turn: quick_start built with -Save in both online copies;
           a turn save, the host presses Restart from this turn: both games close, the room opens again with
           the same code, Luigi comes back by himself, the match starts again with the same ports and the match's
           save; no difference after. (Run after a round that made the online copies.)
  round 21 (in-match windows stay with the game): 2 PCs, the host's overlay on (MP3NET_TEST_OV_SHOW) and Luigi's
           F6 box open: none of our windows is always-on-top while another program is in front; both games
           minimised: none of our windows stays visible; restored: Luigi's F6 box and the host's overlay are back;
           the host's game window moved: its overlay moves with it; no difference.
  round 4 (step 2): a match through the chaos relay (bad_wifi, then a 3 s cut): the host's checker must find no
           difference; round 5: joining and playing through the "hell" profile (27% loss)

Screenshots of the launcher windows (their own windows only) go to D:\\Projects\\mp3-online-test\\room-shots.
python -I np_room_test.py TOOLS_DIR LAUNCHER_EXE [--round 1|2|...|19]   (default 1 and 2)"""
import ctypes, glob, json, os, random, shutil, subprocess, sys, time, struct, zlib
from ctypes import wintypes as wt

TOOLS, EXE = sys.argv[1], sys.argv[2]
ROUNDS = [int(sys.argv[i + 1]) for i, a in enumerate(sys.argv) if a == '--round'] or [1, 2]  # (--round may repeat)
sys.path.insert(0, TOOLS)
import watch  # our own tool: to_side_monitor

ROOT = r'D:\Projects\mp3-online-test\room-rehearse'
FOLDERS = [os.path.join(ROOT, n) for n in ('H', 'P2', 'P3', 'P4', 'P5')]
NAMES = ['Mario', 'Luigi', 'Peach', 'Yoshi', 'Wario']  # (test names)
GAME = os.environ.get('MP3_GAME_EXE', os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), 'MarioParty3Recompiled.exe'))
CODES = os.path.join(ROOT, 'codes')
SHOTS = r'D:\Projects\mp3-online-test\room-shots'
MB_PORT, IGD_PORT, ZIP_PORT = 8890, 19400, 8891
GAME_ZIPS, GAME_ZIP = r'D:\Projects\mp3-recomp-releases\v0.2.59-dl', 'MarioParty3Recompiled-v0.2.59-windows-x64.zip'
ROUTER = os.path.join(ROOT, 'router.json')
ID_START, ID_ROOM_START, ID_ROOM_KICK, ID_ROOM_LEAVE, ID_ROOM_READY = 15, 42, 43, 44, 45
ID_ROOM_ADV, ID_ROOM_CHATEDIT, ID_ROOM_SEND, ID_ROOM_BACK, ID_ROOM_KICK_GO, ID_ROOM_KICK_WHY = 48, 49, 50, 53, 54, 55
ID_ROOM_NO, ID_ROOM_CHECK, ID_ROOM_RECHECK = 47, 60, 61
ID_ROOM_BAUTO, ID_ROOM_BMINUS, ID_ROOM_BPLUS, ID_ROOM_OV0 = 62, 63, 64, 65
OB_EDIT, OB_SEND, OB_CHK0 = 101, 102, 104  # the game's F6 box (overlay.c)
ID_ROOM_SAVE, ID_ROOM_REPLAY = 69, 70
ID_ROOM_PORT0, ID_ROOM_PAUTO, ID_ROOM_PORTS = 71, 75, 76
ID_ROOM_MODE, ID_ROOM_GTAKE, ID_ROOM_GGIVE, ID_ROOM_RESTART = 77, 78, 79, 80
QS_SAVE = r'D:\Projects\mp3-online-test\qs_save\mp3_quick_start.nrm'  # quick_start built with -Save (turn saves)
CHAOS = r'D:\Projects\mp3-netplay-refs\coop-anything\tools\chaos\chaos.py'  # (MIT; used where it is)
HOST_PORT = 27016  # the launcher's host port (launcher.c PORT)
RC_ALPHA = '23456789ABCDEFGHJKLMNPQRSTUVWXYZ'


def room_code(secret):  # native/mp3_netplay/roomcode.h rc_make, for codes of rooms that don't exist
    h = 2166136261
    for b in secret:
        h = ((h ^ b) * 16777619) & 0xffffffff
    h ^= h >> 16
    h ^= h >> 8
    v = int.from_bytes(secret, 'big') << 4 | ((h ^ (h >> 4)) & 15)
    c = ''.join(RC_ALPHA[(v >> (5 * (11 - i))) & 31] for i in range(12))
    return c[:4] + '-' + c[4:8] + '-' + c[8:]


def rc_valid(code):  # roomcode.h rc_read == RC_OK
    c = code.replace('-', '')
    v = 0
    for ch in c:
        v = v << 5 | RC_ALPHA.index(ch)
    return room_code((v >> 4).to_bytes(7, 'big')) == code
u32 = ctypes.windll.user32
u32.SetProcessDPIAware()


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


def launcher_win(folder):
    for h in windows_of(pids_of(os.path.join(folder, os.path.basename(EXE)))):
        buf = ctypes.create_unicode_buffer(64)
        u32.GetClassNameW(h, buf, 64)
        if buf.value == 'mp3online_launcher':
            return h
    return None


def child_of_class(h, cls):
    found = []

    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def cb(c, _):
        buf = ctypes.create_unicode_buffer(64)
        u32.GetClassNameW(c, buf, 64)
        if buf.value == cls:
            found.append(c)
        return True
    u32.EnumChildWindows(h, cb, 0)
    return found[0] if found else None


def texts(folder):  # every visible text in the launcher window
    h = launcher_win(folder)
    out = []
    if not h:
        return ''

    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def cb(c, _):
        if u32.IsWindowVisible(c):
            buf = ctypes.create_unicode_buffer(2048)
            u32.GetWindowTextW(c, buf, 2048)
            if buf.value:
                out.append(buf.value)
        return True
    u32.EnumChildWindows(h, cb, 0)
    return ' | '.join(out)


def logs(folder):
    text = ''
    for f in glob.glob(os.path.join(folder, 'MP3 Online', 'netplay-logs', '*', '*.txt')):
        text += open(f, encoding='utf-8', errors='replace').read()
    return text


def press(folder, cid):
    u32.PostMessageW(launcher_win(folder), 0x0111, cid, 0)  # WM_COMMAND, as a click sends


def ctl(folder, cid):  # a control of the launcher window by its id
    return u32.GetDlgItem(launcher_win(folder), cid)


def chat(folder, text):  # type a line in the chat box and press Send
    u32.SendMessageW(ctl(folder, ID_ROOM_CHATEDIT), 0x000C, 0, ctypes.c_wchar_p(text))  # WM_SETTEXT
    press(folder, ID_ROOM_SEND)


def chat_text(folder):  # the newest chat lines (the chat panel keeps them as its window text)
    h = child_of_class(launcher_win(folder), 'mp3online_chat')
    buf = ctypes.create_unicode_buffer(8192)
    u32.GetWindowTextW(h, buf, 8192)
    return buf.value


def check_text(folder):  # the game check table as text: "row: cell cell | ..." ("!" = different)
    h = child_of_class(launcher_win(folder), 'mp3online_check')
    buf = ctypes.create_unicode_buffer(4096)
    u32.GetWindowTextW(h, buf, 4096)
    return buf.value


def set_json(path, key, val):  # one setting in a game settings file (as the game writes them)
    js = json.load(open(path, encoding='utf-8')) if os.path.exists(path) else {}
    js[key] = val
    open(path, 'w', encoding='utf-8').write(json.dumps(js, indent=4))


def pick_row(folder, seat):  # host: click a player's row in the list
    lst = child_of_class(launcher_win(folder), 'mp3online_players')
    r = wt.RECT()
    u32.GetClientRect(lst, ctypes.byref(r))
    scale = r.bottom / (30 + 8 * 26 + 6)  # (room_ui.c: LIST_HEAD 30, LIST_ROW 26, 8 rows since group 5)
    y = int((30 + seat * 26 + 13) * scale)
    u32.PostMessageW(lst, 0x0201, 1, (y << 16) | 40)  # WM_LBUTTONDOWN


def start(folder, args, env=None, game=True):
    e = dict(os.environ, MP3_EXTRA='--boot --window 640x480', MP3NET_GIVE_UP='60', MP3NET_FAKE_PAD='1',
             MP3NET_CODE_DIR=CODES, MP3NET_MAILBOX='http://127.0.0.1:%d' % MB_PORT,
             MP3NET_UPNP_SSDP='127.0.0.1:%d' % IGD_PORT,
             MP3ONLINE_GAME_URL='http://127.0.0.1:%d/%s' % (ZIP_PORT, GAME_ZIP),
             MP3ONLINE_TEST_MUTE='1', SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS='0')
    e.update(env or {})  # (a case's own settings win)
    for k in ('MP3NET_HOST', 'MP3NET_JOIN', 'MP3NET_KEY', 'MP3NET_SEATS', 'MP3NET_ROOM', 'MP3NET_NAME'):
        e.pop(k, None)
    subprocess.Popen([os.path.join(folder, os.path.basename(EXE)), '--game', GAME, '--yes', '--start'] + args, env=e)
    for _ in range(240):  # (the first start copies the game first)
        time.sleep(0.5)
        if launcher_win(folder):
            watch.to_side_monitor(launcher_win(folder))
            break
    if not game:  # (the launcher refuses the code: no game)
        time.sleep(3)
        return game_pids(folder)
    for _ in range(240):
        p = game_pids(folder)
        if p:
            time.sleep(2)
            for h in windows_of(p):
                watch.to_side_monitor(h)
            return p
        time.sleep(0.5)
    raise SystemExit('game did not start in ' + folder + ': ' + texts(folder))


def box_win(folder):  # the netplay DLL's in-match box (the game's own window)
    for h in windows_of(game_pids(folder)):
        buf = ctypes.create_unicode_buffer(64)
        u32.GetClassNameW(h, buf, 64)
        if buf.value == 'mp3net_matchbox':
            return h
    return None


def box_text(folder):
    h = box_win(folder)
    out = []
    if not h:
        return ''

    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def cb(c, _):
        buf = ctypes.create_unicode_buffer(512)
        u32.GetWindowTextW(c, buf, 512)
        out.append(buf.value)
        return True
    u32.EnumChildWindows(h, cb, 0)
    return ' | '.join(out)


def game_wins_of_class(folder, cls):  # the netplay DLL's own windows of that class (all, visible or not)
    found = []
    pids = game_pids(folder)

    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def cb(h, _):
        pid = wt.DWORD()
        buf = ctypes.create_unicode_buffer(64)
        u32.GetWindowThreadProcessId(h, ctypes.byref(pid))
        u32.GetClassNameW(h, buf, 64)
        if pid.value in pids and buf.value == cls:
            found.append(h)
        return True
    u32.EnumWindows(cb, 0)
    return found


OUR_CLASSES = ('mp3net_ovline', 'mp3net_ovbox', 'mp3net_matchbox', 'mp3net_waiting')


def our_visible(folder):  # the netplay DLL's windows of this game that are on screen now: [(class, hwnd)]
    return [(c, h) for c in OUR_CLASSES for h in game_wins_of_class(folder, c) if u32.IsWindowVisible(h)]


def game_main_win(folder):  # the game's own window (not one of ours)
    for h in windows_of(game_pids(folder)):
        buf = ctypes.create_unicode_buffer(64)
        u32.GetClassNameW(h, buf, 64)
        if not buf.value.startswith('mp3net'):
            return h
    return None


def win_rect(h):
    r = wt.RECT()
    u32.GetWindowRect(h, ctypes.byref(r))
    return r.left, r.top, r.right, r.bottom


def ini_text(path):  # launcher.ini as text (ANSI or UTF-16, as Windows wrote it)
    b = open(path, 'rb').read()
    return b.decode('utf-16') if b[:2] in (bytes([255, 254]), bytes([254, 255])) else b.decode('latin-1')


def wtext(h):
    buf = ctypes.create_unicode_buffer(512)
    u32.GetWindowTextW(h, buf, 512)
    return buf.value


def overlay_texts(folder):  # the overlay's visible windows' texts (corner note and chat lines)
    return ' | '.join(wtext(h) for h in game_wins_of_class(folder, 'mp3net_ovline') if u32.IsWindowVisible(h))


def buffer_frames(folder):  # [(frame, from, to)] from "frame N: buffer A -> B"
    out = []
    for l in logs(folder).splitlines():
        if ': buffer ' in l and ' -> ' in l and ' from frame ' not in l:
            try:
                a = l.split('frame ', 1)[1]
                f = int(a.split(':')[0])
                x, y = a.split(': buffer ', 1)[1].split(' -> ')
                out.append((f, int(x), int(y.split()[0])))
            except Exception:
                pass
    return out


def save_codes(folder, what):  # the save codes in a game's log lines containing `what`, in order
    out = []
    for l in logs(folder).splitlines():
        if what in l and '(code ' in l:
            out.append(l.split('(code ', 1)[1][:16])
    return out


def pick_save(folder, k):  # host: the Save list, as a person picks it
    # (a person's pick and its notice come together; the test's two messages can have the room's refresh in
    # between, which puts the list back: so again until launcher.ini has it)
    for _ in range(10):
        cb = ctl(folder, ID_ROOM_SAVE)
        u32.SendMessageW(cb, 0x014E, k, 0)  # CB_SETCURSEL
        u32.SendMessageW(launcher_win(folder), 0x0111, ID_ROOM_SAVE | (1 << 16), cb)  # CBN_SELCHANGE
        time.sleep(0.3)
        if 'save=%d' % k in ini_text(os.path.join(folder, 'MP3 Online', 'launcher.ini')):
            return
    log('  (the Save list did not take %d)' % k)


def pick_mode(folder, k):  # host: the Mode list (0 Fair, 1 Host, 2 Golf, 3/4 Auto golf)
    for _ in range(10):
        cb = ctl(folder, ID_ROOM_MODE)
        u32.SendMessageW(cb, 0x014E, k, 0)  # CB_SETCURSEL
        u32.SendMessageW(launcher_win(folder), 0x0111, ID_ROOM_MODE | (1 << 16), cb)  # CBN_SELCHANGE
        time.sleep(0.3)
        if 'mode=%d' % k in ini_text(os.path.join(folder, 'MP3 Online', 'launcher.ini')):
            return
    log('  (the Mode list did not take %d)' % k)


def give_control(folder, seat):  # host, golf match: the Control list
    cb = ctl(folder, ID_ROOM_GGIVE)
    n = u32.SendMessageW(cb, 0x0146, 0, 0)  # CB_GETCOUNT
    for i in range(n):
        if u32.SendMessageW(cb, 0x0150, i, 0) == seat:  # CB_GETITEMDATA
            u32.SendMessageW(cb, 0x014E, i, 0)
            u32.SendMessageW(launcher_win(folder), 0x0111, ID_ROOM_GGIVE | (1 << 16), cb)
            return True
    log('  (no such choice in the Control list: seat %d of %d)' % (seat, n))
    return False


def newest_rec(folder):
    rec = glob.glob(os.path.join(folder, 'MP3 Online', 'netplay-logs', '*-host', 'inputs.rec'))
    return rec_frames(sorted(rec)[-1]) if rec else []


def rec_froms(path):  # an MP3REC2 file: {frame: from}
    data = open(path, 'rb').read()
    pos = 8 + 16 + 16 + 4 * 48 + 2048 + 4 + 20 * 60
    out = {}
    while pos + 64 <= len(data):
        w = struct.unpack_from('<16I', data, pos)
        out[w[0]] = w[3]
        pos += 64
    return out


def exact_frames(frames, port, seat, c, lo, hi):  # frames lo..hi-1: port's presses = that seat's from the same frame
    good = bad = 0
    for fr, flags, pads in frames:
        if lo <= fr < hi:
            if pads[port * 2] == fake_val(fr, seat, c) and pads[port * 2 + 1] == fake_val(fr, seat, c):
                good += 1
            else:
                bad += 1
    return good, bad


def last_int(text, key):  # the number right after the last `key` in text
    i = text.rfind(key)
    return int(text[i + len(key):].split()[0].strip('.,')) if i >= 0 else None


def pick_port(folder, p, data):  # host, Ports panel: port p (0-3) = data (0 = computer, else seat * 4 + ctl + 1)
    cb = ctl(folder, ID_ROOM_PORT0 + p)
    n = u32.SendMessageW(cb, 0x0146, 0, 0)  # CB_GETCOUNT
    for i in range(n):
        if u32.SendMessageW(cb, 0x0150, i, 0) == data:  # CB_GETITEMDATA
            u32.SendMessageW(cb, 0x014E, i, 0)  # CB_SETCURSEL
            u32.SendMessageW(launcher_win(folder), 0x0111, (ID_ROOM_PORT0 + p) | (1 << 16), cb)  # CBN_SELCHANGE
            return True
    log('  (no such choice in port %d\'s list: %d)' % (p + 1, data))
    return False


def fake_val(frame, seat, c):  # netplay.c fake_read (controller 1) / fake_read2 (controller 2)
    if c == 0:
        f = frame + 17 * seat
        b = (0x8000 if f % 45 < 2 else 0) | (0x4000 if f % 70 < 2 else 0)
        x = ((f // 20) % 3) * 60 - 60
        return (b << 16) | ((x & 0xFF) << 8)
    f = frame + 17 * (seat + 4)
    b = (0x2000 if f % 39 < 2 else 0) | (0x0010 if f % 57 < 2 else 0)
    y = ((f // 15) % 3) * 50 - 50
    return (b << 16) | (y & 0xFF)


def rec_frames(path):  # an MP3REC2 file: [(frame, flags, pads[12])]
    data = open(path, 'rb').read()
    assert data[:8] == b'MP3REC2\0'
    pos = 8 + 16 + 16 + 4 * 48 + 2048 + 4 + 20 * 60  # RecHead
    out = []
    while pos + 64 <= len(data):
        w = struct.unpack_from('<16I', data, pos)
        out.append((w[0], w[2], w[4:16]))
        pos += 64
    return out


def file_md5(path):
    import hashlib
    return hashlib.md5(open(path, 'rb').read()).hexdigest() if os.path.exists(path) else None


def shot(folder, name, h=None):  # the launcher's own window (or h: another of ours) (PrintWindow), as a PNG
    h = h or launcher_win(folder)
    if not h:
        log('no window for screenshot', name)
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


def kill_all():  # only our test copies' games and launchers (by their paths)
    for d in FOLDERS:
        for p in game_pids(d) + pids_of(os.path.join(d, os.path.basename(EXE))):
            subprocess.run(['taskkill', '/PID', str(p), '/F'], capture_output=True)


def clear_invite():  # before the host starts (its game writes the new code within a second or two)
    inv = os.path.join(CODES, 'invite.txt')
    if os.path.exists(inv):
        os.remove(inv)


def fresh_invite():
    inv = os.path.join(CODES, 'invite.txt')
    ok = wait_for(lambda: os.path.exists(inv), 60, 'host made its room code')
    return ok, (open(inv).read().strip() if ok else '')


shutil.rmtree(ROOT, ignore_errors=True)
shutil.rmtree(SHOTS, ignore_errors=True)
for d in FOLDERS:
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
H, P2, P3, P4, P5 = FOLDERS
try:
    if 1 in ROUNDS:
        log('--- round 1: 4 in the room; Ready; remove one; one leaves; Start match with 2')
        clear_invite()
        start(H, ['--host', '0', '--name', NAMES[0]])
        good, code = fresh_invite()
        ok &= good and len(code) == 14
        log('room code:', code)
        time.sleep(1)
        shot(H, '1-host-empty-room')
        for d, nm in ((P2, NAMES[1]), (P3, NAMES[2]), (P4, NAMES[3])):
            start(d, ['--join', code, '--name', nm])
        ok &= wait_for(lambda: all('"%s"' % n in logs(H) for n in NAMES[1:4]), 90, 'the host sees all three names')
        ok &= wait_for(lambda: 'Waiting for Luigi to press Ready' in texts(H), 60, 'host: waiting for Ready')
        shot(H, '2-host-room-full')
        shot(P2, '3-player-room-not-ready')
        press(P2, ID_ROOM_READY)
        press(P3, ID_ROOM_READY)
        ok &= wait_for(lambda: 'Waiting for Yoshi to press Ready' in texts(H), 20, 'host: only Yoshi not ready')
        shot(H, '4-host-two-ready')
        shot(P3, '5-player-ready')
        pick_row(H, 3)
        time.sleep(0.5)
        press(H, ID_ROOM_KICK)
        time.sleep(0.5)
        press(H, ID_ROOM_KICK_GO)  # (no reason: the panel's first choice)
        ok &= wait_for(lambda: not game_pids(P4) and 'removed you' in texts(P4), 30, 'Yoshi removed; their game closed')
        log('Yoshi\'s launcher says:', texts(P4)[:200])
        shot(P4, '6-removed-player')
        press(P3, ID_ROOM_LEAVE)
        ok &= wait_for(lambda: not game_pids(P3) and 'You left the room' in texts(P3), 30, 'Peach left; their game closed')
        ok &= wait_for(lambda: 'Everyone is ready' in texts(H), 30, 'host: everyone ready (2 players)')
        shot(H, '7-host-can-start')
        press(H, ID_ROOM_START)
        ok &= wait_for(lambda: 'pressed Start match: 2 PCs' in logs(H), 20, 'match started with 2 players')
        ok &= wait_for(lambda: 'The match is on' in texts(H) and 'The match is on' in texts(P2), 20, 'both launchers: match on')
        time.sleep(40)
        shot(H, '8-host-playing')
        shot(P2, '9-player-playing')
        diffs = logs(H).count('DIFFERENT')
        frames = [l for l in logs(H).splitlines() if 'fingerprints compared' in l]
        log('host:', frames[-1].strip() if frames else 'no compare line yet', '| DIFFERENT lines:', diffs)
        ok &= diffs == 0 and bool(frames)
        kill_all()
        time.sleep(3)
    if 2 in ROUNDS:
        log('--- round 2: a player lacks a mod: asked, Yes, restart, rejoins by itself')
        if not os.path.exists(os.path.join(P2, 'MP3 Online')):
            log('(round 2 alone: making the copies first)')
        starts_before = logs(H).count('pressed Start match')  # (round 1's logs are in the same folder)
        clear_invite()
        start(H, ['--host', '2', '--name', NAMES[0]])
        good, code = fresh_invite()
        ok &= good
        mod = os.path.join(P2, 'MP3 Online', 'mods', 'mp3_unlock_all.nrm')
        if os.path.exists(mod):
            os.remove(mod)
            log('removed mp3_unlock_all.nrm from Luigi\'s online copy')
        start(P2, ['--join', code, '--name', NAMES[1], '--ready'])
        if not os.path.exists(os.path.join(P2, 'MP3 Online', 'mods')):
            log('NOTE: Luigi\'s copy was made just now')
        ok &= wait_for(lambda: 'Get the host' in texts(P2), 90, 'Luigi is asked about the host\'s mods')
        shot(P2, '10-player-mods-question')
        ok &= wait_for(lambda: 'restarting its game' in logs(H), 90, 'host: Luigi got the mods and restarts')
        ok &= wait_for(lambda: logs(H).count('pressed Start match') > starts_before, 180,
                       'restarted, rejoined, match started')
        ok &= os.path.exists(mod)
        log('mod in place on Luigi\'s copy:', os.path.exists(mod))
        log('Luigi\'s logs:', ' / '.join(l.strip() for l in logs(P2).splitlines() if 'mods' in l or 'restart' in l)[:600])
        time.sleep(30)
        diffs = logs(H).count('DIFFERENT')
        log('host DIFFERENT lines:', diffs)
        ok &= diffs == 0
        shot(H, '11-host-playing-after-mods')
        kill_all()
        time.sleep(3)
    if 3 in ROUNDS:
        log('--- round 3: joining fails: one plain sentence each')

        def fails(name, args, expect, secs, env=None, game=True):
            global ok
            log('case:', name)
            t = time.time()
            start(P2, ['--name', NAMES[1]] + args, env, game)
            good = wait_for(lambda: expect in texts(P2) and not game_pids(P2), secs, name)
            said = [x for x in texts(P2).split(' | ') if expect in x] or [x for x in texts(P2).split(' | ') if len(x) > 40]
            log('  launcher says (%.0f s):' % (time.time() - t), said[-1] if said else texts(P2)[:300])
            ok &= good
            shot(P2, 'fail-' + name)
            for p in game_pids(P2) + pids_of(os.path.join(P2, os.path.basename(EXE))):
                subprocess.run(['taskkill', '/PID', str(p), '/F'], capture_output=True)
            time.sleep(2)

        good_code = room_code(random.randbytes(7))
        typo = next(t for t in (good_code[:-1] + ch for ch in RC_ALPHA) if not rc_valid(t))  # one letter wrong
        fails('typo', ['--join', typo], 'has a typo', 15, game=False)
        fails('old-code', ['--join', 'R5ACH-R87RX-3EC1Z-YRYB0'], 'older version', 15, game=False)
        fails('no-such-room', ['--join', room_code(random.randbytes(7))], "Couldn't find that room", 60)
        fails('no-room-service', ['--join', room_code(random.randbytes(7))], "Can't reach the room service", 60,
              {'MP3NET_MAILBOX': 'http://127.0.0.1:9'})
        # a closed room
        clear_invite()
        start(H, ['--host', '0', '--name', NAMES[0]])
        good, code = fresh_invite()
        ok &= good
        press(H, ID_ROOM_LEAVE)
        ok &= wait_for(lambda: not game_pids(H), 20, 'host closed the room')
        fails('closed-room', ['--join', code], 'That room has closed', 60)
        # a host the player can't reach (the player drops everything from the host)
        clear_invite()
        start(H, ['--host', '0', '--name', NAMES[0]])
        good, code = fresh_invite()
        ok &= good
        fails('cant-connect', ['--join', code], "can't connect to each other", 60, {'MP3NET_TEST_DEAF': '1'})
        ok &= wait_for(lambda: "couldn't connect" in texts(H), 40, "host's room: someone couldn't connect")
        shot(H, 'fail-host-sees-cant-connect')
        kill_all()
        time.sleep(2)
        # another version (the host's notes in the old format)
        clear_invite()
        start(H, ['--host', '0', '--name', NAMES[0]], {'MP3NET_TEST_NOTE_VER': '1'})
        good, code = fresh_invite()
        ok &= good
        fails('other-version', ['--join', code], 'different version', 60)
        kill_all()
        time.sleep(2)
        # the host can't reach the room service
        clear_invite()
        start(H, ['--host', '0', '--name', NAMES[0]], {'MP3NET_MAILBOX': 'http://127.0.0.1:9'})
        ok &= wait_for(lambda: "can't join right now" in texts(H), 60, "host's room: friends can't join right now")
        shot(H, 'fail-host-no-room-service')
        kill_all()
        time.sleep(2)
    if 6 in ROUNDS:
        log('--- round 6: in-match boxes')
        info = os.path.join(ROOT, 'chaos-6.json')
        relay = subprocess.Popen([sys.executable, '-I', CHAOS, 'relay', '--target', '127.0.0.1:%d' % HOST_PORT,
                                  '--profile', 'lan', '--info-file', info], stdout=subprocess.DEVNULL,
                                 stderr=subprocess.STDOUT)
        helpers.append(relay)
        wait_for(lambda: os.path.exists(info), 20, 'chaos relay up')
        ci = json.load(open(info))

        def match(host_env, player_env):
            global ok
            before = logs(H).count('pressed Start match')
            clear_invite()
            start(H, ['--host', '2', '--name', NAMES[0]], host_env)
            good, code = fresh_invite()
            ok &= good
            start(P2, ['--join', code, '--name', NAMES[1], '--ready'],
                  dict(player_env, MP3NET_TEST_VIA='127.0.0.1:%d' % ci['listen']))
            ok &= wait_for(lambda: logs(H).count('pressed Start match') > before, 90, 'match started')
            time.sleep(15)

        # 6a: the player leaves; the host's box says so; Close the game
        log('6a: Luigi leaves the match')
        match({'MP3NET_TEST_ENDED': '1'}, {})
        shot(P2, 'match-1-player-launcher-playing')
        press(P2, ID_ROOM_LEAVE)  # (--yes: the launcher's question is answered Yes)
        ok &= wait_for(lambda: not game_pids(P2) and 'You left the match' in texts(P2), 30, "Luigi's game closed: 'You left the match'")
        ok &= wait_for(lambda: box_win(H) is not None and 'Luigi left the match' in box_text(H), 20, "host's box: 'Luigi left the match'")
        log('  host box:', box_text(H))
        shot(H, 'match-2-host-box-player-left', box_win(H))
        ok &= wait_for(lambda: not game_pids(H) and 'Luigi left the match' in texts(H), 30, "host closed from the box; launcher says why")
        shot(H, 'match-3-host-launcher-after')
        kill_all()
        time.sleep(3)
        # 6b: the connection is cut: both wait; the host ends it, the player keeps waiting
        log('6b: the connection is cut for 40 s')
        match({'MP3NET_TEST_WAIT': '2', 'MP3NET_TEST_ENDED': '1'}, {'MP3NET_TEST_WAIT': '1'})
        subprocess.run([sys.executable, '-I', CHAOS, 'call', '--rpc-port', str(ci['rpc']), 'disconnect',
                        '{"duration_ms": 40000}'], capture_output=True)
        ok &= wait_for(lambda: box_win(H) is not None and 'Waiting for Luigi' in box_text(H), 20, "host's box: 'Waiting for Luigi'")
        shot(H, 'match-4-host-box-waiting', box_win(H))
        ok &= wait_for(lambda: box_win(P2) is not None and 'Waiting for Mario' in box_text(P2), 20, "Luigi's box: 'Waiting for Mario'")
        shot(P2, 'match-5-player-box-waiting', box_win(P2))
        ok &= wait_for(lambda: 'End match pressed' in logs(H), 20, 'host: End match')
        ok &= wait_for(lambda: not game_pids(H) and "You ended the match: Luigi wasn't answering" in texts(H), 30,
                       "host closed; launcher: 'You ended the match'")
        ok &= wait_for(lambda: 'Keep waiting: the match ends at 120 s' in logs(P2), 20, 'Luigi: Keep waiting (another minute)')
        log("  Luigi's box:", box_text(P2))
        kill_all()
        time.sleep(3)
        # 6c: the host leaves; the player's box says so; Keep playing offline
        log('6c: Mario (host) leaves the match')
        match({}, {'MP3NET_TEST_ENDED': '2'})
        press(H, ID_ROOM_LEAVE)
        ok &= wait_for(lambda: not game_pids(H) and 'You left the match' in texts(H), 30, "host's game closed: 'You left the match'")
        ok &= wait_for(lambda: 'The host ended the match' in logs(P2), 20, "Luigi: 'The host ended the match'")
        shot(P2, 'match-6-player-box-host-ended', box_win(P2))
        ok &= wait_for(lambda: box_win(P2) is None, 10, 'Luigi pressed Keep playing offline (box gone)')
        time.sleep(5)
        ok &= bool(game_pids(P2)) and 'playing offline' in texts(P2)
        log("  Luigi's game still running:", bool(game_pids(P2)), "| launcher:", [x for x in texts(P2).split(' | ') if 'offline' in x][:1])
        shot(P2, 'match-7-player-launcher-offline')
        kill_all()
        relay.kill()
        time.sleep(3)
    if 7 in ROUNDS:
        log('--- round 7: chat, quick message by controller, Advanced, remove with a reason')
        clear_invite()
        start(H, ['--host', '0', '--name', NAMES[0]])
        good, code = fresh_invite()
        ok &= good
        start(P2, ['--join', code, '--name', NAMES[1]])
        start(P3, ['--join', code, '--name', NAMES[2]], {'MP3ONLINE_TEST_PAD': 'y,wait,down,a,wait,wait,start'})
        start(P4, ['--join', code, '--name', NAMES[3]])
        seen = set()  # (the chat window keeps its newest 6 lines: each join also adds a Ports line)
        ok &= wait_for(lambda: seen.update(n for n in NAMES[1:4] if '%s joined the room' % n in chat_text(H)) or
                       len(seen) == 3, 90, "host's chat: Luigi, Peach and Yoshi joined")
        ok &= wait_for(lambda: 'Yoshi joined the room' in chat_text(P2), 20, "Luigi's chat: Yoshi joined")
        chat(H, 'Hello from the host!')
        time.sleep(1)
        chat(P2, 'Hi Mario, Luigi here')
        ok &= wait_for(lambda: all('Mario: Hello from the host!' in chat_text(d) and 'Luigi: Hi Mario, Luigi here' in
                                   chat_text(d) for d in (H, P2, P3, P4)), 20, 'both lines in all four chats')
        ok &= wait_for(lambda: 'Peach: Ready!' in chat_text(H), 30,
                       "Peach's controller (Y, down, A): the 2nd quick message, 'Ready!'")
        ok &= wait_for(lambda: 'player 3 is ready' in logs(H), 20, "Peach's controller: Start = Ready")
        log('  chat (host):', chat_text(H))
        shot(H, 'g1-1-host-chat')
        shot(P3, 'g1-2-peach-after-controller')
        press(H, ID_ROOM_ADV)
        time.sleep(1.5)
        t = texts(H)
        ok &= 'Router:' in t and 'This PC on the internet' in t
        log('  Advanced shows:', [x for x in t.split(' | ') if ':' in x and ('.' in x or 'Router' in x)][:6])
        shot(H, 'g1-3-host-advanced')
        press(H, ID_ROOM_BACK)
        time.sleep(0.5)
        pick_row(H, 3)
        time.sleep(0.5)
        press(H, ID_ROOM_KICK)
        time.sleep(0.8)
        u32.SendMessageW(ctl(H, ID_ROOM_KICK_WHY), 0x014E, 3, 0)  # CB_SETCURSEL: "Your connection is too slow."
        shot(H, 'g1-4-host-remove-panel')
        press(H, ID_ROOM_KICK_GO)
        ok &= wait_for(lambda: not game_pids(P4) and 'removed you from the room: Your connection is too slow' in
                       texts(P4), 30, "Yoshi sees the reason")
        ok &= wait_for(lambda: 'The host removed Yoshi: Your connection is too slow.' in chat_text(P2), 20,
                       "Luigi's chat: Yoshi removed, with the reason")
        shot(P4, 'g1-5-yoshi-removed')
        press(P3, ID_ROOM_LEAVE)
        ok &= wait_for(lambda: 'Peach left the room' in chat_text(H), 30, "host's chat: Peach left")
        press(P2, ID_ROOM_READY)
        ok &= wait_for(lambda: 'Everyone is ready' in texts(H), 30, 'host: everyone ready (2 players)')
        shot(P2, 'g1-6-luigi-room')
        shot(H, 'g1-7-host-can-start')
        press(H, ID_ROOM_START)
        ok &= wait_for(lambda: 'pressed Start match: 2 PCs' in logs(H), 20, 'match started with 2 players')
        time.sleep(30)
        diffs = logs(H).count('DIFFERENT')
        frames = [l for l in logs(H).splitlines() if 'fingerprints compared' in l]
        log('  host:', frames[-1].strip() if frames else 'no compare line yet', '| DIFFERENT lines:', diffs)
        ok &= diffs == 0 and bool(frames)
        ok &= 'Hello from the host' not in logs(H) + logs(P2)  # (chat text never goes in the logs)
        kill_all()
        time.sleep(3)
    if 8 in ROUNDS:
        log('--- round 8: game check table, the host\'s options used by themselves, Check again, out-of-step line')
        gen = os.path.join(P2, 'MP3 Online', 'general.json')
        set_json(gen, 'board_movement', 'Fast')
        log("Luigi's online copy: Board Movement Fast")
        mod = os.path.join(P4, 'MP3 Online', 'mods', 'mp3_unlock_all.nrm')
        aside = os.path.join(ROOT, 'unlock_all_yoshi.nrm')
        if os.path.exists(mod):
            shutil.move(mod, aside)
            log("Yoshi's online copy: mp3_unlock_all.nrm taken out")
        starts_before = logs(H).count('pressed Start match')
        clear_invite()
        start(H, ['--host', '0', '--name', NAMES[0]])
        good, code = fresh_invite()
        ok &= good
        start(P2, ['--join', code, '--name', NAMES[1], '--ready'])
        start(P3, ['--join', code, '--name', NAMES[2], '--ready'], {'MP3NET_BREAK_AT': '600'})
        start(P4, ['--join', code, '--name', NAMES[3], '--ask'])  # (Yoshi answers the mods question himself)
        ok &= wait_for(lambda: 'Luigi is restarting their game to use your game options' in chat_text(H), 90,
                       "host's chat: Luigi restarts to use the host's options")
        ok &= wait_for(lambda: 'Get the host' in texts(P4), 90, "Yoshi is asked about the host's mods")
        ok &= wait_for(lambda: 'Board Movement: Original Original Original Original' in check_text(H), 120,
                       "Luigi is back, with the host's Board Movement")
        try:
            bm = json.load(open(gen, encoding='utf-8')).get('board_movement')
        except Exception as e:
            bm = 'unreadable: %s' % e
        log("  Luigi's online general.json board_movement now:", bm)
        ok &= bm == 'Original'
        press(H, ID_ROOM_CHECK)
        time.sleep(1.5)
        t = check_text(H)
        log('  host table:', t)
        ok &= 'Mod: mp3_unlock_all:' in t and '!Off' in t
        shot(H, 'g2-1-host-check-table')
        press(P3, ID_ROOM_CHECK)
        ok &= wait_for(lambda: '!Off' in check_text(P3), 20, "Peach's table (from the host) shows Yoshi's missing mod")
        shot(P3, 'g2-2-peach-check-table')
        shot(P4, 'g2-3-yoshi-mods-question')
        press(P4, ID_ROOM_NO)
        ok &= wait_for(lambda: 'Yoshi left the room' in chat_text(H), 40, "host's chat: Yoshi left (said No)")
        press(H, ID_ROOM_RECHECK)
        ok &= wait_for(lambda: "Game check done: everyone's game matches the host's." in chat_text(H), 40,
                       'Check again: everyone matches')
        ok &= wait_for(lambda: 'game set (checked again' in logs(P2) and 'game set (checked again' in logs(P3), 10,
                       'Luigi and Peach looked at their files again')
        time.sleep(1)
        log('  host table:', check_text(H))
        shot(H, 'g2-4-host-checked-again')
        press(P3, ID_ROOM_BACK)
        press(H, ID_ROOM_BACK)
        ok &= wait_for(lambda: 'Everyone is ready' in texts(H), 30, 'host: everyone ready (3 players)')
        press(H, ID_ROOM_START)
        ok &= wait_for(lambda: logs(H).count('pressed Start match') > starts_before, 20, 'match started')
        time.sleep(8)
        chat(P2, 'good luck everyone')
        ok &= wait_for(lambda: 'Luigi: good luck everyone' in chat_text(H), 20, 'chat typed during the match arrives')
        ok &= wait_for(lambda: 'went out of step' in chat_text(H) and 'went out of step' in chat_text(P2), 90,
                       "the out-of-step line in the host's and Luigi's chat")
        log('  host chat:', chat_text(H))
        shot(H, 'g2-5-host-out-of-step')
        shot(P2, 'g2-6-luigi-out-of-step')
        ok &= 'Peach' in chat_text(H).split('went out of step')[0][-40:]
        kill_all()
        time.sleep(3)
        if os.path.exists(aside):
            shutil.move(aside, mod)
    if 9 in ROUNDS:
        diffs_at_start = logs(H).count('DIFFERENT')  # (earlier rounds' lines stay in the logs)
        log('--- round 9: the buffer in the room and during the match; the F6 box; the overlay')
        starts_before = logs(H).count('pressed Start match')
        clear_invite()
        start(H, ['--host', '0', '--name', NAMES[0]], {'MP3NET_TEST_OV_SHOW': '1'})
        good, code = fresh_invite()
        ok &= good
        start(P2, ['--join', code, '--name', NAMES[1], '--ready'], {'MP3NET_TEST_F6': '15', 'MP3NET_TEST_OV_SHOW': '1'})
        start(P3, ['--join', code, '--name', NAMES[2], '--ready'])
        ok &= wait_for(lambda: 'Everyone is ready' in texts(H), 90, 'host: everyone ready (3 players)')
        time.sleep(1)
        press(H, ID_ROOM_BAUTO)  # Auto off: the suggestion becomes the number
        time.sleep(0.5)
        log('  host buffer row:', [x for x in texts(H).split(' | ') if 'Auto' in x or x.isdigit()])
        set_to = None
        for _ in range(2):
            press(H, ID_ROOM_BPLUS)
            time.sleep(0.4)
        for x in texts(H).split(' | '):
            if x.isdigit():
                set_to = int(x)
        log('  host set the buffer to', set_to)
        ok &= set_to is not None and set_to >= 3
        ok &= wait_for(lambda: "Buffer: %s." % set_to in texts(P3), 10, "Peach sees the host's buffer")
        shot(H, 'g3-1-host-buffer-set')
        shot(P3, 'g3-2-peach-host-buffer')
        press(H, ID_ROOM_START)
        ok &= wait_for(lambda: logs(H).count('pressed Start match') > starts_before, 20, 'match started')
        ok &= wait_for(lambda: 'input delay %s frames' % set_to in logs(H), 20, 'the match uses the buffer set in the room')
        ok &= wait_for(lambda: 'Buffer %s (set by the host).' % set_to in chat_text(P2), 20, "Luigi's chat: the buffer")
        time.sleep(10)
        press(H, ID_ROOM_BMINUS)
        want = set_to - 1
        ok &= wait_for(lambda: all('Buffer changed to %d by Mario.' % want in chat_text(d) for d in (H, P2, P3)), 20,
                       'every chat: "Buffer changed to %d by Mario."' % want)
        ok &= wait_for(lambda: all(buffer_frames(d) for d in (H, P2, P3)), 20, 'every game switched')
        bf = [buffer_frames(d) for d in (H, P2, P3)]
        log('  switches (frame, from, to):', bf)
        ok &= bf[0] == bf[1] == bf[2] and bf[0][0][2] == want
        ok &= wait_for(lambda: game_wins_of_class(P2, 'mp3net_ovbox') and
                       u32.IsWindowVisible(game_wins_of_class(P2, 'mp3net_ovbox')[0]), 30, "Luigi's F6 box is open")
        box = game_wins_of_class(P2, 'mp3net_ovbox')[0]
        time.sleep(1)
        shot(P2, 'g3-3-luigi-f6-box', box)
        u32.SendMessageW(u32.GetDlgItem(box, OB_EDIT), 0x000C, 0, ctypes.c_wchar_p('hello from the F6 box'))
        u32.PostMessageW(box, 0x0111, OB_SEND, 0)
        ok &= wait_for(lambda: 'Luigi: hello from the F6 box' in chat_text(H) and
                       'Luigi: hello from the F6 box' in chat_text(P3), 20, "the F6 box's line reaches the host and Peach")
        ok &= wait_for(lambda: 'Luigi: hello from the F6 box' in overlay_texts(H), 10, "the host's overlay shows it")
        log('  host overlay:', overlay_texts(H))
        for i, h in enumerate(w for w in game_wins_of_class(H, 'mp3net_ovline') if u32.IsWindowVisible(w)):
            shot(H, 'g3-4-host-overlay-%d' % i, h)
        for h in windows_of(game_pids(H)):
            buf = ctypes.create_unicode_buffer(64)
            u32.GetClassNameW(h, buf, 64)
            if buf.value not in ('mp3net_ovline', 'mp3net_ovbox', 'mp3net_matchbox') and u32.IsWindowVisible(h):
                shot(H, 'g3-5-host-game', h)
                break
        u32.PostMessageW(box, 0x0111, OB_CHK0 + 2, 0)  # Messages off
        ok &= wait_for(lambda: 'overlay=11' in ini_text(os.path.join(P2, 'MP3 Online', 'launcher.ini')), 10, "Luigi's launcher keeps the switch (overlay=11)")
        press(P2, ID_ROOM_ADV)
        time.sleep(1)
        chk = u32.SendMessageW(ctl(P2, ID_ROOM_OV0 + 2), 0x00F0, 0, 0)  # BM_GETCHECK
        log("  Luigi's Advanced: Messages checkbox =", chk)
        ok &= chk == 0
        shot(P2, 'g3-6-luigi-advanced')
        time.sleep(5)
        diffs = logs(H).count('DIFFERENT') - diffs_at_start
        log('  DIFFERENT lines on the host:', diffs)
        ok &= diffs == 0 and bool(game_pids(H)) and bool(game_pids(P2)) and bool(game_pids(P3))
        kill_all()
        time.sleep(3)
    if 10 in ROUNDS:
        log('--- round 10: bad_wifi, the buffer changing every 10 s')
        info = os.path.join(ROOT, 'chaos-10.json')
        relay = subprocess.Popen([sys.executable, '-I', CHAOS, 'relay', '--target', '127.0.0.1:%d' % HOST_PORT,
                                  '--profile', 'bad_wifi', '--info-file', info,
                                  '--log', os.path.join(ROOT, 'chaos-10.jsonl')],
                                 stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
        helpers.append(relay)
        wait_for(lambda: os.path.exists(info), 20, 'chaos relay up')
        ci = json.load(open(info))
        starts_before = logs(H).count('pressed Start match')
        diffs_before = logs(H).count('DIFFERENT')
        clear_invite()
        start(H, ['--host', '2', '--name', NAMES[0]], {'MP3NET_TEST_BUF': '3,6,2,8,1,5,4,7'})
        good, code = fresh_invite()
        ok &= good
        start(P2, ['--join', code, '--name', NAMES[1], '--ready'], {'MP3NET_TEST_VIA': '127.0.0.1:%d' % ci['listen']})
        ok &= wait_for(lambda: logs(H).count('pressed Start match') > starts_before, 120, 'joined and started')
        time.sleep(120)
        bh, bp = buffer_frames(H), buffer_frames(P2)
        log('  host switches:', bh)
        log('  Luigi switches:', bp)
        n = min(len(bh), len(bp))
        same = n >= 8 and bh[:n] == bp[:n]
        late = logs(H).count('LATE buffer') + logs(P2).count('LATE buffer')
        frames = [l for l in logs(H).splitlines() if 'fingerprints compared' in l]
        diffs = logs(H).count('DIFFERENT') - diffs_before
        alive = bool(game_pids(H)) and bool(game_pids(P2))
        log('  host:', frames[-1].strip() if frames else 'no compare line', '| DIFFERENT:', diffs, '| late:', late,
            '| same frames:', same, '| both running:', alive)
        ok &= diffs == 0 and same and late == 0 and alive and bool(frames)
        kill_all()
        relay.kill()
        time.sleep(3)
    if 11 in ROUNDS:
        log('--- round 11: save settings, a replay, keeping the save')
        fake_normal = os.path.join(ROOT, 'fake-normal-save.bin')
        open(fake_normal, 'wb').write(b'\x11' * 2048)  # (different from any real save: the write-back must replace it)
        starts_before = logs(H).count('pressed Start match')
        clear_invite()
        start(H, ['--host', '0', '--name', NAMES[0]], {'MP3ONLINE_TEST_NORMAL_SAVE': fake_normal})
        good, code = fresh_invite()
        ok &= good
        start(P2, ['--join', code, '--name', NAMES[1], '--ready'])
        ok &= wait_for(lambda: 'Everyone is ready' in texts(H), 90, 'host: everyone ready (2 players)')
        got0 = len(save_codes(P2, "got the host's save"))
        time.sleep(2)
        shot(P2, 'g4-0-luigi-before')
        pick_save(H, 1)
        ok &= wait_for(lambda: save_codes(H, 'save setting 1') and len(save_codes(P2, "got the host's save")) > got0,
                       30, 'None: Luigi got the new save')
        empty = save_codes(H, 'save setting 1')[-1]
        log('  empty save code: host', empty, '| Luigi', save_codes(P2, "got the host's save")[-1])
        ok &= save_codes(P2, "got the host's save")[-1] == empty
        ok &= wait_for(lambda: 'Save: a new, empty save' in chat_text(P2), 10, "Luigi's chat: the save line")
        ok &= wait_for(lambda: 'Save: None (new save)' in texts(P2), 10, "Luigi's room shows the host's save setting")
        shot(H, 'g4-1-host-save-none')
        shot(P2, 'g4-2-luigi-save-none')
        time.sleep(3)
        shot(P2, 'g4-2b-luigi-save-none-later')
        got1 = len(save_codes(P2, "got the host's save"))
        pick_save(H, 2)
        ok &= wait_for(lambda: save_codes(H, 'save setting 2') and len(save_codes(P2, "got the host's save")) > got1,
                       30, "Host's (kept): Luigi got the host's save")
        kept = save_codes(H, 'save setting 2')[-1]
        log('  host save code:', kept, '| Luigi', save_codes(P2, "got the host's save")[-1])
        ok &= save_codes(P2, "got the host's save")[-1] == kept and kept != empty
        ok &= wait_for(lambda: 'Everyone is ready' in texts(H), 30, 'host: everyone ready again')
        ini = ini_text(os.path.join(H, 'MP3 Online', 'launcher.ini'))
        ok &= 'save=2' in ini
        own = os.path.join(H, 'MP3 Online', 'saves', 'marioparty3.n64.us.1.0.bin')
        online_bin = os.path.join(H, 'MP3 Online', 'saves', 'mp3_netplay', 'online.bin')
        own_before = file_md5(own)
        press(H, ID_ROOM_START)
        ok &= wait_for(lambda: logs(H).count('pressed Start match') > starts_before, 20, 'match started')
        ok &= wait_for(lambda: 'the host plays on saves' in logs(H) and 'playing on the host' in logs(H), 30,
                       "the host's game plays on online.bin")
        ok &= wait_for(lambda: "Save: the host's save; the host can keep" in chat_text(P2), 20, "Luigi's chat: the save")
        time.sleep(45)
        log('  host own save unchanged during the match:', file_md5(own) == own_before)
        ok &= file_md5(own) == own_before
        diffs = logs(H).count('DIFFERENT')
        ok &= diffs == 0
        for d in (H, P2):  # close the games only: the launchers do what comes after a match
            for pid in game_pids(d):
                subprocess.run(['taskkill', '/PID', str(pid), '/F'], capture_output=True)
        ok &= wait_for(lambda: 'The replay is kept' in texts(H) and 'The replay is kept' in texts(P2), 30,
                       'both launchers kept a replay')
        ok &= wait_for(lambda: 'now your normal save' in texts(H), 10, "host: the match's save kept")
        log('  host says:', texts(H)[:400])
        shot(H, 'g4-3-host-after-match')
        shot(P2, 'g4-4-luigi-after-match')
        same = file_md5(fake_normal) == file_md5(online_bin) and file_md5(own) == file_md5(online_bin)
        baks = glob.glob(os.path.join(H, 'MP3 Online', 'save-backups', '*normal.bin'))
        bak_ok = bool(baks) and open(baks[-1], 'rb').read() == b'\x11' * 2048
        log('  normal save = the match save:', same, '| backup of the old one:', bak_ok)
        ok &= same and bak_ok
        reps = sorted(glob.glob(os.path.join(H, 'MP3 Online', 'Replays', '*.mp3replay')))
        log('  host replays:', [os.path.basename(r) for r in reps],
            '| Luigi:', [os.path.basename(r) for r in glob.glob(os.path.join(P2, 'MP3 Online', 'Replays', '*'))])
        ok &= bool(reps) and 'Mario, Luigi' in reps[-1]
        kill_all()
        time.sleep(3)
        if reps:
            start(H, ['--replay', reps[-1]])
            ok &= wait_for(lambda: 'recording ended' in logs(H), 150, 'the replay played to its end')
            rt = [open(f, encoding='utf-8', errors='replace').read()
                  for f in glob.glob(os.path.join(H, 'MP3 Online', 'netplay-logs', '*-replay', 'replay.txt'))]
            log('  replay.txt:', rt[-1].replace('\n', ' / ') if rt else 'none')
            ok &= bool(rt) and 'matched on every frame' in rt[-1] and 'format 2' in rt[-1]
            for h in game_wins_of_class(H, 'mp3net_waiting'):
                if u32.IsWindowVisible(h):
                    shot(H, 'g4-5-replay-note', h)
            shot(H, 'g4-6-launcher-replay')
            kill_all()
            time.sleep(3)
    if 12 in ROUNDS:
        diffs_at_start = logs(H).count('DIFFERENT')  # (earlier rounds' lines stay in the logs)
        log('--- round 12: ports: two on the host PC, a watcher, a port handed over in the match')
        starts_before = logs(H).count('pressed Start match')
        clear_invite()
        start(H, ['--host', '0', '--name', NAMES[0]], {'MP3NET_FAKE_PAD2': '1'})
        good, code = fresh_invite()
        ok &= good
        start(P2, ['--join', code, '--name', NAMES[1], '--ready'])
        start(P3, ['--join', code, '--name', NAMES[2], '--ready'])
        ok &= wait_for(lambda: 'Everyone is ready' in texts(H), 90, 'host: everyone ready (3 PCs)')
        ok &= wait_for(lambda: 'Ports: port 1: Mario, port 2: Luigi, port 3: Peach, port 4: computer.' in chat_text(P3),
                       20, 'automatic ports in the chat')
        press(H, ID_ROOM_PORTS)
        time.sleep(1)
        shot(H, 'g5-1-host-ports-automatic')
        pick_port(H, 1, 2)  # port 2 = Mario's controller 2
        ok &= wait_for(lambda: 'port 2: Mario (controller 2), port 3: Peach' in chat_text(H), 10, 'port 2 = Mario 2')
        pick_port(H, 2, 5)  # port 3 = Luigi's controller 1
        want = 'Ports: port 1: Mario, port 2: Mario (controller 2), port 3: Luigi, port 4: computer. Watching: Peach.'
        ok &= wait_for(lambda: all(want in chat_text(d) for d in (H, P2, P3)), 10, 'every chat: the new ports')
        ok &= wait_for(lambda: 'Everyone is ready' in texts(H), 10, 'host: can start')
        time.sleep(2.5)  # (the lists show the ports in use again)
        shot(H, 'g5-2-host-ports-set')
        shot(P3, 'g5-3-peach-watching')
        press(H, ID_ROOM_START)
        ok &= wait_for(lambda: logs(H).count('pressed Start match') > starts_before, 20, 'match started')
        ok &= wait_for(lambda: '3 PCs, ports 00050201 (3 controllers)' in logs(H), 10, 'host: 3 PCs, the ports')
        ok &= wait_for(lambda: all('every PC counts 3' in logs(d) for d in (H, P2, P3)), 30,
                       'every game counts 3 controllers')
        dl = [l for l in logs(H).splitlines() if 'input delay' in l and 'frames' in l]
        delay = int(dl[-1].split('input delay ')[1].split()[0]) if dl else 2
        log('  buffer:', delay)
        time.sleep(25)
        pick_port(H, 2, 9)  # port 3 = Peach's controller 1
        ok &= wait_for(lambda: all('Ports changed by Mario: port 3: Peach (was Luigi).' in chat_text(d)
                                   for d in (H, P2, P3)), 20, 'every chat: port 3 went to Peach')
        sw = [l for l in logs(H).splitlines() if 'ports 00050201 -> 00090201 from frame' in l]
        switch_at = int(sw[-1].split('from frame ')[1].split()[0]) if sw else None
        log('  port 3 switches at frame', switch_at)
        ok &= switch_at is not None
        ok &= wait_for(lambda: 'the host changed the ports' in logs(P2) and 'the host changed the ports' in logs(P3), 10,
                       "the players' games heard it")
        time.sleep(2)
        pick_port(H, 3, 5)  # port 4 = Luigi: a computer player can't become a player in the match
        ok &= wait_for(lambda: "Can't change the ports that way" in chat_text(H), 10, 'computer -> player refused')
        time.sleep(1)
        shot(H, 'g5-4-host-ports-in-match')
        time.sleep(15)
        diffs = logs(H).count('DIFFERENT') - diffs_at_start
        log('  DIFFERENT lines on the host:', diffs)
        ok &= diffs == 0 and all(game_pids(d) for d in (H, P2, P3))
        rec = glob.glob(os.path.join(H, 'MP3 Online', 'netplay-logs', '*-host', 'inputs.rec'))
        bad = checked = 0
        if rec and switch_at:
            frames = rec_frames(sorted(rec)[-1])
            for fr, flags, pads in frames:
                if fr < delay + 2:
                    continue
                n = fr - delay
                owners = [(0, 0), (0, 1), (2 if fr >= switch_at else 1, 0)]
                for port, (seat, c) in enumerate(owners):
                    exp = fake_val(n, seat, c)
                    for k in range(2):
                        checked += 1
                        if pads[port * 2 + k] != exp:
                            bad += 1
                            if bad <= 5:
                                log('  frame', fr, 'port', port + 1, 'read', k, hex(pads[port * 2 + k]), '!=', hex(exp))
                checked += 1
                if pads[8 + 3] != 8 or pads[6] or pads[7]:
                    bad += 1
            log('  recording: %d frames, %d checks, %d wrong' % (len(frames), checked, bad))
        ok &= checked > 1000 and bad == 0
        kill_all()
        time.sleep(3)
    if 13 in ROUNDS:
        log('--- round 13: 5 PCs, the fifth watches')
        starts_before = logs(H).count('pressed Start match')
        clear_invite()
        start(H, ['--host', '0', '--name', NAMES[0]])
        good, code = fresh_invite()
        ok &= good
        for dd, nm in ((P2, NAMES[1]), (P3, NAMES[2]), (P4, NAMES[3]), (P5, NAMES[4])):
            start(dd, ['--join', code, '--name', nm, '--ready'])
        ok &= wait_for(lambda: 'Everyone is ready' in texts(H), 120, 'host: everyone ready (5 PCs)')
        ok &= wait_for(lambda: 'port 4: Yoshi. Watching: Wario.' in chat_text(P5), 20, 'Wario watches')
        time.sleep(1)
        shot(H, 'g5-5-host-five-pcs')
        shot(P5, 'g5-6-wario-watching')
        press(H, ID_ROOM_CHECK)
        time.sleep(1.5)
        shot(H, 'g5-7-host-check-five')
        press(H, ID_ROOM_CHECK)
        press(H, ID_ROOM_START)
        ok &= wait_for(lambda: logs(H).count('pressed Start match') > starts_before, 20, 'match started')
        ok &= wait_for(lambda: '5 PCs, ports 0d090501 (4 controllers)' in logs(H), 10, 'host: 5 PCs, 4 ports')
        time.sleep(40)
        diffs = logs(H).count('DIFFERENT')
        frames = [l for l in logs(H).splitlines() if 'fingerprints compared' in l]
        alive = all(game_pids(d) for d in (H, P2, P3, P4, P5))
        log('  host:', frames[-1].strip() if frames else 'no compare line', '| DIFFERENT:', diffs, '| all 5 running:', alive)
        ok &= diffs == 0 and alive
        kill_all()
        time.sleep(3)
    if 14 in ROUNDS:
        log('--- round 14: mode Host, Luigi through bad_wifi')
        info = os.path.join(ROOT, 'chaos-14.json')
        relay = subprocess.Popen([sys.executable, '-I', CHAOS, 'relay', '--target', '127.0.0.1:%d' % HOST_PORT,
                                  '--profile', 'bad_wifi', '--info-file', info,
                                  '--log', os.path.join(ROOT, 'chaos-14.jsonl')],
                                 stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
        helpers.append(relay)
        wait_for(lambda: os.path.exists(info), 20, 'chaos relay up')
        ci = json.load(open(info))
        starts_before = logs(H).count('pressed Start match')
        diffs_before = logs(H).count('DIFFERENT')
        clear_invite()
        start(H, ['--host', '0', '--name', NAMES[0]])
        good, code = fresh_invite()
        ok &= good
        start(P2, ['--join', code, '--name', NAMES[1], '--ready'], {'MP3NET_TEST_VIA': '127.0.0.1:%d' % ci['listen']})
        start(P3, ['--join', code, '--name', NAMES[2], '--ready'])
        ok &= wait_for(lambda: 'Everyone is ready' in texts(H), 120, 'host: everyone ready (3 PCs)')
        pick_mode(H, 1)
        ok &= wait_for(lambda: all('Mode: Host.' in chat_text(d) for d in (H, P2, P3)), 10, 'every chat: Mode: Host')
        time.sleep(1)
        shot(H, 'g6-1-host-mode')
        shot(P3, 'g6-2-peach-mode')
        press(H, ID_ROOM_START)
        ok &= wait_for(lambda: logs(H).count('pressed Start match') > starts_before, 20, 'match started')
        ok &= wait_for(lambda: all(logs(d).count('mode Host') >= 1 for d in (H, P2, P3)), 30, 'every game: mode Host')
        time.sleep(60)
        shot(H, 'g6-3-host-in-match')
        diffs = logs(H).count('DIFFERENT') - diffs_before
        alive = all(game_pids(d) for d in (H, P2, P3))
        frames = newest_rec(H)
        g, b = exact_frames(frames, 0, 0, 0, 120, 10 ** 9)
        log('  host port 1 with no delay: %d frames right, %d not' % (g, b))
        rec = sorted(glob.glob(os.path.join(H, 'MP3 Online', 'netplay-logs', '*-host', 'inputs.rec')))[-1]
        late = [fr - fm for fr, fm in rec_froms(rec).items() if fr >= 120 and fm != 0xFFFFFFFF]
        if late:
            log('  players\' presses land %.1f frames late on average, at most %d' % (sum(late) / len(late), max(late)))
        for d, nm in ((P2, 'Luigi'), (P3, 'Peach')):
            lines = [l.strip() for l in logs(d).splitlines() if 'frames waiting to be played' in l]
            log('  %s:' % nm, lines[-1] if lines else '(no line)')
        log('  DIFFERENT:', diffs, '| all running:', alive)
        ok &= diffs == 0 and alive and g > 1000 and b == 0
        kill_all()
        relay.kill()
        time.sleep(3)
    if 15 in ROUNDS:
        log('--- round 15: mode Golf: Luigi takes control, then Peach, then the host gives it back to Mario')
        starts_before = logs(H).count('pressed Start match')
        diffs_before = logs(H).count('DIFFERENT')
        golf_before = logs(H).count('golf: ')
        clear_invite()
        start(H, ['--host', '0', '--name', NAMES[0]])
        good, code = fresh_invite()
        ok &= good
        start(P2, ['--join', code, '--name', NAMES[1], '--ready'], {'MP3NET_TEST_GOLF': '20'})
        start(P3, ['--join', code, '--name', NAMES[2], '--ready'], {'MP3NET_TEST_GOLF': '35'})
        ok &= wait_for(lambda: 'Everyone is ready' in texts(H), 120, 'host: everyone ready (3 PCs)')
        pick_mode(H, 2)
        ok &= wait_for(lambda: all('Mode: Golf.' in chat_text(d) for d in (H, P2, P3)), 10, 'every chat: Mode: Golf')
        press(H, ID_ROOM_START)
        ok &= wait_for(lambda: logs(H).count('pressed Start match') > starts_before, 20, 'match started')
        ok &= wait_for(lambda: 'Golf: Luigi has control now.' in chat_text(P3), 60, 'every chat: Luigi has control')
        time.sleep(2)
        shot(P2, 'g6-4-luigi-has-control')
        shot(H, 'g6-5-host-golf-list')
        ok &= wait_for(lambda: 'Golf: Peach has control now.' in chat_text(H), 40, 'every chat: Peach has control')
        time.sleep(10)
        for _ in range(10):  # (the room's refresh can put the list back between the test's two messages: again)
            give_control(H, 0)
            if wait_for(lambda: 'Golf: Mario has control now.' in chat_text(P2), 2, 'the host gave it back to Mario'):
                break
        ok &= 'Golf: Mario has control now.' in chat_text(P2)
        time.sleep(10)
        diffs = logs(H).count('DIFFERENT') - diffs_before
        alive = all(game_pids(d) for d in (H, P2, P3))
        text = logs(H)
        at_l, at_p, at_m = (last_int(text, 'golf: %s has control from frame ' % n) for n in ('Luigi', 'Peach', 'Mario'))
        log('  hand-overs at frames: Luigi', at_l, '| Peach', at_p, '| Mario', at_m)
        frames = newest_rec(H)
        res = []
        if at_l and at_p and at_m:
            for port, seat, lo, hi in ((0, 0, 120, at_l), (1, 1, at_l + 2, at_p), (2, 2, at_p + 2, at_m),
                                       (0, 0, at_m + 2, 10 ** 9)):
                g, b = exact_frames(frames, port, seat, 0, lo, hi)
                res.append((g, b))
            log('  with no delay (right / not): Mario', res[0], '| Luigi', res[1], '| Peach', res[2], '| Mario', res[3])
        log('  DIFFERENT:', diffs, '| all running:', alive)
        ok &= diffs == 0 and alive and len(res) == 4 and all(g > 100 and b == 0 for g, b in res)
        kill_all()
        time.sleep(3)
    if 16 in ROUNDS:
        log("--- round 16: mode Auto golf (Host between turns); port 1 = Luigi, the board's human player")
        starts_before = logs(H).count('pressed Start match')
        diffs_before = logs(H).count('DIFFERENT')
        auto_before = logs(H).count('auto golf: Luigi makes')
        clear_invite()
        start(H, ['--host', '0', '--name', NAMES[0]])
        good, code = fresh_invite()
        ok &= good
        start(P2, ['--join', code, '--name', NAMES[1], '--ready'])
        ok &= wait_for(lambda: 'Everyone is ready' in texts(H), 90, 'host: everyone ready (2 PCs)')
        press(H, ID_ROOM_PORTS)
        time.sleep(1)
        pick_port(H, 0, 5)  # port 1 = Luigi
        pick_port(H, 1, 1)  # port 2 = Mario
        ok &= wait_for(lambda: 'port 1: Luigi, port 2: Mario' in chat_text(H), 10, 'ports: Luigi on port 1')
        pick_mode(H, 4)
        ok &= wait_for(lambda: 'Mode: Auto golf (Host between turns).' in chat_text(P2), 10, 'every chat: the mode')
        ok &= wait_for(lambda: 'Everyone is ready' in texts(H), 10, 'host: can start')
        press(H, ID_ROOM_START)
        ok &= wait_for(lambda: logs(H).count('pressed Start match') > starts_before, 20, 'match started')
        ok &= wait_for(lambda: logs(H).count('auto golf: Luigi makes') > auto_before and
                       logs(P2).count('auto golf: Luigi makes') > auto_before, 240, "Luigi's turn: his PC makes them")
        time.sleep(4)
        shot(H, 'g6-6-host-auto-golf')
        ok &= wait_for(lambda: 'auto golf: the fallback makes' in logs(H).split('auto golf: Luigi makes')[-1] and
                       'auto golf: the fallback makes' in logs(P2).split('auto golf: Luigi makes')[-1], 240,
                       'after his turn: the host again (both PCs)')
        time.sleep(5)
        diffs = logs(H).count('DIFFERENT') - diffs_before
        alive = all(game_pids(d) for d in (H, P2))
        text = logs(H)
        on = last_int(text, 'auto golf: Luigi makes the frames from frame ')
        off = last_int(text, 'auto golf: the fallback makes the frames from frame ')
        same = [l.split(': ', 1)[1] for l in logs(H).splitlines() if 'auto golf:' in l] ==                [l.split(': ', 1)[1] for l in logs(P2).splitlines() if 'auto golf:' in l]
        log('  both PCs switched on the same frames:', same)
        ok &= same
        log('  Luigi made the frames from', on, 'to', off)
        frames = newest_rec(H)
        g, b = exact_frames(frames, 0, 1, 0, (on or 0) + 2, off or 0)
        log("  Luigi's presses with no delay in his turn: %d right, %d not" % (g, b))
        log('  DIFFERENT:', diffs, '| both running:', alive)
        ok &= diffs == 0 and alive and g > 100 and b == 0
        kill_all()
        time.sleep(3)
    for rnd, mode in ((17, 0), (19, 2)):
        if rnd not in ROUNDS:
            continue
        brk = int(os.environ.get('MP3_TEST_BREAK_AT', '600'))  # (2400: on the board)
        log('--- round %d: repair (mode %s): Luigi out of step at frame %d, Peach at %d' % (rnd, mode, brk, brk + 100))
        starts_before = logs(H).count('pressed Start match')
        clear_invite()
        start(H, ['--host', '0', '--name', NAMES[0]])
        good, code = fresh_invite()
        ok &= good
        env2, relay = {'MP3NET_BREAK_AT': str(brk)}, None
        prof = os.environ.get('MP3_TEST_CHAOS')  # (e.g. bad_wifi: Luigi through the chaos relay)
        if prof:
            info = os.path.join(ROOT, 'chaos-%d.json' % rnd)
            relay = subprocess.Popen([sys.executable, '-I', CHAOS, 'relay', '--target', '127.0.0.1:%d' % HOST_PORT,
                                      '--profile', prof, '--info-file', info,
                                      '--log', os.path.join(ROOT, 'chaos-%d.jsonl' % rnd)],
                                     stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
            helpers.append(relay)
            wait_for(lambda: os.path.exists(info), 20, 'chaos relay up (%s)' % prof)
            env2['MP3NET_TEST_VIA'] = '127.0.0.1:%d' % json.load(open(info))['listen']
        start(P2, ['--join', code, '--name', NAMES[1], '--ready'], env2)
        start(P3, ['--join', code, '--name', NAMES[2], '--ready'], {'MP3NET_BREAK_AT': str(brk + 100)})
        ok &= wait_for(lambda: 'Everyone is ready' in texts(H), 120, 'host: everyone ready (3 PCs)')
        if mode:
            pick_mode(H, mode)
            ok &= wait_for(lambda: 'Mode: Golf.' in chat_text(P2), 10, 'every chat: Mode: Golf')
            ok &= wait_for(lambda: 'Everyone is ready' in texts(H), 10, 'host: can start')
        press(H, ID_ROOM_START)
        ok &= wait_for(lambda: logs(H).count('pressed Start match') > starts_before, 20, 'match started')
        if mode:
            time.sleep(6)
            give_control(H, 1)
            ok &= wait_for(lambda: 'Golf: Luigi has control now.' in chat_text(H), 20, 'Luigi has control')
        ok &= wait_for(lambda: all("Repaired: Luigi's game matches" in chat_text(d) and
                                   "Repaired: Peach's game matches" in chat_text(d) for d in (H, P2, P3)), 150 + brk // 30,
                       'every chat: Luigi and Peach repaired')
        log('  host chat:', chat_text(H)[-700:])
        shot(H, 'g7-%d-host-repaired' % rnd)
        shot(P2, 'g7-%d-luigi-repaired' % rnd)
        time.sleep(30)  # (then nothing may differ any more)
        text = logs(H)
        rs = [int(l.split('at frame ')[1]) for l in text.splitlines() if ': repair ' in l and ' of seat ' in l and
              'at frame ' in l]
        dif = [int(l.split('frame ')[1].split(' ')[0]) for l in text.splitlines() if 'DIFFERENT' in l]
        for d, nm in ((P2, 'Luigi'), (P3, 'Peach')):
            for l in logs(d).splitlines():
                if 'repair' in l and ('done' in l or 'FAILED' in l or 'differ' in l):
                    log('  %s:' % nm, l.strip()[:200])
        for l in text.splitlines():
            if 'repair' in l and ('CHECKED' in l or 'FAILED' in l or 'area(s)' in l):
                log('  host:', l.strip()[:200])
        alive = all(game_pids(d) for d in (H, P2, P3))
        newest = max(rs) if rs else 0
        log('  repairs at frames', rs, '| differences up to frame', max(dif) if dif else None, '| all running:', alive)
        ok &= bool(rs) and bool(dif) and max(dif) <= newest and 'FAILED' not in text and alive
        kill_all()
        if relay:
            relay.kill()
        time.sleep(3)
    if 18 in ROUNDS:
        log('--- round 18: a repair that cannot work (Luigi takes the pieces but MP3NET_TEST_REPAIR_SKIP)')
        starts_before = logs(H).count('pressed Start match')
        clear_invite()
        start(H, ['--host', '0', '--name', NAMES[0]])
        good, code = fresh_invite()
        ok &= good
        start(P2, ['--join', code, '--name', NAMES[1], '--ready'], {'MP3NET_BREAK_AT': '600',
                                                                  'MP3NET_TEST_REPAIR_SKIP': '1'})
        ok &= wait_for(lambda: 'Everyone is ready' in texts(H), 120, 'host: everyone ready (2 PCs)')
        press(H, ID_ROOM_START)
        ok &= wait_for(lambda: logs(H).count('pressed Start match') > starts_before, 20, 'match started')
        ok &= wait_for(lambda: all("Couldn't repair Luigi's game" in chat_text(d) and 'start a new match' in
                                   chat_text(d).split("Couldn't repair")[-1] for d in (H, P2)), 150,
                       'every chat: three tries, then "leave and start a new match"')
        log('  host chat:', chat_text(H)[-700:])
        shot(H, 'g7-18-host-not-repaired')
        n = chat_text(H).count("Couldn't repair Luigi's game")
        log('  "Couldn\'t repair" lines:', n)
        ok &= n == 3 and all(game_pids(d) for d in (H, P2))
        kill_all()
        time.sleep(3)
    if 20 in ROUNDS:
        log('--- round 20: restart from the last turn (quick_start that saves every turn)')
        qs = [os.path.join(d, 'MP3 Online', 'mods', 'mp3_quick_start.nrm') for d in (H, P2)]
        for q in qs:
            shutil.copy(q, q + '.normal')
            shutil.copy(QS_SAVE, q)
        starts_before = logs(H).count('pressed Start match')
        clear_invite()
        start(H, ['--host', '0', '--name', NAMES[0]])
        good, code = fresh_invite()
        ok &= good
        start(P2, ['--join', code, '--name', NAMES[1], '--ready'])
        ok &= wait_for(lambda: 'Everyone is ready' in texts(H), 120, 'host: everyone ready (2 PCs)')
        press(H, ID_ROOM_PORTS)
        time.sleep(1)
        pick_port(H, 0, 5)  # port 1 = Luigi (the board's human player), port 2 = Mario
        pick_port(H, 1, 1)
        ok &= wait_for(lambda: 'port 1: Luigi, port 2: Mario' in chat_text(H), 10, 'ports: Luigi on port 1')
        press(H, ID_ROOM_START)
        ok &= wait_for(lambda: logs(H).count('pressed Start match') > starts_before, 20, 'match started')
        ok &= wait_for(lambda: 'a turn save' in logs(H).split('pressed Start match')[-1], 360, 'a turn save on the host')
        time.sleep(3)
        press(H, ID_ROOM_RESTART)
        ok &= wait_for(lambda: all('Restarting from the start of the last turn' in chat_text(d) for d in (H, P2)), 20,
                       'every chat: restarting')
        ok &= wait_for(lambda: 'the room keeps its code' in logs(H), 60, "the host's room opens again with its code")
        ok &= wait_for(lambda: logs(H).count('pressed Start match') > starts_before + 1, 150,
                       'everyone back: the match starts again by itself')
        ok &= wait_for(lambda: 'Everyone is back: the match starts again' in chat_text(P2), 20, "Luigi's chat says so")
        log('  host chat:', chat_text(H)[-600:])
        shot(H, 'g7b-1-host-restarted')
        shot(P2, 'g7b-2-luigi-restarted')
        text_h, text_l = logs(H), logs(P2)
        log('  host:', [l.strip()[:160] for l in text_h.splitlines() if 'RESTART' in l or 'save file is' in l or
                         'keeps its code' in l or 'plays on saves' in l][-4:])
        got = [l.split('code ')[1].strip(') \r') for l in text_l.splitlines() if "got the host's save" in l]
        hplay = [l.split('code ')[1].strip(') \r') for l in text_h.splitlines() if 'host plays on saves' in l]
        log("  Luigi got saves:", got, "| the host played on:", hplay)
        ok &= len(got) >= 2 and len(hplay) >= 2 and got[-1] == hplay[-1] and hplay[-1] != hplay[-2]
        ports_ok = 'port 1: Luigi, port 2: Mario' in chat_text(H)
        log('  the same ports after the restart:', ports_ok)
        diffs_before = logs(H).count('DIFFERENT')
        time.sleep(40)
        diffs = logs(H).count('DIFFERENT') - diffs_before
        alive = all(game_pids(d) for d in (H, P2))
        log('  DIFFERENT after the restart:', diffs, '| both running:', alive)
        ok &= diffs == 0 and alive and ports_ok
        kill_all()
        time.sleep(3)
        for q in qs:
            shutil.move(q + '.normal', q)
    if 21 in ROUNDS:
        log('--- round 21: the in-match windows stay with the game window (minimise, restore, move)')
        starts_before = logs(H).count('pressed Start match')
        diffs_at_start = logs(H).count('DIFFERENT')
        clear_invite()
        start(H, ['--host', '0', '--name', NAMES[0]], {'MP3NET_TEST_OV_SHOW': '1'})
        good, code = fresh_invite()
        ok &= good
        start(P2, ['--join', code, '--name', NAMES[1], '--ready'], {'MP3NET_TEST_F6': '8'})
        ok &= wait_for(lambda: 'Everyone is ready' in texts(H), 90, 'host: everyone ready (2 PCs)')
        press(H, ID_ROOM_START)
        ok &= wait_for(lambda: logs(H).count('pressed Start match') > starts_before, 20, 'match started')
        ok &= wait_for(lambda: any(c == 'mp3net_ovbox' for c, _ in our_visible(P2)), 40, "Luigi's F6 box is open")

        def f6_line(text):
            box = game_wins_of_class(P2, 'mp3net_ovbox')[0]
            u32.SendMessageW(u32.GetDlgItem(box, OB_EDIT), 0x000C, 0, ctypes.c_wchar_p(text))
            u32.PostMessageW(box, 0x0111, OB_SEND, 0)
        f6_line('line one')
        ok &= wait_for(lambda: 'Luigi: line one' in overlay_texts(H), 15, "the host's overlay shows Luigi's line")
        fg = u32.GetForegroundWindow()
        pid = wt.DWORD()
        u32.GetWindowThreadProcessId(fg, ctypes.byref(pid))
        # every game whose program isn't the one in front (another program, or the other test game): its windows
        # must not be always-on-top
        behind = [d for d in (H, P2) if pid.value not in game_pids(d)]
        tops = [(d[-2:], c) for d in behind for c, h in our_visible(d)
                if u32.GetWindowLongW(h, -20) & 0x8]  # GWL_EXSTYLE, WS_EX_TOPMOST
        log('  games not in front:', [d[-2:] for d in behind], '| their always-on-top windows:', tops)
        ok &= bool(behind) and not tops
        log('  visible before:', [(d[-2:], c) for d in (H, P2) for c, _ in our_visible(d)])
        gh, gp = game_main_win(H), game_main_win(P2)
        for g in (gh, gp):
            u32.ShowWindow(g, 7)  # SW_SHOWMINNOACTIVE
        ok &= wait_for(lambda: not our_visible(H) and not our_visible(P2), 5, 'both games minimised: none of our '
                       'windows on screen')
        log('  visible while minimised:', [(d[-2:], c) for d in (H, P2) for c, _ in our_visible(d)])
        time.sleep(2)
        for g in (gh, gp):
            u32.ShowWindow(g, 4)  # SW_SHOWNOACTIVATE
        ok &= wait_for(lambda: any(c == 'mp3net_ovbox' for c, _ in our_visible(P2)), 5, "restored: Luigi's F6 box is "
                       'back')
        f6_line('line two')
        ok &= wait_for(lambda: 'Luigi: line two' in overlay_texts(H), 15, "restored: the host's overlay shows lines")
        line = [h for c, h in our_visible(H) if c == 'mp3net_ovline' and 'line two' in wtext(h)][0]
        before = win_rect(line)
        gx = win_rect(gh)
        u32.SetWindowPos(gh, 0, gx[0] + 60, gx[1] + 40, 0, 0, 0x0001 | 0x0004 | 0x0010)  # NOSIZE NOZORDER NOACTIVATE
        ok &= wait_for(lambda: win_rect(line)[:2] == (before[0] + 60, before[1] + 40), 5, "the host's overlay line "
                       'moved with the game window')
        log('  overlay line', before[:2], '->', win_rect(line)[:2])
        shot(H, 'w1-host-game-with-overlay', gh)
        time.sleep(5)
        diffs = logs(H).count('DIFFERENT') - diffs_at_start
        alive = all(game_pids(d) for d in (H, P2))
        log('  DIFFERENT lines on the host:', diffs, '| both running:', alive)
        ok &= diffs == 0 and alive
        kill_all()
        time.sleep(3)
    for rnd, profile in ((4, 'bad_wifi'), (5, 'hell')):
        if rnd not in ROUNDS:
            continue
        log('--- round %d: a match through the chaos relay (%s)' % (rnd, profile))
        info = os.path.join(ROOT, 'chaos-%d.json' % rnd)
        relay = subprocess.Popen([sys.executable, '-I', CHAOS, 'relay', '--target', '127.0.0.1:%d' % HOST_PORT,
                                  '--profile', profile, '--info-file', info,
                                  '--log', os.path.join(ROOT, 'chaos-%d.jsonl' % rnd)],
                                 stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
        helpers.append(relay)
        wait_for(lambda: os.path.exists(info), 20, 'chaos relay up')
        ci = json.load(open(info))
        starts_before = logs(H).count('pressed Start match')
        diffs_before = logs(H).count('DIFFERENT')
        clear_invite()
        start(H, ['--host', '2', '--name', NAMES[0]])
        good, code = fresh_invite()
        ok &= good
        t = time.time()
        start(P2, ['--join', code, '--name', NAMES[1], '--ready'], {'MP3NET_TEST_VIA': '127.0.0.1:%d' % ci['listen']})
        ok &= wait_for(lambda: logs(H).count('pressed Start match') > starts_before, 120, 'joined and started through ' + profile)
        log('  joining took %.0f s' % (time.time() - t))
        shot(H, 'chaos-%s-host' % profile)
        if rnd == 4:
            time.sleep(25)
            log('  cutting the connection for 3 s')
            subprocess.run([sys.executable, '-I', CHAOS, 'call', '--rpc-port', str(ci['rpc']), 'disconnect',
                            '{"duration_ms": 3000}'], capture_output=True)
            time.sleep(25)
        else:
            time.sleep(90)  # (past the board opening, frame ~950 at this delay)
        r = subprocess.run([sys.executable, '-I', CHAOS, 'call', '--rpc-port', str(ci['rpc']), 'stats'],
                           capture_output=True, text=True)
        log('  relay stats:', ' '.join(r.stdout.split())[:400])
        frames = [l for l in logs(H).splitlines() if 'fingerprints compared' in l]
        diffs = logs(H).count('DIFFERENT') - diffs_before
        alive = bool(game_pids(H)) and bool(game_pids(P2))
        log('  host:', frames[-1].strip() if frames else 'no compare line', '| new DIFFERENT lines:', diffs,
            '| both games still running:', alive)
        ok &= diffs == 0 and bool(frames) and alive
        kill_all()
        relay.kill()
        time.sleep(3)
finally:
    kill_all()
    for p in helpers:
        p.kill()
for name, d in zip(NAMES, FOLDERS):
    print('=====', name)
    for line in logs(d).splitlines():
        if 'network:' in line or 'DIFFERENT' in line:
            print('  ', line[:220])
if not os.environ.get('MP3_REHEARSE_KEEP'):
    shutil.rmtree(ROOT, ignore_errors=True)  # (the copies hold a ROM copy)
print('RESULT', 'ok' if ok else 'FAILED')
