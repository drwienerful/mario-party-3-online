"""Let the game play itself and record the window, so animations can be checked without anyone at the controls.

python -I watch.py [SECONDS=120] [--every MS=200] [--out DIR] [--keep-mods] [--menu | --setup] [--dump-at T1,T2] [--sndlog]
                   [--stop-after-inst N]  (stop when the minigame rules screen opens the Nth time)
                   [--size WxH]  (the game window's size; default 640x480)
                   [--stop-after-games N]  (stop when a minigame starts for the N+1th time: a quick_start -Direct
                   list of N minigames is done and its last one would repeat; counts Game Guy games and duels too,
                   which have no rules screen)

1. Backs up the recomp's mods.json and turns on: mp3_unlock_all, mp3_costume_swap, mp3_quick_start_watch (Quick
   Start with every player a computer) and turns mp3_quick_start off. Restores mods.json at the end
   (--keep-mods leaves it as set). With --menu: mp3_menu_bot (scripted button presses, mods/menu_bot) instead of
   quick_start_watch, so the game goes through its real menus. With --setup: menu_bot plus quick_start_watch built
   with build.ps1 -Watch -Setup, which opens the party setup / character select straight after the boot logo.
   --dump-at T1,T2,...: also save all of N64 RAM (rdram-T.bin, host word order) at those seconds. Game memory: keep
   it out of git. With --sndlog also modmem-T.bin: 512 KiB of the mods' own memory around the log (test buffers).
   --sndlog: write every sound the game starts to sndlog.txt (time, frame, screen, sound number) and every picture
   it loads ('pic folder:file') or decodes ('file folder:file', named from the ROM's directory); needs
   quick_start_watch (its watch build keeps the log).
2. Starts the game with --boot (skips the launcher) in a 640x480 window, logs screen (overlay) changes like
   memwatch.py (history entry) and the running overlay (`running`, e.g. each minigame), and grabs the window every MS milliseconds for SECONDS seconds.
3. Closes the game and writes OUT/frames/NNNN.png (full size) and OUT/sheet_NN.png (4x4 frames each, a yellow bar
   on top of each frame = time since start, overlay number at the bar's end) plus OUT/log.txt and OUT/game.log
   (the game's console output).
Default OUT: D:\\Projects\\mp3-crashes\\watch-<time> (screenshots of the game: keep them out of git).

Netplay testing: --game-dir DIR runs a portable test copy of the game (tools/np_testcopy.py; its mods.json is in
DIR) instead of the real install; --also a,b turns on more mods (e.g. mp3_netplay); --only a,b turns on exactly
those mods and turns every other one off; --off a,b turns those off. The game is started with
MP3NET_LOG=OUT, so the netplay DLL writes its digest file there.
"""
import ctypes, ctypes.wintypes as wt, json, os, shutil, struct, subprocess, sys, time, zlib
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from crashcatch import k32, read, find_rdram, GAME_EXE, GAME_DIR, RDRAM_SIZE
from memwatch import current_ovl, ovl_names, n64
OMOVL = 0x800CE200  # omovl, the overlay running now

u32 = ctypes.WinDLL('user32', use_last_error=True)
g32 = ctypes.WinDLL('gdi32', use_last_error=True)
MODS_JSON = os.path.join(os.environ['LOCALAPPDATA'], 'MarioParty3Recompiled', 'mods.json')
WANT_ON = ['mp3_unlock_all', 'mp3_costume_swap', 'mp3_quick_start_watch']
WANT_OFF = ['mp3_quick_start', 'mp3_costume_swap_luigi_test']


def png(path, w, h, rgb):
    raw = b''.join(b'\0' + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))
    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
                           chunk(b'IDAT', zlib.compress(raw, 3)) + chunk(b'IEND', b''))


_romfiles = None
def rom_file(src):
    """A DecodeData source address (file's ROM address + 8) as 'folder:file', from the player's ROM's directory."""
    global _romfiles
    if _romfiles is None:
        _romfiles = {}
        try:
            rom = open(os.path.join(GAME_DIR, 'Mario Party 3 (U) [!].z64'), 'rb').read()
            be = lambda o: struct.unpack('>I', rom[o:o + 4])[0]
            fs = 0x557E20
            for d in range(be(fs)):
                do = fs + be(fs + 4 + 4 * d)
                for f in range(be(do)):
                    _romfiles[do + be(do + 4 + 4 * f) + 8] = '%02x:%03x' % (d, f)
        except OSError:
            pass
    return _romfiles.get(src, '@%#x' % src)


