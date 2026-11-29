"""Start Mario Party 3: Recompiled under a tiny debugger and save the N64 state when it crashes.

Usage: python -I crashcatch.py [OUT_DIR] [--boot]   (default D:\\Projects\\mp3-crashes; --boot skips the launcher,
       with whatever mods.json turns on; watch.py --keep-mods leaves the watch set on)

Windows only, standard library only (ctypes + kernel32). It runs the game normally; play as usual. On a crash
(an access violation the game does not handle) it writes, into OUT_DIR/<timestamp>/:
  - info.json: exception address/code, the faulting thread's x64 registers, where RDRAM was found
  - rdram.bin: the N64's 8 MB of RAM as the recomp holds it (32-bit words in host byte order), from 0x80000000
  - regs/<reg>.bin: 4 KB at each register value that points at readable memory (to find the recomp_context)
The dump holds game memory (ROM-derived): keep it out of any mod source or git.
"""
import ctypes, ctypes.wintypes as wt, json, os, struct, sys, time

GAME_DIR = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
GAME_EXE = os.path.join(GAME_DIR, 'MarioParty3Recompiled.exe')
ROM = os.path.join(GAME_DIR, 'Mario Party 3 (U) [!].z64')
_args = [a for a in sys.argv[1:] if not a.startswith('--')]
OUT = _args[0] if _args else r'D:\Projects\mp3-crashes'
RDRAM_SIZE = 8 * 1024 * 1024
IMAGE = [None]  # the game exe's load address (CREATE_PROCESS_DEBUG_EVENT)

k32 = ctypes.WinDLL('kernel32', use_last_error=True)
DEBUG_ONLY_THIS_PROCESS = 0x2
EXCEPTION_DEBUG_EVENT, CREATE_PROCESS_DEBUG_EVENT, EXIT_PROCESS_DEBUG_EVENT, LOAD_DLL_DEBUG_EVENT = 1, 3, 5, 6
DBG_CONTINUE, DBG_EXCEPTION_NOT_HANDLED = 0x00010002, 0x80010001
EXCEPTION_ACCESS_VIOLATION = 0xC0000005
MEM_COMMIT = 0x1000
PAGE_READABLE = 0x02 | 0x04 | 0x08 | 0x20 | 0x40 | 0x80


class STARTUPINFO(ctypes.Structure):
    _fields_ = [('cb', wt.DWORD), ('lpReserved', wt.LPWSTR), ('lpDesktop', wt.LPWSTR), ('lpTitle', wt.LPWSTR),
                ('dwX', wt.DWORD), ('dwY', wt.DWORD), ('dwXSize', wt.DWORD), ('dwYSize', wt.DWORD),
                ('dwXCountChars', wt.DWORD), ('dwYCountChars', wt.DWORD), ('dwFillAttribute', wt.DWORD),
                ('dwFlags', wt.DWORD), ('wShowWindow', wt.WORD), ('cbReserved2', wt.WORD),
                ('lpReserved2', ctypes.c_void_p), ('hStdInput', wt.HANDLE), ('hStdOutput', wt.HANDLE),
                ('hStdError', wt.HANDLE)]


class PROCESS_INFORMATION(ctypes.Structure):
    _fields_ = [('hProcess', wt.HANDLE), ('hThread', wt.HANDLE), ('dwProcessId', wt.DWORD), ('dwThreadId', wt.DWORD)]


class EXCEPTION_RECORD(ctypes.Structure):
    _fields_ = [('ExceptionCode', wt.DWORD), ('ExceptionFlags', wt.DWORD), ('ExceptionRecord', ctypes.c_void_p),
                ('ExceptionAddress', ctypes.c_void_p), ('NumberParameters', wt.DWORD),
                ('ExceptionInformation', ctypes.c_ulonglong * 15)]


class EXCEPTION_DEBUG_INFO(ctypes.Structure):
    _fields_ = [('ExceptionRecord', EXCEPTION_RECORD), ('dwFirstChance', wt.DWORD)]


