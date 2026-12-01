// mp3_test_log.dll: the PC-side half of the event log mod (mods/test_log), a testing aid. The runtime loads it from
// the mods folder next to mp3_test_log.nrm; the mod calls it through RECOMP_IMPORT(".", ...).
//
// It writes one JSON object per line to MP3TEST_DIR\events.jsonl (flushed after every line, so a crash loses
// nothing that was logged): {"f": game frame, "t": ms since start, "ev": kind, ...}. tools/testcheck.py reads it.
// Without MP3TEST_DIR in the environment it does nothing (the mod is harmless when left on by mistake).
//
// It also reads MP3TEST_DIR\config.txt (key=value lines, '#' comments) and hands the values to the mods
// (TlogConfig): which minigames to play, characters, computer players, costumes (tools/testrun.py writes it).
//
// File names: DecodeData's source is a ROM address; the copy of the ROM the game keeps next to its exe
// (marioparty3.n64.us.1.0.z64, or MP3TEST_ROM) gives "folder:file". Only numbers are read from it.
//
// Game memory is reached through the rdram pointer the runtime passes: N64 address a is at rdram + (a - 0x80000000)
// with words in host order, so single bytes are at ((a - 0x80000000) ^ 3).

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#define EXPORT __declspec(dllexport)

typedef uint64_t gpr;
typedef struct {
    gpr r[32];
} recomp_context;

EXPORT uint32_t recomp_api_version = 1;

static FILE *g_log;
static double g_speed = 1.0;  // fast-forward factor (MP3TEST_SPEED), see speed_install
static int g_patched;         // import slots repointed for it
static int g_tried;
static uint32_t g_frame;
static DWORD g_t0;
static char g_dir[MAX_PATH];

// ---- Game memory ----
static uint32_t rd32(const uint8_t *rdram, uint32_t a) {
    return *(const uint32_t *)(rdram + (a - 0x80000000u));
}
static uint8_t rd8(const uint8_t *rdram, uint32_t a) {
    return rdram[(a - 0x80000000u) ^ 3];
}
static int valid(uint32_t a, uint32_t len) {  // inside the 8 MB of RDRAM or the mods' memory above it
    return a >= 0x80000000u && a + len <= 0x85000000u && a + len >= a;
}

// ---- ROM directory: source address -> folder:file ----
#define FS 0x557E20u
typedef struct {
    uint32_t src;
    uint16_t dir, file;
} RomFile;
static RomFile *g_files;
static uint32_t g_nfiles;

static uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static int cmp_src(const void *a, const void *b) {
    uint32_t x = ((const RomFile *)a)->src, y = ((const RomFile *)b)->src;
    return x < y ? -1 : x > y;
}
static void load_rom_dir(void) {
    char path[MAX_PATH];
    const char *env = getenv("MP3TEST_ROM");
    FILE *f;
    long size;
    uint8_t *rom;
    if (env) {
        snprintf(path, sizeof(path), "%s", env);
    } else {
        char *slash;
        GetModuleFileNameA(NULL, path, sizeof(path));
        slash = strrchr(path, '\\');
        if (slash) {
            strcpy(slash + 1, "marioparty3.n64.us.1.0.z64");
        }
    }
    f = fopen(path, "rb");
    if (!f) {
        return;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    rom = malloc((size_t)size);
    if (rom && fread(rom, 1, (size_t)size, f) == (size_t)size && size > (long)FS + 4 && rom[0] == 0x80) {
        uint32_t nd = be32(rom + FS), d, k, total = 0;
        for (d = 0; d < nd && FS + 8 + 4 * d <= (uint32_t)size; d++) {
            uint32_t dofs = FS + be32(rom + FS + 4 + 4 * d);
            if (dofs + 4 <= (uint32_t)size) {
                total += be32(rom + dofs);
            }
        }
        g_files = malloc(sizeof(RomFile) * (total ? total : 1));
        for (d = 0; d < nd && g_files; d++) {
            uint32_t dofs = FS + be32(rom + FS + 4 + 4 * d), nf;
            if (dofs + 4 > (uint32_t)size) {
                continue;
            }
            nf = be32(rom + dofs);
            for (k = 0; k < nf && dofs + 8 + 4 * k <= (uint32_t)size && g_nfiles < total; k++) {
                g_files[g_nfiles].src = dofs + be32(rom + dofs + 4 + 4 * k) + 8;
                g_files[g_nfiles].dir = (uint16_t)d;
                g_files[g_nfiles].file = (uint16_t)k;
                g_nfiles++;
            }
        }
        if (g_files) {
            qsort(g_files, g_nfiles, sizeof(RomFile), cmp_src);
        }
    }
    free(rom);
    fclose(f);
}
static const RomFile *find_file(uint32_t src) {
    uint32_t lo = 0, hi = g_nfiles;
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2;
        if (g_files[mid].src < src) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo < g_nfiles && g_files[lo].src == src ? &g_files[lo] : NULL;
}

// ---- Output ----
static int open_log(void) {
    char path[MAX_PATH];
    const char *dir;
    if (g_log || g_tried) {
        return g_log != NULL;
    }
    g_tried = 1;
    dir = getenv("MP3TEST_DIR");
    if (!dir) {
        return 0;
    }
    snprintf(g_dir, sizeof(g_dir), "%s", dir);
    snprintf(path, sizeof(path), "%s\\events.jsonl", g_dir);
    g_log = fopen(path, "ab");
    g_t0 = GetTickCount();
    load_rom_dir();
    if (g_log) {
        fprintf(g_log, "{\"f\":0,\"t\":0,\"ev\":\"start\",\"pid\":%lu,\"romfiles\":%u,\"speed\":%g,\"patched\":%d}\n",
                GetCurrentProcessId(), g_nfiles, g_speed, g_patched);
        fflush(g_log);
    }
    return g_log != NULL;
}

static void begin(const char *ev) {
    fprintf(g_log, "{\"f\":%u,\"t\":%lu,\"ev\":\"%s\"", g_frame, GetTickCount() - g_t0, ev);
}
static void end(void) {
    fputs("}\n", g_log);
    fflush(g_log);
}

// The game's text (CLAUDE.md, Milestone 4 step 4), as readable characters. Colour and layout codes are left out.
static void put_text(const uint8_t *rdram, uint32_t a, const char *key) {
    char out[1200];
    char raw[1100];
    uint32_t i, o = 0, r = 0;
    if (!valid(a, 1)) {
        fprintf(g_log, ",\"%s\":null", key);
        return;
    }
    for (i = 0; i < 512 && valid(a + i, 1); i++) {
        uint8_t c = rd8(rdram, a + i);
        const char *s = NULL;
        char one[8];
        if (c == 0) {
            break;
        }
        if (r + 3 < sizeof(raw)) {
            r += (uint32_t)snprintf(raw + r, sizeof(raw) - r, "%02x", c);
        }
        if (c == 0x0A) {
            s = "\\n";
        } else if (c == '"' || c == '\\') {
            s = c == '"' ? "\\\"" : "'";  // the font shows '\' as an apostrophe
        } else if (c == '=') {
            s = "-";
        } else if (c == ']') {
            s = "(";
        } else if (c == '^') {
            s = ")";
        } else if (c == 0x82) {
            s = ",";
        } else if (c == 0x85) {
            s = ".";
        } else if (c == 0xC2) {
            s = "!";
        } else if (c == 0xC3) {
            s = "?";
        } else if (c >= 0x20 && c < 0x7F) {
            one[0] = (char)c;
            one[1] = 0;
            s = one;
        } else if (c >= 0x11 && c <= 0x14) {  // likely "insert string N" (to be confirmed from logs)
            snprintf(one, sizeof(one), "{%u}", c - 0x10);
            s = one;
        } else if (c >= 0x80 && c != 0xFF) {
            snprintf(one, sizeof(one), "<%02x>", c);
            s = one;
        }
        if (s && o + strlen(s) + 1 < sizeof(out)) {
            strcpy(out + o, s);
            o += (uint32_t)strlen(s);
        }
    }
    out[o] = 0;
    raw[r] = 0;
    fprintf(g_log, ",\"%s\":\"%s\",\"%s_raw\":\"%s\"", key, out, key, raw);
}

// ---- Calls from the mod ----
// TlogFrame(): once per game frame (FlushController).
EXPORT void TlogFrame(uint8_t *rdram, recomp_context *ctx) {
    (void)rdram;
    (void)ctx;
    g_frame++;
}

// TlogEvent(kind, a, b, c): kinds below; a/b/c meaning per kind.
enum { EV_OVL_CALL = 1, EV_OVL_GOTO, EV_OVL_RETURN, EV_RUNNING, EV_FILE, EV_CHARFX, EV_SOUND, EV_NOTE, EV_DONE };
static const char *CHR_NAMES[8] = { "Mario", "Luigi", "Peach", "Yoshi", "Wario", "DK", "Waluigi", "Daisy" };
static int chr_of_folder(uint32_t dir) {
    static const uint8_t F[8] = { 0x02, 0x03, 0x07, 0x04, 0x05, 0x06, 0x08, 0x09 };
    int c;
    for (c = 0; c < 8; c++) {
        if (F[c] == dir) {
            return c;
        }
    }
    return -1;
}

EXPORT void TlogEvent(uint8_t *rdram, recomp_context *ctx) {
    uint32_t kind = (uint32_t)ctx->r[4], a = (uint32_t)ctx->r[5], b = (uint32_t)ctx->r[6], c = (uint32_t)ctx->r[7];
    if (!open_log()) {
        return;
    }
    switch (kind) {
    case EV_OVL_CALL:
    case EV_OVL_GOTO:
        begin(kind == EV_OVL_CALL ? "ovl_call" : "ovl_goto");
        fprintf(g_log, ",\"ovl\":%u,\"event\":%d,\"stat\":%u", a, (int16_t)b, c & 0xFFFF);
        end();
        break;
    case EV_OVL_RETURN:
        begin("ovl_return");
        fprintf(g_log, ",\"level\":%d", (int32_t)a);
        end();
        break;
    case EV_RUNNING:  // a = overlay now running, b = GwSystem minigame index
        begin("running");
        fprintf(g_log, ",\"ovl\":%d,\"mg\":%u", (int32_t)a, b);
        end();
        break;
    case EV_FILE: {  // a = DecodeData source
        const RomFile *rf = find_file(a);
        begin("file");
        if (rf) {
            int ch = chr_of_folder(rf->dir);
            fprintf(g_log, ",\"file\":\"%02x:%03x\"", rf->dir, rf->file);
            if (ch >= 0) {
                fprintf(g_log, ",\"chr\":%d,\"kind\":\"%s\"", ch,
                        rf->file >= 0xA0 && rf->file <= 0xA2 ? "model" : rf->file > 0xA2 ? "sprite" : "anim");
            } else if (rf->dir == 0x0A) {
                fprintf(g_log, ",\"kind\":\"toad_folder\"");
            }
        } else {
            fprintf(g_log, ",\"src\":\"%#x\"", a);
        }
        end();
        break;
    }
    case EV_CHARFX:  // a = sound, b = chr
        begin("charfx");
        fprintf(g_log, ",\"se\":\"%#05x\",\"chr\":%u,\"who\":\"%s\"", a & 0xFFFF, b & 0xFF, CHR_NAMES[b & 7]);
        end();
        break;
    case EV_SOUND: {  // a = sound number; its header's script names the sample (CLAUDE.md, Milestone 5 step 1)
        uint32_t st = rd32(rdram, 0x800A97BCu), sample = 0xFFFFFFFFu;
        begin("sound");
        fprintf(g_log, ",\"se\":\"%#05x\"", a & 0xFFFF);
        if (valid(st, 0x30)) {
            uint32_t tab = rd32(rdram, st + 0x0C), n = rd32(rdram, st + 0x28) >> 16;
            if (valid(tab, 4) && (a & 0xFFFF) < n) {
                uint32_t hdr = rd32(rdram, tab + 4 * (a & 0xFFFF));
                if (valid(hdr, 16)) {
                    uint32_t scr = rd32(rdram, hdr + 0x0C), i;
                    for (i = 0; valid(scr, 32) && i < 24; i++) {
                        uint8_t op = rd8(rdram, scr + i);
                        if (op == 0x93 || op == 0x92) {
                            sample = ((uint32_t)rd8(rdram, scr + i + 1) << 8) | rd8(rdram, scr + i + 2);
                            break;
                        }
                    }
                }
            }
        }
        if (sample != 0xFFFFFFFFu) {
            fprintf(g_log, ",\"sample\":\"%#05x\"", sample);
        }
        end();
        break;
    }
    case EV_NOTE:
        begin("note");
        fprintf(g_log, ",\"code\":%u,\"a\":%u,\"b\":%u", a, b, c);
        end();
        break;
    case EV_DONE:
        begin("done");
        end();
        fclose(g_log);
        g_log = NULL;
        TerminateProcess(GetCurrentProcess(), 0);  // the batch runner waits for the game to close
        break;
    }
}

// TlogText(window, slot, address): text the game just put in a window (slot -1 = the message, 0-3 = inserted string).
// Debug aid (MP3TEST_SCAN=WORD): the first time a text string contains WORD, log every place WORD is in game memory
// ("scan" events: address + the 16 bytes before it), to find where a string came from.
static void scan_memory(uint8_t *rdram, uint32_t a) {
    static int done;
    const char *w = getenv("MP3TEST_SCAN");
    char buf[64];
    uint32_t i, n, k, hits = 0;
    if (done || !w || !*w || !valid(a, 1)) {
        return;
    }
    n = (uint32_t)strlen(w);
    for (i = 0; i < 60; i++) {
        buf[i] = (char)rd8(rdram, a + i);
        if (!buf[i]) break;
    }
    buf[i] = 0;
    if (!strstr(buf, w)) {
        return;
    }
    done = 1;
    for (i = 0; i + n < 0x800000 && hits < 64; i++) {
        for (k = 0; k < n && rd8(rdram, 0x80000000u + i + k) == (uint8_t)w[k]; k++) {
        }
        if (k == n) {
            begin("scan");
            fprintf(g_log, ",\"at\":\"%#x\",\"before\":\"", 0x80000000u + i);
            for (k = i >= 16 ? i - 16 : 0; k < i + n + 4; k++) {
                fprintf(g_log, "%02x", rd8(rdram, 0x80000000u + k));
            }
            fputs("\"", g_log);
            end();
            hits++;
        }
    }
}

EXPORT void TlogText(uint8_t *rdram, recomp_context *ctx) {
    int32_t win = (int32_t)ctx->r[4], slot = (int32_t)ctx->r[5];
    uint32_t a = (uint32_t)ctx->r[6];
    if (!open_log()) {
        return;
    }
    begin("text");
    fprintf(g_log, ",\"win\":%d,\"slot\":%d,\"addr\":\"%#x\"", win, slot, a);
    put_text(rdram, a, "text");
    end();
    scan_memory(rdram, a);
}

// TlogPlayers(address of 4 x {chr, cpu, costume, group} words, address of the costume names (4 x char*, 0 = none)).
EXPORT void TlogPlayers(uint8_t *rdram, recomp_context *ctx) {
    uint32_t a = (uint32_t)ctx->r[4], names = (uint32_t)ctx->r[5];
    int p;
    if (!open_log() || !valid(a, 64)) {
        return;
    }
    begin("players");
    fputs(",\"p\":[", g_log);
    for (p = 0; p < 4; p++) {
        int32_t chr = (int32_t)rd32(rdram, a + 16 * p), cpu = (int32_t)rd32(rdram, a + 16 * p + 4);
        int32_t cos = (int32_t)rd32(rdram, a + 16 * p + 8), grp = (int32_t)rd32(rdram, a + 16 * p + 12);
        fprintf(g_log, "%s{\"chr\":%d,\"name\":\"%s\",\"cpu\":%d,\"group\":%d,\"costume\":%d", p ? "," : "", chr,
                chr >= 0 && chr < 8 ? CHR_NAMES[chr] : "?", cpu, grp, cos);
        if (cos >= 0 && valid(names, 16)) {
            uint32_t s = rd32(rdram, names + 4 * p);
            if (s) {
                put_text(rdram, s, "costume_name");
            }
        }
        fputs("}", g_log);
    }
    fputs("]", g_log);
    end();
}

// TlogConfig(address of TestConfig in the mod's memory): fills it from config.txt. Returns 1 if a config was read.
// Layout (u32 words): 0 valid, 1 minigame count, 2..65 minigames, 66..69 chr, 70..73 cpu, 74 cpu level,
// 75..78 costume wanted (-1 none), 79 board, 80 turns, 81 flags (bit 0 = fast text), 82 seed (0 = the game's own),
// 83 items (1 = at each turn start that player's slot 1 gets the next item, 0-18 in turn), 84 coins (each
// turn start tops every player up to at least this many; 0 = off). Words 82-84 are test-only event helpers.
#define CFG_WORDS 85
EXPORT void TlogConfig(uint8_t *rdram, recomp_context *ctx) {
    uint32_t a = (uint32_t)ctx->r[4];
    int32_t cfg[CFG_WORDS];
    char path[MAX_PATH], line[512];
    FILE *f;
    int i;
    ctx->r[2] = 0;
    if (!open_log() || !valid(a, 4 * CFG_WORDS)) {
        return;
    }
    memset(cfg, 0, sizeof(cfg));
    for (i = 0; i < 4; i++) {
        cfg[66 + i] = i == 0 ? 4 : i - 1;  // Wario, Mario, Luigi, Peach
        cfg[70 + i] = 1;
        cfg[75 + i] = -1;
    }
    cfg[74] = 1;
    cfg[80] = 20;
    cfg[81] = 1;
    snprintf(path, sizeof(path), "%s\\config.txt", g_dir);
    f = fopen(path, "r");
    if (!f) {
        return;
    }
    while (fgets(line, sizeof(line), f)) {
        char *eq = strchr(line, '='), *v, *tok;
        int n = 0, base = 0, max = 0;
        if (line[0] == '#' || !eq) {
            continue;
        }
        *eq = 0;
        v = eq + 1;
        if (!strcmp(line, "minigames")) { base = 2; max = 64; }
        else if (!strcmp(line, "chars")) { base = 66; max = 4; }
        else if (!strcmp(line, "cpu")) { base = 70; max = 4; }
        else if (!strcmp(line, "level")) { base = 74; max = 1; }
        else if (!strcmp(line, "costumes")) { base = 75; max = 4; }
        else if (!strcmp(line, "board")) { base = 79; max = 1; }
        else if (!strcmp(line, "turns")) { base = 80; max = 1; }
        else if (!strcmp(line, "flags")) { base = 81; max = 1; }
        else if (!strcmp(line, "seed")) { base = 82; max = 1; }
        else if (!strcmp(line, "items")) { base = 83; max = 1; }
        else if (!strcmp(line, "coins")) { base = 84; max = 1; }
        else continue;
        for (tok = strtok(v, ", \t\r\n"); tok && n < max; tok = strtok(NULL, ", \t\r\n")) {
            cfg[base + n++] = (int32_t)strtoul(tok, NULL, 0);
        }
        if (base == 2) {
            cfg[1] = n;
        }
    }
    fclose(f);
    cfg[0] = 1;
    for (i = 0; i < CFG_WORDS; i++) {
        *(uint32_t *)(rdram + (a - 0x80000000u) + 4 * i) = (uint32_t)cfg[i];
    }
    begin("config");
    fprintf(g_log, ",\"minigames\":%d,\"seed\":%u,\"items\":%d,\"coins\":%d", cfg[1], (unsigned)cfg[82], cfg[83], cfg[84]);
    end();
    ctx->r[2] = 1;
}

// ---- Fast-forward (MP3TEST_SPEED = k, e.g. 4) ----
// The runtime paces the game with a 60 Hz VI thread: next VI = start + n/60 s on QueryPerformanceCounter's clock,
// then Sleep(milliseconds until then) (ultramodern timer.cpp; its own speed multiplier is a built-in 1). Every loaded
// module's imports of QueryPerformanceCounter and Sleep/SleepEx are pointed here: the clock runs k times faster and
// sleeps are k times shorter, so VIs, timers and game frames all come k times as often. Only the test tools set it.
#include <tlhelp32.h>
static LARGE_INTEGER g_qpc0;
static BOOL(WINAPI *real_qpc)(LARGE_INTEGER *);
static void(WINAPI *real_sleep)(DWORD);
static DWORD(WINAPI *real_sleepex)(DWORD, BOOL);
static SRWLOCK g_qpc_lock = SRWLOCK_INIT;
static LONGLONG g_qpc_last;

static volatile LONG g_nqpc, g_nsleep;
static BOOL WINAPI fast_qpc(LARGE_INTEGER *out) {
    LARGE_INTEGER now;
    LONGLONG v;
    BOOL ok = real_qpc(&now);
    InterlockedIncrement(&g_nqpc);
    v = g_qpc0.QuadPart + (LONGLONG)((double)(now.QuadPart - g_qpc0.QuadPart) * g_speed);
    AcquireSRWLockExclusive(&g_qpc_lock);  // never goes backwards between threads (rounding)
    if (v < g_qpc_last) {
        v = g_qpc_last;
    }
    g_qpc_last = v;
    ReleaseSRWLockExclusive(&g_qpc_lock);
    out->QuadPart = v;
    return ok;
}
static DWORD shorter(DWORD ms) {
    InterlockedIncrement(&g_nsleep);
    // Never below 1 ms: something in the runtime polls with Sleep(1), and turning that into Sleep(0) freezes the game.
    DWORD s;
    if (ms == INFINITE || ms <= 1) {
        return ms;
    }
    s = (DWORD)((double)ms / g_speed + 0.5);
    return s < 1 ? 1 : s;
}
static void WINAPI fast_sleep(DWORD ms) {
    real_sleep(shorter(ms));
}
static DWORD WINAPI fast_sleepex(DWORD ms, BOOL alertable) {
    return real_sleepex(shorter(ms), alertable);
}

// Repoint a module's import slots that hold one of from[] to the matching to[]; returns how many.
static int patch_module(HMODULE m, void **from, void **to, int n) {
    uint8_t *base = (uint8_t *)m;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    IMAGE_NT_HEADERS *nt;
    IMAGE_DATA_DIRECTORY dir;
    IMAGE_IMPORT_DESCRIPTOR *imp;
    int done = 0;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        return 0;
    }
    nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) {
        return 0;
    }
    for (imp = (IMAGE_IMPORT_DESCRIPTOR *)(base + dir.VirtualAddress); imp->Name; imp++) {
        void **thunk = (void **)(base + imp->FirstThunk);
        for (; *thunk; thunk++) {
            int k;
            for (k = 0; k < n; k++) {
                DWORD old;
                if (*thunk == from[k] && VirtualProtect(thunk, sizeof(void *), PAGE_READWRITE, &old)) {
                    *thunk = to[k];
                    VirtualProtect(thunk, sizeof(void *), old, &old);
                    done++;
                }
            }
        }
    }
    return done;
}