def find_window(pid):
    found = []
    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def cb(hwnd, _):
        p = wt.DWORD()
        u32.GetWindowThreadProcessId(hwnd, ctypes.byref(p))
        if p.value == pid and u32.IsWindowVisible(hwnd):
            r = wt.RECT()
            u32.GetClientRect(hwnd, ctypes.byref(r))
            found.append((r.right * r.bottom, hwnd))
        return True
    u32.EnumWindows(cb, 0)
    return max(found)[1] if found else None


def to_side_monitor(hwnd):
    """Moves the game window onto a monitor other than the main one (if there is one), without activating it, so
    test runs stay out of the way of whoever is using the main screen."""
    mons = []
    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HMONITOR, wt.HDC, ctypes.POINTER(wt.RECT), wt.LPARAM)
    def cb(hm, hdc, rc, _):
        r = rc.contents
        mons.append((r.left, r.top, r.right, r.bottom))
        return True
    u32.EnumDisplayMonitors(None, None, cb, 0)
    side = [m for m in mons if not (m[0] <= 0 < m[2] and m[1] <= 0 < m[3])]  # the main monitor holds (0, 0)
    if side:
        x, y = side[0][0] + 40, side[0][1] + 40
        u32.SetWindowPos(hwnd, None, x, y, 0, 0, 0x0001 | 0x0004 | 0x0010)  # NOSIZE | NOZORDER | NOACTIVATE


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [('biSize', wt.DWORD), ('biWidth', wt.LONG), ('biHeight', wt.LONG), ('biPlanes', wt.WORD),
                ('biBitCount', wt.WORD), ('biCompression', wt.DWORD), ('biSizeImage', wt.DWORD),
                ('biXPelsPerMeter', wt.LONG), ('biYPelsPerMeter', wt.LONG), ('biClrUsed', wt.DWORD),
                ('biClrImportant', wt.DWORD)]


def grab(hwnd, half=True):
    """Client area as (w, h, RGB bytes), half size unless half=False, via PrintWindow (works for GPU-drawn windows on Win 8.1+)."""
    r = wt.RECT()
    u32.GetClientRect(hwnd, ctypes.byref(r))
    w, h = r.right, r.bottom
    if w <= 0 or h <= 0:
        return None
    wdc = u32.GetDC(hwnd)
    mdc = g32.CreateCompatibleDC(wdc)
    bmp = g32.CreateCompatibleBitmap(wdc, w, h)
    g32.SelectObject(mdc, bmp)
    u32.PrintWindow(hwnd, mdc, 3)  # PW_CLIENTONLY | PW_RENDERFULLCONTENT
    bi = BITMAPINFOHEADER(ctypes.sizeof(BITMAPINFOHEADER), w, -h, 1, 32, 0, 0, 0, 0, 0, 0)
    buf = ctypes.create_string_buffer(w * h * 4)
    g32.GetDIBits(mdc, bmp, 0, h, buf, ctypes.byref(bi), 0)
    g32.DeleteObject(bmp); g32.DeleteDC(mdc); u32.ReleaseDC(hwnd, wdc)
    src = buf.raw
    if not half:
        out = bytearray(w * h * 3)
        out[0::3], out[1::3], out[2::3] = src[2::4], src[1::4], src[0::4]
        return w, h, bytes(out)
    hw, hh = w // 2, h // 2
    out = bytearray(hw * hh * 3)
    for y in range(hh):
        row = src[(2 * y) * w * 4:(2 * y + 1) * w * 4]
        o = y * hw * 3
        out[o:o + hw * 3:3] = row[2::8][:hw]
        out[o + 1:o + hw * 3:3] = row[1::8][:hw]
        out[o + 2:o + hw * 3:3] = row[0::8][:hw]
    return hw, hh, bytes(out)