class DEBUG_EVENT(ctypes.Structure):
    _fields_ = [('dwDebugEventCode', wt.DWORD), ('dwProcessId', wt.DWORD), ('dwThreadId', wt.DWORD),
                ('pad', wt.DWORD), ('u', ctypes.c_byte * 160)]  # the union is 8-aligned at offset 16 on x64


class MEMORY_BASIC_INFORMATION(ctypes.Structure):
    _fields_ = [('BaseAddress', ctypes.c_void_p), ('AllocationBase', ctypes.c_void_p), ('AllocationProtect', wt.DWORD),
                ('PartitionId', wt.WORD), ('RegionSize', ctypes.c_size_t), ('State', wt.DWORD),
                ('Protect', wt.DWORD), ('Type', wt.DWORD)]


k32.VirtualQueryEx.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.POINTER(MEMORY_BASIC_INFORMATION), ctypes.c_size_t]
k32.VirtualQueryEx.restype = ctypes.c_size_t
k32.ReadProcessMemory.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t,
                                  ctypes.POINTER(ctypes.c_size_t)]
k32.OpenThread.restype = wt.HANDLE
k32.GetThreadContext.argtypes = [wt.HANDLE, ctypes.c_void_p]

# x64 CONTEXT: 1232 bytes, 16-byte aligned. Offsets of the fields used.
CTX_SIZE, CTX_FLAGS_OFF, CONTEXT_FULL = 1232, 0x30, 0x10000B
REG_OFFS = {'rax': 0x78, 'rcx': 0x80, 'rdx': 0x88, 'rbx': 0x90, 'rsp': 0x98, 'rbp': 0xA0, 'rsi': 0xA8, 'rdi': 0xB0,
            'r8': 0xB8, 'r9': 0xC0, 'r10': 0xC8, 'r11': 0xD0, 'r12': 0xD8, 'r13': 0xE0, 'r14': 0xE8, 'r15': 0xF0,
            'rip': 0xF8}


def read(hp, addr, size):
    buf = ctypes.create_string_buffer(size)
    got = ctypes.c_size_t(0)
    if not k32.ReadProcessMemory(hp, ctypes.c_void_p(addr), buf, size, ctypes.byref(got)):
        return None
    return buf.raw[:got.value]


def thread_regs(tid):
    ht = k32.OpenThread(0x1FFFFF, False, tid)
    raw = (ctypes.c_byte * (CTX_SIZE + 16))()
    base = (ctypes.addressof(raw) + 15) & ~15
    ctypes.c_uint32.from_address(base + CTX_FLAGS_OFF).value = CONTEXT_FULL
    ok = k32.GetThreadContext(ht, ctypes.c_void_p(base))
    k32.CloseHandle(ht)
    if not ok:
        return {}
    return {r: ctypes.c_uint64.from_address(base + o).value for r, o in REG_OFFS.items()}


def find_rdram(hp):
    """RDRAM holds the game's main code at 0x80000400 (ROM 0x1000) as host-order (little-endian) 32-bit words."""
    rom = open(ROM, 'rb').read(0x1040)
    pattern = b''.join(rom[i:i + 4][::-1] for i in range(0x1000, 0x1020, 4))
    mbi = MEMORY_BASIC_INFORMATION()
    addr = 0
    while k32.VirtualQueryEx(hp, ctypes.c_void_p(addr), ctypes.byref(mbi), ctypes.sizeof(mbi)):
        base, size = mbi.BaseAddress or 0, mbi.RegionSize
        if mbi.State == MEM_COMMIT and (mbi.Protect & PAGE_READABLE) and size >= 0x1000:
            head = read(hp, base, min(size, 0x10000))
            if head:
                i = head.find(pattern)
                if i >= 0 and (i - 0x400) % 4 == 0 and i >= 0x400:
                    return base + i - 0x400
        addr = base + size
        if addr >= 0x7FFFFFFFFFFF:
            break
    return None


