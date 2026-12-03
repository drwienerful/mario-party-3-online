r"""Crash catcher for a TEST COPY of the game (crashcatch.py is for the real install): starts the copy under a tiny
debugger and reports C++ exceptions (0xE06D7363: the recomp's own errors, e.g. a game process killed while it is
inside mod code) and access violations, first chance: the exception type and message, and every exe return address
on the stack (map one to a game function with exefunc.py). Moves the game window to the second monitor, unfocused.

python -I crashcatch_copy.py GAME_DIR OUT_DIR SECONDS     (GAME_DIR = a test copy, e.g. D:\Projects\mp3-test\copy2)

Set up the copy's mods.json first (watch.py --keep-mods, or by hand); MP3TEST_* environment variables pass through.
Writes OUT_DIR\cc2.txt; the game is closed after SECONDS. A crash that depends on timing may not happen under the
debugger (the select B back-out crash of 2026-12-01 didn't).
"""
import sys, os, ctypes, struct, time, json
TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
import crashcatch as cc
from crashcatch import k32, wt
GD = sys.argv[1]
EXE = os.path.join(GD, 'MarioParty3Recompiled.exe')
OUT = sys.argv[2]

def exe_size(hp, base):
    hdr = cc.read(hp, base, 0x400)
    pe = struct.unpack_from('<I', hdr, 0x3C)[0]
    return struct.unpack_from('<I', hdr, pe + 24 + 56)[0]

def report(hp, tid, rec, base):
    regs = cc.thread_regs(tid)
    size = exe_size(hp, base)
    lines = ['code %#x addr %#x params %s' % (rec.ExceptionCode, rec.ExceptionAddress or 0,
             [hex(rec.ExceptionInformation[i]) for i in range(rec.NumberParameters)])]
    lines.append('t=%.1f' % (time.time() - T0[0]))
    if rec.ExceptionCode == 0xE06D7363 and rec.NumberParameters >= 4:
        try:
            ti, ib = rec.ExceptionInformation[2], rec.ExceptionInformation[3]
            cta = struct.unpack_from('<i', cc.read(hp, ti + 12, 4))[0]
            n = struct.unpack_from('<i', cc.read(hp, ib + cta, 4))[0]
            for j in range(min(n, 4)):
                ct = struct.unpack_from('<i', cc.read(hp, ib + cta + 4 + 4 * j, 4))[0]
                td = struct.unpack_from('<i', cc.read(hp, ib + ct + 4, 4))[0]
                nm = cc.read(hp, ib + td + 16, 120)
                lines.append('type: %s' % nm.split(bytes(1))[0])
        except Exception as e:
            lines.append('type err %r' % e)
        obj = rec.ExceptionInformation[1]
        raw = cc.read(hp, obj, 32)
        if raw:
            what = struct.unpack_from('<Q', raw, 8)[0]
            s = cc.read(hp, what, 200) if what else None
            lines.append('what: %r' % (s.split(b'\0')[0] if s else None))
            lines.append('obj: ' + raw.hex())
    rsp = regs.get('rsp', 0)
    stk = b''
    for o in range(0, 0x10000, 0x1000):
        b = cc.read(hp, rsp + o, 0x1000)
        if not b: break
        stk += b
    lines.append('rsp %#x read %d size %#x base %#x' % (rsp, len(stk), size, base))
    for i in range(0, len(stk) - 7, 8):
        v = struct.unpack_from('<Q', stk, i)[0]
        if base <= v < base + size:
            lines.append('stack+%#x exe_off %#x' % (i, v - base))
    os.makedirs(OUT, exist_ok=True)
    open(os.path.join(OUT, 'cc2.txt'), 'a').write(chr(10).join(lines) + chr(10) + '----' + chr(10))
    print('\n'.join(lines[:60]), flush=True)