def sheets(frames, out):
    """frames: list of (t, ovl, w, h, rgb). 4x4 per sheet; a yellow bar on top shows time, length = t mod 60 s."""
    for s in range(0, len(frames), 16):
        group = frames[s:s + 16]
        w, h = group[0][2], group[0][3]
        W, H = w * 4, (h + 6) * 4
        img = bytearray(W * H * 3)
        for k, (t, ovl, fw, fh, rgb) in enumerate(group):
            if (fw, fh) != (w, h):
                continue
            ox, oy = (k % 4) * w, (k // 4) * (h + 6)
            bar = int(w * min(t % 60, 60) / 60)
            for y in range(4):
                for x in range(bar):
                    p = ((oy + y) * W + ox + x) * 3
                    img[p:p + 3] = b'\xff\xe0\x30'
            for y in range(h):
                p = ((oy + 6 + y) * W + ox) * 3
                img[p:p + w * 3] = rgb[y * w * 3:(y + 1) * w * 3]
        png(os.path.join(out, 'sheet_%02d.png' % (s // 16)), W, H, bytes(img))


SNDLOG_MAGIC = struct.pack('<II', 0x534E444C, 0x4F472121)


def find_sndlog(hp, rdram):
    """quick_start's watch build keeps a sound log in mod memory (past the game's 8 MB): find its marker words."""
    for off in range(0, 0x10000000, 0x100000):
        chunk = read(hp, rdram + off, 0x100000)
        if chunk:
            i = chunk.find(SNDLOG_MAGIC)
            if i >= 0 and i % 4 == 0:
                return rdram + off + i
    return None


def main():
    args = sys.argv[1:]
    secs = float(args[0]) if args and not args[0].startswith('--') else 120
    every = int(args[args.index('--every') + 1]) / 1000 if '--every' in args else 0.2
    out = args[args.index('--out') + 1] if '--out' in args else os.path.join(
        r'D:\Projects\mp3-crashes', 'watch-' + time.strftime('%Y%m%d-%H%M%S'))
    os.makedirs(os.path.join(out, 'frames'), exist_ok=True)
    log = open(os.path.join(out, 'log.txt'), 'w')
    def say(*a):
        line = ' '.join(str(x) for x in a)
        print(line, flush=True); log.write(line + '\n'); log.flush()

    global GAME_EXE, GAME_DIR, MODS_JSON
    if '--game-dir' in args:
        GAME_DIR = os.path.abspath(args[args.index('--game-dir') + 1])
        GAME_EXE = os.path.join(GAME_DIR, 'MarioParty3Recompiled.exe')
        MODS_JSON = os.path.join(GAME_DIR, 'mods.json')
    backup = MODS_JSON + '.watch-backup'
    shutil.copyfile(MODS_JSON, backup)
    cfg = json.load(open(MODS_JSON))
    want_on, want_off = WANT_ON, WANT_OFF
    if '--menu' in args:
        want_on = ['mp3_unlock_all', 'mp3_costume_swap', 'mp3_menu_bot']
        want_off = WANT_OFF + ['mp3_quick_start_watch']
    if '--setup' in args:
        want_on = ['mp3_unlock_all', 'mp3_costume_swap', 'mp3_menu_bot', 'mp3_quick_start_watch']
    if '--also' in args:
        want_on = want_on + [m for m in args[args.index('--also') + 1].split(',') if m]
    if '--only' in args:  # exactly these mods on, every other one off
        want_on = [m for m in args[args.index('--only') + 1].split(',') if m]
        want_off = [m for m in cfg['enabled_mods'] if m not in want_on]
    if '--off' in args:  # these mods off (after --also / --only)
        off = [m for m in args[args.index('--off') + 1].split(',') if m]
        want_on = [m for m in want_on if m not in off]
        want_off = want_off + off
    cfg['enabled_mods'] = [m for m in cfg['enabled_mods'] if m not in want_off]
    for m in want_on:
        if m not in cfg['enabled_mods']:
            cfg['enabled_mods'].append(m)
        if m not in cfg['mod_order']:
            cfg['mod_order'].append(m)
    json.dump(cfg, open(MODS_JSON, 'w'), indent=4)
    say('mods on:', cfg['enabled_mods'])

    names = ovl_names()
    gamelog = open(os.path.join(out, 'game.log'), 'w')  # the game's own console output (errors before an exit)
    # Test games: no controller unless their window is in front (the user works on this PC meanwhile; the game
    # itself asks SDL for background input, and SDL lets this environment setting win), and muted in test copies.
    env = dict(os.environ, MP3NET_LOG=os.path.abspath(out), SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS='0')
    if os.path.exists(os.path.join(GAME_DIR, 'portable.txt')) and not os.environ.get('MP3TEST_SOUND'):
        json.dump({'main_volume': 0}, open(os.path.join(GAME_DIR, 'sound.json'), 'w'), indent=4)
    si = subprocess.STARTUPINFO()
    si.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    si.wShowWindow = 4  # SW_SHOWNOACTIVATE: don't take the focus from whatever the user is doing
    size = args[args.index('--size') + 1] if '--size' in args else '640x480'
    proc = subprocess.Popen([GAME_EXE, '--boot', '--window', size], cwd=GAME_DIR, stdout=gamelog,
                            stderr=subprocess.STDOUT, env=env, startupinfo=si)
    hp = k32.OpenProcess(0x0410, False, proc.pid)
    frames, t0, rdram, hwnd, last, last_run = [], time.time(), None, None, None, None
    stop_inst = int(args[args.index('--stop-after-inst') + 1]) if '--stop-after-inst' in args else 0
    stop_games = int(args[args.index('--stop-after-games') + 1]) if '--stop-after-games' in args else 0
    inst_seen = games_seen = 0
    sndlog = open(os.path.join(out, 'sndlog.txt'), 'w') if '--sndlog' in args else None
    snd_at, snd_seen = None, 0
    dumps = sorted(float(x) for x in args[args.index('--dump-at') + 1].split(',')) if '--dump-at' in args else []
    try:
        while proc.poll() is None and time.time() - t0 < secs:
            t = time.time() - t0
            if rdram is None:
                rdram = find_rdram(hp)
            ovl = None
            if rdram:
                cur = current_ovl(hp, rdram)
                if cur:
                    ovl = cur[0]
                    if cur != last:
                        say('%6.1fs  overlay %#04x %s event %d' % (t, cur[0], names[cur[0]] if cur[0] < len(names) else '?', cur[1]))
                        last = cur
                # The running overlay (omovl, s32): screens entered with omOvlGotoEx (e.g. the minigame after its
                # rules screen) change it without changing the history entry above.
                run = n64(hp, rdram, OMOVL, 4)
                if run:
                    r = struct.unpack('>i', run)[0]
                    if r != last_run:
                        say('%6.1fs  running %#04x %s' % (t, r, names[r] if 0 <= r < len(names) else '?'))
                        last_run = r
                        if 0x01 <= r <= 0x46:  # a minigame overlay
                            games_seen += 1
                            if stop_games and games_seen > stop_games:
                                say('%6.1fs  minigame #%d: list of %d done, stopping' % (t, games_seen, stop_games))
                                break
                        if r == 0x70:
                            inst_seen += 1
                            if stop_inst and inst_seen >= stop_inst:
                                say('%6.1fs  rules screen #%d: list done, stopping' % (t, inst_seen))
                                break
            if rdram and sndlog is not None:
                if snd_at is None and t > 3:
                    snd_at = find_sndlog(hp, rdram)
                    if snd_at:
                        say('%6.1fs  sound log at rdram+%#x' % (t, snd_at - rdram))
                if snd_at:
                    hdr = read(hp, snd_at + 8, 8)
                    if hdr:
                        cnt, size = struct.unpack('<II', hdr)
                        if cnt - snd_seen > size:
                            snd_seen = cnt - size
                        if cnt > snd_seen:
                            raw = read(hp, snd_at + 16, 4 * size)
                            if raw:
                                ids = struct.unpack('<%dI' % size, raw)
                                for k in range(snd_seen, cnt):
                                    v = ids[k % size]
                                    what = ('pic %02x:%03x' % ((v >> 16) & 0x7FFF, v & 0xFFFF)) if v & 0x80000000 \
                                        else ('file %s' % rom_file(v & 0x3FFFFFF)) if v & 0x40000000 else '%#05x' % v
                                    sndlog.write('%7.2f %04d %#04x %s\n' % (t, len(frames), ovl if ovl is not None else -1,
                                                                           what))
                                sndlog.flush()
                                snd_seen = cnt
            if rdram and dumps and t >= dumps[0]:
                data = read(hp, rdram, RDRAM_SIZE)
                if data:
                    open(os.path.join(out, 'rdram-%03d.bin' % int(dumps[0])), 'wb').write(data)
                    say('%6.1fs  saved rdram-%03d.bin' % (t, int(dumps[0])))
                if snd_at:  # the mod's own memory (the log's neighbourhood: test buffers of the watch build)
                    mod = read(hp, snd_at - 0x40000, 0x80000)
                    if mod:
                        open(os.path.join(out, 'modmem-%03d.bin' % int(dumps[0])), 'wb').write(mod)
                dumps.pop(0)
            if hwnd is None:
                hwnd = find_window(proc.pid)
                if hwnd:
                    to_side_monitor(hwnd)
            if hwnd:
                g = grab(hwnd, half=False)
                if g:
                    png(os.path.join(out, 'frames', '%04d.png' % len(frames)), *g)
                    w, h, rgb = g
                    small = bytearray((w // 2) * (h // 2) * 3)
                    for y in range(h // 2):
                        r = rgb[2 * y * w * 3:(2 * y + 1) * w * 3]
                        o = y * (w // 2) * 3
                        small[o:o + (w // 2) * 3:3] = r[0::6][:w // 2]
                        small[o + 1:o + (w // 2) * 3:3] = r[1::6][:w // 2]
                        small[o + 2:o + (w // 2) * 3:3] = r[2::6][:w // 2]
                    frames.append((t, ovl, w // 2, h // 2, bytes(small)))
            time.sleep(max(0, every - (time.time() - t0 - t)))
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(10)
            except subprocess.TimeoutExpired:
                proc.kill()
        if '--keep-mods' not in args:
            shutil.copyfile(backup, MODS_JSON)
            say('mods.json restored')
    if proc.returncode is not None:
        say('game exit code %s' % proc.returncode)
    say('%d frames' % len(frames))
    if frames:
        sheets(frames, out)
    say('saved in', out)


if __name__ == '__main__':
    main()
