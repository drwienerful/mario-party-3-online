"""Record the running test copies' game windows side by side into an .mp4 (for showing online play).

python -I np_record.py OUT.mp4 [SECONDS=60] [--fps 30] [--wait 120] [--folders A,B]

Pictures come only from the games' own windows (PrintWindow: each window draws itself), never from the screen, so
nothing else on the monitor can end up in the video. Finds MarioParty3Recompiled.exe processes running from the
given test-copy folders (default D:\\Projects\\mp3-netplay-test\\A and B, np_test.py's copies), waits until both
have a window, then records. Encoding: ffmpeg (FFMPEG env var, else ShareX's or Krita's copy, else PATH), H.264.
No sound (the games' sound isn't captured).
"""
import ctypes, os, shutil, subprocess, sys, time
from ctypes import wintypes as wt

u32, g32 = ctypes.windll.user32, ctypes.windll.gdi32
u32.SetProcessDPIAware()
GAP = 8
BLACK = bytes((0, 0, 0, 255))
GREY = bytes((24, 24, 24, 255))


def ffmpeg_exe():
    for p in (os.environ.get('FFMPEG'), r'C:\Program Files\ShareX\ffmpeg.exe', r'C:\Program Files\Krita (x64)\bin\ffmpeg.exe',
              shutil.which('ffmpeg')):
        if p and os.path.exists(p):
            return p
    raise SystemExit('ffmpeg not found: set FFMPEG to ffmpeg.exe')


def pids_by_folder(folders):
    out = subprocess.run(['powershell', '-NoProfile', '-Command',
                          "Get-CimInstance Win32_Process -Filter \"Name='MarioParty3Recompiled.exe'\" | "
                          "ForEach-Object { \"$($_.ProcessId)|$($_.ExecutablePath)\" }"], capture_output=True, text=True).stdout
    res = []
    for f in folders:
        exe = os.path.join(f, 'MarioParty3Recompiled.exe').lower()
        res.append([int(l.split('|')[0]) for l in out.splitlines() if '|' in l and l.split('|', 1)[1].lower() == exe])
    return res


def game_window(pids):
    best = []

    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def cb(h, _):
        pid = wt.DWORD()
        u32.GetWindowThreadProcessId(h, ctypes.byref(pid))
        if pid.value in pids and u32.IsWindowVisible(h):
            r = wt.RECT()
            u32.GetClientRect(h, ctypes.byref(r))
            best.append((r.right * r.bottom, h))
        return True
    u32.EnumWindows(cb, 0)
    return max(best)[1] if best else None


class BIH(ctypes.Structure):
    _fields_ = [('biSize', wt.DWORD), ('biWidth', wt.LONG), ('biHeight', wt.LONG), ('biPlanes', wt.WORD),
                ('biBitCount', wt.WORD), ('biCompression', wt.DWORD), ('biSizeImage', wt.DWORD),
                ('biXPelsPerMeter', wt.LONG), ('biYPelsPerMeter', wt.LONG), ('biClrUsed', wt.DWORD),
                ('biClrImportant', wt.DWORD)]


def grab_rows(hwnd, w, hh):
    """The window's client area as hh rows of w BGRA pixels. Same capture as watch.py's grab(): PrintWindow
    (PW_CLIENTONLY | PW_RENDERFULLCONTENT) into a fresh client DC and bitmap each time."""
    r = wt.RECT()
    u32.GetClientRect(hwnd, ctypes.byref(r))
    cw, ch = r.right, r.bottom
    blank = BLACK * w
    if cw <= 0 or ch <= 0:
        return [blank] * hh
    wdc = u32.GetDC(hwnd)
    mdc = g32.CreateCompatibleDC(wdc)
    bmp = g32.CreateCompatibleBitmap(wdc, cw, ch)
    g32.SelectObject(mdc, bmp)
    u32.PrintWindow(hwnd, mdc, 3)
    bi = BIH(ctypes.sizeof(BIH), cw, -ch, 1, 32, 0, 0, 0, 0, 0, 0)
    buf = ctypes.create_string_buffer(cw * ch * 4)
    g32.GetDIBits(mdc, bmp, 0, ch, buf, ctypes.byref(bi), 0)
    g32.DeleteObject(bmp)
    g32.DeleteDC(mdc)
    u32.ReleaseDC(hwnd, wdc)
    raw = buf.raw
    rows = []
    for y in range(hh):
        if y < ch:
            row = raw[y * cw * 4:y * cw * 4 + min(cw, w) * 4]
            rows.append(row + blank[len(row):])
        else:
            rows.append(blank)
    return rows


def main():
    args = sys.argv[1:]
    opt = lambda k, d: args[args.index(k) + 1] if k in args else d
    pos = [a for i, a in enumerate(args) if not a.startswith('--') and (i == 0 or not args[i - 1].startswith('--'))]
    out = pos[0]
    secs = float(pos[1]) if len(pos) > 1 else 60
    fps = int(opt('--fps', '30'))
    folders = opt('--folders', r'D:\Projects\mp3-netplay-test\A,D:\Projects\mp3-netplay-test\B').split(',')
    t0 = time.time()
    wins = []
    while time.time() - t0 < float(opt('--wait', '120')):
        wins = [game_window(p) for p in pids_by_folder(folders)]
        if wins and all(wins):
            break
        time.sleep(1)
    if not wins or not all(wins):
        raise SystemExit('the game windows did not appear')
    time.sleep(1)
    w, hh = 0, 0
    for h in wins:
        r = wt.RECT()
        u32.GetClientRect(h, ctypes.byref(r))
        w, hh = max(w, r.right), max(hh, r.bottom)
    w -= w % 2
    hh -= hh % 2
    total_w = w * len(wins) + GAP * (len(wins) - 1)
    gap = GREY * GAP
    ff = subprocess.Popen([ffmpeg_exe(), '-hide_banner', '-loglevel', 'error', '-y', '-f', 'rawvideo', '-pix_fmt', 'bgra',
                           '-s', '%dx%d' % (total_w, hh), '-r', str(fps), '-i', '-', '-c:v', 'libx264', '-preset', 'veryfast',
                           '-crf', '18', '-pix_fmt', 'yuv420p', '-movflags', '+faststart', out], stdin=subprocess.PIPE)
    n, start = 0, time.time()
    print('recording %d window(s), %dx%d, %d s' % (len(wins), total_w, hh, secs), flush=True)
    while time.time() - start < secs:
        due = int((time.time() - start) * fps) + 1  # frames that should exist by now (real time kept)
        if not all(u32.IsWindow(h) for h in wins):
            break
        parts = [grab_rows(h, w, hh) for h in wins]
        frame = b''.join(gap.join(p[y] for p in parts) for y in range(hh))
        while n < due:
            ff.stdin.write(frame)
            n += 1
    ff.stdin.close()
    ff.wait()
    print('saved %s: %d frames (%.1f s)' % (out, n, n / fps))


if __name__ == '__main__':
    main()