T0 = [time.time()]
def scan(hp):
    out = []
    mbi = cc.MEMORY_BASIC_INFORMATION(); addr = 0
    pats = [b'Failed to find function at', b'No function found for jal', b'Unhandled', b'Fatal error in mod']
    while k32.VirtualQueryEx(hp, ctypes.c_void_p(addr), ctypes.byref(mbi), ctypes.sizeof(mbi)):
        b0, sz = mbi.BaseAddress or 0, mbi.RegionSize
        if mbi.State == cc.MEM_COMMIT and (mbi.Protect & cc.PAGE_READABLE) and mbi.Type == 0x20000 and sz < 0x4000000:
            for o in range(0, sz, 0x100000):
                d = cc.read(hp, b0 + o, min(0x100000, sz - o))
                if not d: continue
                for pt in pats:
                    i = d.find(pt)
                    while i >= 0 and len(out) < 30:
                        out.append('mem: %r' % d[i:i + 120].split(bytes(1))[0])
                        i = d.find(pt, i + 1)
        addr = b0 + sz
        if addr >= 0x7FFFFFFFFFFF: break
    return out
moved = [False]
u32 = ctypes.WinDLL('user32')
def move_side(pid):
    """The game window onto the second monitor (right of the main one here), not activated."""
    hit = []
    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def cb(h, _):
        p = wt.DWORD()
        u32.GetWindowThreadProcessId(h, ctypes.byref(p))
        if p.value == pid and u32.IsWindowVisible(h):
            hit.append(h)
        return True
    u32.EnumWindows(cb, 0)
    for h in hit:
        u32.SetWindowPos(h, None, 2600, 200, 0, 0, 0x0001 | 0x0004 | 0x0010)
    return bool(hit)
def main():
    si = cc.STARTUPINFO(); si.cb = ctypes.sizeof(si); si.dwFlags = 1; si.wShowWindow = 4
    pi = cc.PROCESS_INFORMATION()
    cmd = '"%s" --boot --window 640x480' % EXE
    if not k32.CreateProcessW(EXE, cmd, None, None, False, cc.DEBUG_ONLY_THIS_PROCESS, None, GD,
                              ctypes.byref(si), ctypes.byref(pi)):
        sys.exit('start failed %d' % ctypes.get_last_error())
    ev = cc.DEBUG_EVENT(); base = None; seen = 0; t0 = time.time()
    while True:
        if not k32.WaitForDebugEvent(ctypes.byref(ev), 1000):
            if not moved[0]:
                moved[0] = move_side(pi.dwProcessId)
            if time.time() - t0 > float(sys.argv[3]):
                k32.TerminateProcess(pi.hProcess, 1)
            continue
        status = cc.DBG_CONTINUE
        code = ev.dwDebugEventCode
        if code == cc.EXCEPTION_DEBUG_EVENT:
            info = cc.EXCEPTION_DEBUG_INFO.from_buffer_copy(bytes(ev.u)[:ctypes.sizeof(cc.EXCEPTION_DEBUG_INFO)])
            rec = info.ExceptionRecord
            if rec.ExceptionCode not in (0x80000003, 0x4000001F):
                status = cc.DBG_EXCEPTION_NOT_HANDLED
            if rec.ExceptionCode in (0xE06D7363, 0xC0000005) and info.dwFirstChance and seen < 12:
                seen += 1
                report(pi.hProcess, ev.dwThreadId, rec, base)
        elif code == cc.CREATE_PROCESS_DEBUG_EVENT:
            h = ctypes.c_void_p.from_buffer_copy(bytes(ev.u)[:8]).value
            if h: k32.CloseHandle(wt.HANDLE(h))
            base = ctypes.c_void_p.from_buffer_copy(bytes(ev.u)[24:32]).value
        elif code == cc.LOAD_DLL_DEBUG_EVENT:
            h = ctypes.c_void_p.from_buffer_copy(bytes(ev.u)[:8]).value
            if h: k32.CloseHandle(wt.HANDLE(h))
        elif code == cc.EXIT_PROCESS_DEBUG_EVENT:
            print('exit'); k32.ContinueDebugEvent(ev.dwProcessId, ev.dwThreadId, status); break
        k32.ContinueDebugEvent(ev.dwProcessId, ev.dwThreadId, status)
main()