static void speed_install(HMODULE self) {
    const char *env = getenv("MP3TEST_SPEED");
    HMODULE k32 = GetModuleHandleA("kernel32.dll"), kb = GetModuleHandleA("kernelbase.dll"),
            nt = GetModuleHandleA("ntdll.dll");
    void *from[8], *to[8];
    int n = 0;
    HANDLE snap;
    MODULEENTRY32 me;
    BOOL ok;
    int hooks;
    if (!env || atof(env) <= 1.0) {
        return;
    }
    g_speed = atof(env);
    hooks = getenv("MP3TEST_SPEED_HOOKS") ? atoi(getenv("MP3TEST_SPEED_HOOKS")) : 3;  // 1 clock, 2 sleeps (testing)
    // The real ones from the bottom layer (kernel32's own versions forward through its imports to these).
    real_qpc = (BOOL(WINAPI *)(LARGE_INTEGER *))(void *)GetProcAddress(nt, "RtlQueryPerformanceCounter");
    real_sleep = (void(WINAPI *)(DWORD))(void *)GetProcAddress(kb ? kb : k32, "Sleep");
    real_sleepex = (DWORD(WINAPI *)(DWORD, BOOL))(void *)GetProcAddress(kb ? kb : k32, "SleepEx");
    real_qpc(&g_qpc0);
    g_qpc_last = g_qpc0.QuadPart;
#define ADD(mod, name, fn)                                    \
    do {                                                      \
        void *a = mod ? (void *)GetProcAddress(mod, name) : 0; \
        if (a && n < 8) {                                     \
            from[n] = a;                                      \
            to[n] = (void *)fn;                               \
            n++;                                              \
        }                                                     \
    } while (0)
    if (hooks & 1) {
        ADD(k32, "QueryPerformanceCounter", fast_qpc);
        ADD(kb, "QueryPerformanceCounter", fast_qpc);
        ADD(nt, "RtlQueryPerformanceCounter", fast_qpc);
    }
    if (hooks & 2) {
        ADD(k32, "Sleep", fast_sleep);
        ADD(kb, "Sleep", fast_sleep);
        ADD(k32, "SleepEx", fast_sleepex);
        ADD(kb, "SleepEx", fast_sleepex);
    }
#undef ADD
    snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE) {
        return;
    }
    me.dwSize = sizeof(me);
    for (ok = Module32First(snap, &me); ok; ok = Module32Next(snap, &me)) {
        // Not ourselves, and not the core DLLs whose own imports lead to the real functions (else they'd loop).
        if (me.hModule != self && me.hModule != k32 && me.hModule != kb && me.hModule != nt) {
            g_patched += patch_module(me.hModule, from, to, n);
        }
    }
    CloseHandle(snap);
}