def save_crash(hp, tid, rec):
    stamp = time.strftime('%Y%m%d-%H%M%S')
    out = os.path.join(OUT, stamp)
    os.makedirs(os.path.join(out, 'regs'), exist_ok=True)
    regs = thread_regs(tid)
    rdram = find_rdram(hp)
    info = {'exception_code': hex(rec.ExceptionCode), 'exception_address': hex(rec.ExceptionAddress or 0),
            'exe_base': hex(IMAGE[0] or 0), 'exe_offset': hex((rec.ExceptionAddress or 0) - (IMAGE[0] or 0)),
            'access': [hex(rec.ExceptionInformation[i]) for i in range(rec.NumberParameters)],
            'regs': {r: hex(v) for r, v in regs.items()}, 'rdram_host_base': hex(rdram) if rdram else None}
    for r, v in regs.items():
        blob = read(hp, v, 0x1000) if v > 0x10000 else None
        if blob:
            open(os.path.join(out, 'regs', r + '.bin'), 'wb').write(blob)
    if rdram:
        data = bytearray()
        for off in range(0, RDRAM_SIZE, 0x10000):
            data += read(hp, rdram + off, 0x10000) or bytes(0x10000)
        open(os.path.join(out, 'rdram.bin'), 'wb').write(data)
    json.dump(info, open(os.path.join(out, 'info.json'), 'w'), indent=2)
    print('Crash saved to', out)
    print(json.dumps(info, indent=2))


def main():
    si = STARTUPINFO(); si.cb = ctypes.sizeof(si)
    pi = PROCESS_INFORMATION()
    cmd = ('"%s" --boot --window 640x480' % GAME_EXE) if '--boot' in sys.argv else None
    if not k32.CreateProcessW(GAME_EXE, cmd, None, None, False, DEBUG_ONLY_THIS_PROCESS, None, GAME_DIR,
                              ctypes.byref(si), ctypes.byref(pi)):
        sys.exit('Could not start the game: error %d' % ctypes.get_last_error())
    print('Game started (pid %d). Play until it crashes; this window saves the crash.' % pi.dwProcessId)
    ev = DEBUG_EVENT()
    probe_at = time.time() + 20  # self-check once the game is up: can RDRAM be found?
    while True:
        if not k32.WaitForDebugEvent(ctypes.byref(ev), 1000):
            if probe_at and time.time() > probe_at:
                base = find_rdram(pi.hProcess)
                print('Self-check: RDRAM', 'found at %#x' % base if base else 'NOT found', flush=True)
                probe_at = None
            continue
        status = DBG_CONTINUE
        code = ev.dwDebugEventCode
        if code == EXCEPTION_DEBUG_EVENT:
            info = EXCEPTION_DEBUG_INFO.from_buffer_copy(bytes(ev.u)[:ctypes.sizeof(EXCEPTION_DEBUG_INFO)])
            rec = info.ExceptionRecord
            if rec.ExceptionCode not in (0x80000003, 0x4000001F):  # let the game handle its own exceptions first
                status = DBG_EXCEPTION_NOT_HANDLED
            if rec.ExceptionCode == EXCEPTION_ACCESS_VIOLATION and not info.dwFirstChance:
                save_crash(pi.hProcess, ev.dwThreadId, rec)
        elif code == CREATE_PROCESS_DEBUG_EVENT:
            h = ctypes.c_void_p.from_buffer_copy(bytes(ev.u)[:8]).value  # hFile
            if h: k32.CloseHandle(wt.HANDLE(h))
            IMAGE[0] = ctypes.c_void_p.from_buffer_copy(bytes(ev.u)[24:32]).value  # lpBaseOfImage
        elif code == LOAD_DLL_DEBUG_EVENT:
            h = ctypes.c_void_p.from_buffer_copy(bytes(ev.u)[:8]).value
            if h: k32.CloseHandle(wt.HANDLE(h))
        elif code == EXIT_PROCESS_DEBUG_EVENT:
            print('Game closed.')
            k32.ContinueDebugEvent(ev.dwProcessId, ev.dwThreadId, status)
            break
        k32.ContinueDebugEvent(ev.dwProcessId, ev.dwThreadId, status)


if __name__ == '__main__':
    main()