// Heartbeat (fast runs only): every 2 real seconds, heartbeat.txt in MP3TEST_DIR gets the frame count and how often
// the clock and sleep hooks were called, so a frozen game shows whether frames or only the log stopped.
static DWORD WINAPI heartbeat(LPVOID arg) {
    char path[MAX_PATH];
    const char *dir = getenv("MP3TEST_DIR");
    FILE *f;
    DWORD t0 = GetTickCount();
    (void)arg;
    if (!dir) {
        return 0;
    }
    snprintf(path, sizeof(path), "%s\\heartbeat.txt", dir);
    f = fopen(path, "w");
    if (!f) {
        return 0;
    }
    for (;;) {
        real_sleep(2000);
        fprintf(f, "%lu ms: frame %u, clock calls %ld, sleeps %ld\n", GetTickCount() - t0, g_frame, g_nqpc, g_nsleep);
        fflush(f);
    }
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        speed_install((HMODULE)h);
        if (g_speed > 1.0) {
            CloseHandle(CreateThread(NULL, 0, heartbeat, NULL, 0, NULL));
        }
    }
    if (reason == DLL_PROCESS_DETACH && g_log) {
        begin(reserved ? "exit" : "unload");  // reserved != NULL: the process is ending
        end();
        fclose(g_log);
        g_log = NULL;
    }
    return TRUE;
}
