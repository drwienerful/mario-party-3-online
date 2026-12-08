// mp3_netplay.dll: the PC-side half of the netplay mod (mods/netplay). The runtime loads it from the mods folder,
// next to mp3_netplay.nrm, and the mod calls its functions through RECOMP_IMPORT(".", ...).
//
// Phase 1: the desync checker. NetDigestFrame is called once per game frame (at FlushController's start, on the
// game's main thread). It also agrees on this PC's "local flags" (a0, bit 0 = sound still playing) with the other
// copies and returns the agreed flags (OR of every seat's) in v0, so real-time facts become the same everywhere.
// Settings come from environment variables (tools/np_test.py sets them):
//
//   MP3NET_LOG      folder for the files below (default %TEMP%)
//   MP3NET_NOISE    noise list: lines "0xSTART 0xEND [when=N] reason" (end exclusive; when=N: only while bit N of
//                   the mod's per-frame noise mask is set, for overlay memory); those RDRAM ranges are left out of the
//                   bucket hashes (screen buffers etc.). '#' starts a comment.
//   MP3NET_PAIR     a name: pair mode. Every copy of the game with the same name (MP3NET_SEATS of them, default 2,
//                   each with its own MP3NET_SEAT 0..3) meets in shared memory each frame: each waits until all have
//                   finished frame N, then compares fingerprints. At the first difference every copy saves its RDRAM
//                   at that same frame (autopsy-fN-seatS.bin) and a report (autopsy-seatS.txt).
//   MP3NET_DELAY    pair mode: input delay D frames (0-30, default 0). What a seat reports at frame N (controllers and
//                   local flags) is used by every seat at frame N + D; the first D frames use "nothing pressed" and
//                   all flags set (the cautious answer for each). The mod asks for D with NetGetDelay.
//   MP3NET_LOOSE    pair mode with D > 0: 1 = a seat waits only for what it needs (every seat's report for this
//                   frame, sent D frames ago), as over a network, so copies run up to D frames apart. Fingerprints
//                   are then compared D frames late and no RDRAM is saved (the copies are on different frames);
//                   rerun without it to get the memory files.
//   MP3NET_HOST     network mode, this copy hosts (seat 0): the UDP port to listen on. MP3NET_BIND = the address
//                   to listen on (default 0.0.0.0; the tests use 127.0.0.1, which needs no firewall permission).
//   MP3NET_JOIN     network mode, this copy joins: the host's "address:port"; MP3NET_SEAT = its seat (1-3).
//                   Network mode (see "Network link" below) uses MP3NET_SEATS, MP3NET_DELAY (default 2) and
//                   MP3NET_KEY (a shared secret; packets without it are ignored). Copies run up to D frames apart,
//                   as in loose pair mode; the host compares every seat's fingerprints and writes the differences.
//   MP3NET_DUMP_AT  also save RDRAM at this frame (any mode).
//   MP3NET_BREAK_AT test of the checker: at this frame, change this copy's random seed (a deliberate desync).
//   MP3NET_FAKE_PAD 1: this copy's controller 1 plays itself on a fixed pattern (A and B taps, stick left/right);
//                   2: the same plus Start taps on the minigame rules screen (tools/testrun.py --fake-pad),
//                   for testing input without a person.
//                   3: plugged in but untouched (nothing pressed, stick centred): a seat nobody plays on this PC,
//                   e.g. copy B in the one-person test (the game reads controllers in the background, so copy B
//                   would otherwise send the same person's presses as player 2's).
//   MP3NET_RECORD   a file: record the run. Every frame, the agreed packet (the same one netplay copies agree on:
//                   flags + 4 controller ports) and the random seed are written (see RecFrame).
//   MP3NET_REPLAY   a file made by MP3NET_RECORD: play it back. Each frame uses the recorded flags and controllers
//                   instead of this PC's (pair mode and the fake pad are off) and checks the random seed; the seed is
//                   set from the recording at frame 0 and the first frame it differs is written to replay.txt in
//                   MP3NET_LOG. When the recording ends, the game goes on with this PC's controllers.
//                   Lobby v2 group 4: a recording ("MP3REC2") starts with a RecHead: the save the match was played
//                   on, the players' count and names, and the game set. Playing it back puts that save in
//                   saves\mp3_netplay\online.bin (this PC's own save is untouched) and refuses (a message box)
//                   when this copy's game set differs. Old "MP3REC1" files still play.
//
// Controllers: the mod passes this PC's readings of its 4 controller ports (a1) and gets back the agreed readings
// (a2). Pair mode: seat N's controller 1 is player N's port on every copy; ports with no seat have no controller.
// Otherwise this PC's own 4 ports pass straight through.
//
// Files: digest-<pid>.bin = "MP3NDG2\0" then one record a frame (see DigestRecord); tools/digest_cmp.py reads them,
// tools/rdiff.py compares two RDRAM files. RDRAM files are game memory: keep them out of git.

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <mstcpip.h>
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif

#define EXPORT __declspec(dllexport)
#include "room_shared.h"

typedef uint64_t gpr;
typedef struct {
    gpr r[32];  // only the integer registers are used here; the rest of the runtime's struct is never touched
} recomp_context;

EXPORT uint32_t recomp_api_version = 1;

#define RDRAM_SIZE   0x800000u
#define BUCKETS      256u
#define BUCKET_SIZE  (RDRAM_SIZE / BUCKETS)

// Game addresses (syms/marioparty3.us.datasyms.toml); sizes from the decomp's include/game/gamework_data.h.
#define A_VI        0x800D2094u
#define A_RND_SEED  0x80097650u
#define A_OMOVL     0x800CE200u
// gNumOfControllers (s16 at 0x800D1FA2: the low half of the word at 0x800D1FA0): how many controllers the game found
// plugged in at boot. Each PC finds its own (2026-12-06 4-player test: host 2, players 1), and the character select
// compares it with how many have picked; online every player has a controller, so all PCs set it to the number of
// players (every frame, before the fingerprint).
#define A_NUM_CONTROLLERS_WORD 0x800D1FA0u
#define A_GWPLAYER  0x800D1108u
#define A_GWSYSTEM  0x800CD058u
#define A_GWCOMMON  0x800CC0C8u
#define A_GWSTORY   0x800D0308u

#pragma pack(push, 1)
typedef struct {
    uint32_t frame, vi, rnd_seed;
    int32_t omovl;
    uint32_t ms;  // milliseconds since this copy's first frame
    uint64_t named[4];
    uint64_t bucket[BUCKETS];
} DigestRecord;
#pragma pack(pop)

// ---- Controllers (mod.c NetPads): read[4 ports][NP_READS] then err[4], all u32 words ----
#define NP_READS  2
#define PAD_WORDS (4 * NP_READS + 4)
#define PAD_ERR(p) (4 * NP_READS + (p))
#define NO_CONTROLLER 8u  // the read's error byte when nothing is plugged in

// ---- Pair mode: shared memory between copies of the game on one PC ----
#define MAX_SEATS 8  // PCs (Lobby v2 group 5: up to 8; the game has 4 controller ports)
#define RING      256
typedef struct {
    volatile LONG progress[MAX_SEATS];  // frames finished by each seat
    volatile LONG first_mismatch;       // frame + 1 of the first difference, 0 = none yet
    volatile LONG flags[MAX_SEATS][RING];  // each seat's local flags for that frame
    volatile LONG pads[MAX_SEATS][RING][PAD_WORDS];  // each seat's controllers for that frame
    DigestRecord rec[MAX_SEATS][RING];
} Shared;

static FILE* g_log;
static FILE* g_report;
static char g_dir[MAX_PATH];
static uint32_t g_frame;
static DWORD g_t0;
static DigestRecord g_rec;
static Shared* g_shared;
static int g_seat, g_seats = 2, g_pair_dead;
// ---- The ports (Lobby v2 group 5) ----
// The game has 4 controller ports. Each is a PC (seat) and one of its 4 controllers, or nothing (the game makes it a
// computer player). A byte per port: 0 = nothing, else seat * 4 + controller + 1. PCs with no port watch: they still
// run the match in step with everyone (their timing flags count, so pictures and sounds stay the same everywhere).
static uint32_t g_pmap;   // the ports in use (0 = not set: port p = seat p's controller 1)
static int g_nports;      // ports with a controller: how many controllers every game counts
static int pm_at(uint32_t m, int p) { return (int)((m >> (8 * p)) & 0xFF); }
static void pm_line(uint32_t m, const char* lead);    // (a chat line with the ports)
static void seat_name(int s, char* out, size_t cap);  // (matchbox.c)
static uint32_t pm_auto(int pcs) {  // port 1 = the host, 2 = the next PC, ...; the rest computer players
    uint32_t m = 0;
    for (int p = 0; p < 4 && p < pcs; p++) m |= (uint32_t)(p * 4 + 1) << (8 * p);
    return m;
}
static int pm_count(uint32_t m) {
    int n = 0;
    for (int p = 0; p < 4; p++) n += pm_at(m, p) != 0;
    return n;
}
// Can these ports be used? here[s]: that PC is in the room / the match. The game counts its controllers from port 1,
// so the ports with a controller come first and the computer players last. "" = fine, else why not.
static const char* pm_problem(uint32_t m, const int* here, int nseats) {
    static char why[160];
    int seen_cpu = 0, n = 0;
    for (int p = 0; p < 4; p++) {
        int e = pm_at(m, p);
        if (!e) {
            seen_cpu = 1;
            continue;
        }
        if (seen_cpu) {
            snprintf(why, sizeof why, "Computer players take the last ports: port %d has a player after a computer "
                                      "player.", p + 1);
            return why;
        }
        if ((e - 1) / 4 >= nseats || !here[(e - 1) / 4]) {
            snprintf(why, sizeof why, "Port %d belongs to a PC that isn't here.", p + 1);
            return why;
        }
        for (int q = 0; q < p; q++) {
            if (pm_at(m, q) == e) {
                snprintf(why, sizeof why, "Ports %d and %d are the same controller.", q + 1, p + 1);
                return why;
            }
        }
        n++;
    }
    if (!n) return "Port 1 needs a player.";
    return "";
}
// "1, 2" (the ports seat s plays), "watching", or "" (no seat there).
static void pm_text(uint32_t m, int s, wchar_t* out, size_t cap) {
    size_t k = 0;
    out[0] = 0;
    for (int p = 0; p < 4; p++) {
        int e = pm_at(m, p);
        if (e && (e - 1) / 4 == s) k += (size_t)swprintf(out + k, cap - k, L"%ls%d", k ? L", " : L"", p + 1);
    }
    if (!k) swprintf(out, cap, L"watching");
}
static uint32_t g_delay;  // MP3NET_DELAY (pair mode only); network: the buffer now (it can change in the match)
static uint32_t g_delay0; // network: the buffer the match started with (frames below it never get reports)
static int g_loose;       // MP3NET_LOOSE
static uint32_t g_dump_at = 0xFFFFFFFFu;
static uint32_t g_break_at = 0xFFFFFFFFu;
static int g_fake_pad;
static int g_fake_pad2;  // MP3NET_FAKE_PAD2=1: this PC's controller 2 plays itself too (another pattern; tests of a
                         // second player on one PC)
static int g_dumped;
static uint32_t g_mismatches;

// ---- Record / replay: "MP3REC2\0" + RecHead (below, after the save code), then one RecFrame per game frame ----
// ("MP3REC1\0" files: no head and no `from`; they still play.)
typedef struct {
    uint32_t frame, rnd_seed, flags;
    uint32_t pads[PAD_WORDS];
} RecFrame1;
typedef struct {
    uint32_t frame, rnd_seed, flags;
    uint32_t from;  // NetAgreedFrom for that frame (the buffer can change in a match)
    uint32_t pads[PAD_WORDS];
} RecFrame;
static char g_rec_path[MAX_PATH];  // MP3NET_RECORD: opened once the network is set up (the head needs it)
static void rec_open(void);
static void replay_open(const char* file);
static FILE* g_rec_out;
static RecFrame* g_play;
static uint32_t g_play_n;
static int g_play_bad = -1;  // first frame whose seed differed, -1 = none
static FILE* g_play_report;
static uint8_t g_seen[BUCKETS];  // buckets that have differed before
static int g_new_bucket;         // set by compare_all: a bucket differs for the first time
static int g_dumps;              // RDRAM files saved by pair mode
#define MAX_DUMPS 8

#define MAX_NOISE 128
static uint32_t g_noise_lo[MAX_NOISE], g_noise_hi[MAX_NOISE];  // RDRAM offsets, end exclusive, whole words
static int g_noise_when[MAX_NOISE];  // -1 = always; N = only while bit N of the mod's noise mask is set
static int g_noise_n;
static uint32_t g_noise_mask;        // this frame's (NetDigestFrame a3): which conditional ranges apply
// This frame's ranges to leave out: the static ones whose condition holds, plus the mod's dynamic ones
// (NetSetDynNoise: picture-loader buffers still being filled by its threads), sorted by start.
#define MAX_DYN 1400  // picture loaders (up to 146), drawing lists/matrices (6), sprites' matrices (up to 1024)
static uint32_t g_dyn_lo[MAX_DYN], g_dyn_hi[MAX_DYN];
static int g_dyn_n;
static uint32_t g_act_lo[MAX_NOISE + MAX_DYN], g_act_hi[MAX_NOISE + MAX_DYN];
static int g_act_n;

static uint32_t rd32(const uint8_t* rdram, uint32_t addr) {
    return *(const uint32_t*)(rdram + (addr - 0x80000000u));  // words are stored in host order
}

static uint64_t hash_words(const uint8_t* p, uint32_t len, uint64_t h) {
    const uint64_t* w = (const uint64_t*)p;
    for (uint32_t i = 0; i < len / 8; i++) {
        h ^= w[i];
        h *= 0xBF58476D1CE4E5B9ull;
        h ^= h >> 31;
    }
    if (len & 4) {  // a last single word (noise ranges are word-exact)
        h ^= *(const uint32_t*)(p + (len & ~7u));
        h *= 0xBF58476D1CE4E5B9ull;
        h ^= h >> 31;
    }
    return h;
}

static uint64_t hash_region(const uint8_t* rdram, uint32_t addr, uint32_t len) {
    len = (len + 7) & ~7u;
    return hash_words(rdram + (addr - 0x80000000u), len, 0x9E3779B97F4A7C15ull ^ len);
}

static int cmp_u64(const void* a, const void* b) {
    uint64_t x = *(const uint64_t*)a, y = *(const uint64_t*)b;
    return x < y ? -1 : x > y;
}

// One bucket, leaving out the noise ranges.
static uint64_t hash_bucket(const uint8_t* rdram, uint32_t b) {
    uint32_t lo = b * BUCKET_SIZE, hi = lo + BUCKET_SIZE, cur = lo;
    uint64_t h = 0x9E3779B97F4A7C15ull ^ b;
    int first = 0, last = g_act_n;  // sorted, apart: the first range ending past this bucket's start
    while (first < last) {
        int mid = (first + last) / 2;
        if (g_act_hi[mid] <= lo) first = mid + 1; else last = mid;
    }
    for (int i = first; i < g_act_n; i++) {
        uint32_t nlo = g_act_lo[i], nhi = g_act_hi[i];
        if (nlo >= hi) break;
        if (nhi <= cur) continue;
        if (nlo > cur) h = hash_words(rdram + cur, nlo - cur, h);
        cur = nhi < hi ? nhi : hi;
    }
    if (cur < hi) h = hash_words(rdram + cur, hi - cur, h);
    return h;
}

// This frame's ranges to leave out (see g_act_lo).
static void build_active(void) {
    g_act_n = 0;
    for (int i = 0; i < g_noise_n; i++) {
        if (g_noise_when[i] >= 0 && !((g_noise_mask >> g_noise_when[i]) & 1u)) continue;  // its condition is off
        g_act_lo[g_act_n] = g_noise_lo[i];
        g_act_hi[g_act_n++] = g_noise_hi[i];
    }
    for (int i = 0; i < g_dyn_n; i++) {
        g_act_lo[g_act_n] = g_dyn_lo[i];
        g_act_hi[g_act_n++] = g_dyn_hi[i];
    }
    // sorted by start, overlapping ones joined (hash_bucket looks ranges up by binary search)
    {
        static uint64_t pairs[MAX_NOISE + MAX_DYN];
        int n = 0;
        for (int i = 0; i < g_act_n; i++) pairs[i] = ((uint64_t)g_act_lo[i] << 32) | g_act_hi[i];
        qsort(pairs, (size_t)g_act_n, sizeof pairs[0], cmp_u64);
        for (int i = 0; i < g_act_n; i++) {
            uint32_t lo = (uint32_t)(pairs[i] >> 32), hi = (uint32_t)pairs[i];
            if (n > 0 && lo <= g_act_hi[n - 1]) {
                if (hi > g_act_hi[n - 1]) g_act_hi[n - 1] = hi;
            } else {
                g_act_lo[n] = lo;
                g_act_hi[n++] = hi;
            }
        }
        g_act_n = n;
    }
}

// NetDebug(tag, a, b, c): a trace line per call into debug-seatN.txt when MP3NET_DEBUG=1 (tests), else nothing.
static FILE* g_debug;
static int g_debug_on = -1;
EXPORT void NetDebug(uint8_t* rdram, recomp_context* ctx) {
    (void)rdram;
    if (g_frame == 0) return;  // settings (log folder, seat) are read at the first NetDigestFrame
    if (g_debug_on < 0) {
        char buf[16], path[MAX_PATH];
        g_debug_on = GetEnvironmentVariableA("MP3NET_DEBUG", buf, sizeof buf) && atoi(buf) != 0;
        if (g_debug_on) {
            snprintf(path, sizeof path, "%s\\debug-seat%d.txt", g_dir, g_seat);
            g_debug = fopen(path, "w");
        }
    }
    if (!g_debug) return;
    fprintf(g_debug, "%u %u %u %u\n", (uint32_t)ctx->r[4], (uint32_t)ctx->r[5], (uint32_t)ctx->r[6],
            (uint32_t)ctx->r[7]);
    fflush(g_debug);  // the game is killed at the end of a test: keep every line
}

// NetSetDynNoise(list, count): the mod's dynamic noise for this frame: count pairs (address, length) at list.
// Called right before NetDigestFrame.
EXPORT void NetSetDynNoise(uint8_t* rdram, recomp_context* ctx) {
    uint32_t list = (uint32_t)ctx->r[4], n = (uint32_t)ctx->r[5];
    g_dyn_n = 0;
    if (n > MAX_DYN) n = MAX_DYN;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t a = *(uint32_t*)(rdram + (list + i * 8 - 0x80000000u));
        uint32_t len = *(uint32_t*)(rdram + (list + i * 8 + 4 - 0x80000000u));
        if (a < 0x80000000u || a >= 0x80800000u || len == 0 || len > 0x800000u || a + len > 0x80800000u) continue;
        g_dyn_lo[g_dyn_n] = (a - 0x80000000u) & ~3u;
        g_dyn_hi[g_dyn_n++] = (a - 0x80000000u + len + 3) & ~3u;
    }
}

static void say(const char* fmt, ...) {
    va_list ap;
    if (!g_report) {
        char path[MAX_PATH];
        snprintf(path, sizeof path, "%s\\autopsy-seat%d.txt", g_dir, g_seat);
        g_report = fopen(path, "w");
        if (!g_report) return;
    }
    // (the Windows user folder holds the user's name: written as %USERPROFILE%, since logs get shared)
    static char prof[MAX_PATH];
    static int prof_n = -1;
    char text[8192], *start, *p;
    if (prof_n < 0) {
        DWORD n = GetEnvironmentVariableA("USERPROFILE", prof, sizeof prof);
        prof_n = n > 3 && n < sizeof prof ? (int)n : 0;
    }
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    start = p = text;
    while (prof_n && *p) {
        if (_strnicmp(p, prof, (size_t)prof_n) == 0) {
            fwrite(start, 1, (size_t)(p - start), g_report);
            fputs("%USERPROFILE%", g_report);
            start = p = p + prof_n;
        } else {
            p++;
        }
    }
    fputs(start, g_report);
    fflush(g_report);
}

static void load_noise(void) {
    char path[MAX_PATH], line[512];
    DWORD n = GetEnvironmentVariableA("MP3NET_NOISE", path, sizeof path);
    if (n == 0 || n >= sizeof path) return;
    FILE* f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f) && g_noise_n < MAX_NOISE) {
        unsigned long lo, hi;
        char* c = strchr(line, '#');
        if (c) *c = 0;
        char* w = strstr(line, "when=");  // "0xSTART 0xEND when=N": only while the mod says condition N holds
        g_noise_when[g_noise_n] = w ? atoi(w + 5) : -1;
        if (sscanf(line, "%lx %lx", &lo, &hi) != 2 || hi <= lo || lo < 0x80000000ul || hi > 0x80800000ul) continue;
        g_noise_lo[g_noise_n] = ((uint32_t)lo - 0x80000000u) & ~3u;  // whole words
        g_noise_hi[g_noise_n] = ((uint32_t)hi - 0x80000000u + 3) & ~3u;
        g_noise_n++;
    }
    fclose(f);
    for (int i = 1; i < g_noise_n; i++) {  // sort by start
        for (int j = i; j > 0 && g_noise_lo[j] < g_noise_lo[j - 1]; j--) {
            uint32_t t = g_noise_lo[j]; g_noise_lo[j] = g_noise_lo[j - 1]; g_noise_lo[j - 1] = t;
            t = g_noise_hi[j]; g_noise_hi[j] = g_noise_hi[j - 1]; g_noise_hi[j - 1] = t;
            int tw = g_noise_when[j]; g_noise_when[j] = g_noise_when[j - 1]; g_noise_when[j - 1] = tw;
        }
    }
}

static int g_net;  // 1 = host, 2 = guest (network mode)
static char g_join_text[80];  // guest: the host's address as typed (for the box)
static int g_delay_auto;                 // the host picks the delay from the measured ping (no MP3NET_DELAY number)
static void net_setup(void);

static void setup(void) {
    char buf[MAX_PATH], path[MAX_PATH];
    DWORD n = GetEnvironmentVariableA("MP3NET_LOG", g_dir, sizeof g_dir);
    if (n == 0 || n >= sizeof g_dir) {
        n = GetTempPathA(sizeof g_dir, g_dir);
        if (n == 0 || n >= sizeof g_dir) g_dir[0] = '.', g_dir[1] = 0;
    }
    snprintf(path, sizeof path, "%s\\digest-%lu.bin", g_dir, (unsigned long)GetCurrentProcessId());
    g_log = fopen(path, "wb");
    if (g_log) {
        static char vbuf[1 << 20];
        setvbuf(g_log, vbuf, _IOFBF, sizeof vbuf);
        fwrite("MP3NDG2\0", 1, 8, g_log);
    }
    load_noise();
    if (GetEnvironmentVariableA("MP3NET_DUMP_AT", buf, sizeof buf)) g_dump_at = (uint32_t)strtoul(buf, NULL, 0);
    if (GetEnvironmentVariableA("MP3NET_FAKE_PAD", buf, sizeof buf)) g_fake_pad = atoi(buf);
    if (GetEnvironmentVariableA("MP3NET_FAKE_PAD2", buf, sizeof buf)) g_fake_pad2 = atoi(buf) != 0;
    if (GetEnvironmentVariableA("MP3NET_BREAK_AT", buf, sizeof buf)) g_break_at = (uint32_t)strtoul(buf, NULL, 0);
    if (GetEnvironmentVariableA("MP3NET_SEAT", buf, sizeof buf)) g_seat = atoi(buf) & 3;
    if (GetEnvironmentVariableA("MP3NET_SEATS", buf, sizeof buf)) g_seats = atoi(buf);
    if (g_seats < 2 || g_seats > MAX_SEATS) g_seats = 2;
    if (GetEnvironmentVariableA("MP3NET_DELAY", buf, sizeof buf)) g_delay = (uint32_t)atoi(buf);
    if (g_delay > 30) g_delay = 30;
    if (GetEnvironmentVariableA("MP3NET_LOOSE", buf, sizeof buf)) g_loose = atoi(buf) != 0;
    if (GetEnvironmentVariableA("MP3NET_RECORD", buf, sizeof buf)) snprintf(g_rec_path, sizeof g_rec_path, "%s", buf);
    if (GetEnvironmentVariableA("MP3NET_REPLAY", buf, sizeof buf)) {
        snprintf(path, sizeof path, "%s\\replay.txt", g_dir);
        g_play_report = fopen(path, "w");
        replay_open(buf);
        g_fake_pad = 0;  // the recording's controllers, nothing else
        g_rec_path[0] = 0;
    }
    if (!g_play && (GetEnvironmentVariableA("MP3NET_HOST", buf, sizeof buf) ||
                    GetEnvironmentVariableA("MP3NET_JOIN", buf, sizeof buf))) {
        if (!GetEnvironmentVariableA("MP3NET_DELAY", buf, sizeof buf) || _stricmp(buf, "auto") == 0) {
            g_delay = 2;  // until the host picks one from the ping (net_handshake)
            g_delay_auto = 1;
        }
        net_setup();
        if (g_net && !g_pmap) g_pmap = pm_auto(g_seats);  // (no room: port N = PC N)
        if (g_net) g_nports = pm_count(g_pmap);
    } else if (g_play || !GetEnvironmentVariableA("MP3NET_PAIR", buf, sizeof buf)) {
        g_delay = 0;  // delay is a pair / network setting
    }
    if (!g_play && !g_net && GetEnvironmentVariableA("MP3NET_PAIR", buf, sizeof buf)) {
        char name[MAX_PATH];
        snprintf(name, sizeof name, "Local\\mp3net_%s", buf);
        HANDLE h = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(Shared), name);
        if (h) g_shared = (Shared*)MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared));
        say("pair '%s': seat %d of %d, %s; %d noise ranges; input delay %u%s\n", buf, g_seat, g_seats,
            g_shared ? "shared memory ok" : "NO shared memory", g_noise_n, g_delay,
            g_loose && g_delay ? ", loose" : "");
    }
    rec_open();  // MP3NET_RECORD (after the network: the head has the players, the save and the game set)
    g_t0 = GetTickCount();
}

static void save_rdram(const uint8_t* rdram, const char* why) {
    char path[MAX_PATH];
    snprintf(path, sizeof path, "%s\\autopsy-f%u-seat%d.bin", g_dir, g_rec.frame, g_seat);
    FILE* f = fopen(path, "wb");
    if (!f) return;
    fwrite(rdram, 1, RDRAM_SIZE, f);
    fclose(f);
    say("frame %u: saved RDRAM (%s): %s\n", g_rec.frame, why, path);
}

static const char* NAMES[4] = {"GwPlayer", "GwSystem", "GwCommon", "GwStory"};

// Compares this seat's record with every other seat's for the same frame. Returns 1 when they differ.
static int compare_all(const DigestRecord* me, char* what, size_t cap) {
    int diff = 0;
    size_t len = 0;
    what[0] = 0;
    for (int s = 0; s < g_seats; s++) {
        if (s == g_seat) continue;
        const DigestRecord* o = &g_shared->rec[s][me->frame % RING];
        if (o->frame != me->frame) continue;
        if (o->rnd_seed != me->rnd_seed) { diff = 1; len += snprintf(what + len, cap - len, " seed(%08x/%08x)", me->rnd_seed, o->rnd_seed); }
        if (o->omovl != me->omovl) { diff = 1; len += snprintf(what + len, cap - len, " overlay(%#x/%#x)", me->omovl, o->omovl); }
        for (int k = 0; k < 4; k++) {
            if (o->named[k] != me->named[k]) { diff = 1; len += snprintf(what + len, cap - len, " %s", NAMES[k]); }
        }
        int nb = 0;
        for (uint32_t b = 0; b < BUCKETS; b++) {
            if (o->bucket[b] != me->bucket[b]) {
                diff = 1;
                if (!g_seen[b]) g_seen[b] = 1, g_new_bucket = 1;
                if (nb++ < 32 && len < cap - 8) len += snprintf(what + len, cap - len, " %02x", b);
            }
        }
        if (nb) len += snprintf(what + len, cap - len, " (%d buckets vs seat %d)", nb, s);
        if (len >= cap - 64) break;
    }
    return diff;
}

// Returns the agreed flags: the OR of every seat's local flags for this frame (reported D frames ago). Writes the
// agreed controllers.
static uint32_t pair_step(const uint8_t* rdram, uint32_t local, const uint32_t* pads_in, uint32_t* pads_out) {
    DigestRecord* me = &g_rec;
    uint32_t n = me->frame, use = (n + g_delay) % RING;
    g_shared->rec[g_seat][n % RING] = *me;
    g_shared->flags[g_seat][use] = (LONG)local;
    for (int i = 0; i < PAD_WORDS; i++) g_shared->pads[g_seat][use][i] = (LONG)pads_in[i];
    MemoryBarrier();
    InterlockedExchange(&g_shared->progress[g_seat], (LONG)(n + 1));
    // Wait until every seat has finished frame `need` (the first frame waits for the other copies to start).
    // Strict: this frame, so all copies stay on the same frame and the fingerprints of frame n can be compared now.
    // Loose (as over a network): only frame n - D, whose reports are the ones this frame uses.
    int loose = g_loose && g_delay;
    uint32_t need = loose ? (n >= g_delay ? n - g_delay : 0) : n;
    DWORD start = GetTickCount(), limit = n < 2 + g_delay ? 180000 : 20000;
    if (!loose || n >= g_delay) {
        for (;;) {
            int all = 1;
            for (int s = 0; s < g_seats; s++) {
                if ((uint32_t)g_shared->progress[s] < need + 1) all = 0;
            }
            if (all) break;
            if (GetTickCount() - start > limit) {
                say("frame %u: other copies stopped answering; going on alone\n", n);
                g_pair_dead = 1;
                memcpy(pads_out, pads_in, PAD_WORDS * 4);
                return local;
            }
            Sleep(0);
        }
    }
    MemoryBarrier();
    uint32_t agreed = 0;
    if (n < g_delay) {  // nobody reported for these frames: nothing pressed, every flag set (the cautious answers)
        agreed = 0xFFFFFFFFu;
        for (int p = 0; p < 4; p++) {
            for (int k = 0; k < NP_READS; k++) pads_out[p * NP_READS + k] = 0;
            pads_out[PAD_ERR(p)] = p < g_seats ? 0 : NO_CONTROLLER;
        }
    } else {
        for (int s = 0; s < g_seats; s++) agreed |= (uint32_t)g_shared->flags[s][n % RING];
        for (int p = 0; p < 4; p++) {  // player p = seat p's controller 1
            volatile LONG* src = p < g_seats ? g_shared->pads[p][n % RING] : NULL;
            for (int k = 0; k < NP_READS; k++) pads_out[p * NP_READS + k] = src ? (uint32_t)src[0 * NP_READS + k] : 0;
            pads_out[PAD_ERR(p)] = src ? (uint32_t)src[PAD_ERR(0)] : NO_CONTROLLER;
        }
    }
    if (n % 900 == 899) say("frame %u (%u ms): %u different so far\n", n, me->ms, g_mismatches);
    if (loose && n < g_delay) return agreed;
    // Fingerprints of frame `need` (this frame when strict), which every seat has finished.
    DigestRecord* cmp = loose ? &g_shared->rec[g_seat][need % RING] : me;
    char what[1024];
    g_new_bucket = 0;
    if (compare_all(cmp, what, sizeof what)) {
        g_mismatches++;
        if (g_mismatches <= 20 || (g_mismatches % 300) == 0 || g_new_bucket) {
            say("frame %u (overlay %#x, %u ms): DIFFERENT:%s%s\n", cmp->frame, cmp->omovl, cmp->ms, what,
                g_new_bucket ? " [new area]" : "");
        }
        // Save memory at the first difference, and again each time a new area starts to differ, so a slow spread
        // can be followed. With 2 seats both copies see the same buckets, so they save at the same frames. Loose
        // mode: the copies are on different frames now, so nothing is saved (rerun strict for the memory).
        if (!loose && (!g_dumped || (g_new_bucket && g_dumps < MAX_DUMPS))) {
            g_dumps++;
            InterlockedCompareExchange(&g_shared->first_mismatch, (LONG)(n + 1), 0);
            save_rdram(rdram, g_dumped ? "new area differs" : "first difference");
            g_dumped = 1;
        }
    }
    return agreed;
}


// ==== Network link (MP3NET_HOST / MP3NET_JOIN) ====
// Star through the host: each guest sends the host its reports (local flags + controllers, made at frame N for
// frame N + D), the host makes each frame's agreed packet once it has every seat's report for that frame and sends
// it to every guest. Every packet repeats everything the other side hasn't confirmed yet (up to 16 frames), so a
// lost packet costs nothing; while a copy waits it sends again every 10 ms. Guests also send their fingerprint of
// each frame; the host compares them with its own (the desync check, no memory saves in this mode).
#define REP_WORDS  (1 + PAD_WORDS)  // flags, then the 4 ports' controllers (pads_in / pads_out layout)
#define NET_RING   256
#define NET_BATCH  16
// An agreed packet (Lobby v2 group 6): REP_WORDS (flags, controllers), then the oldest report frame it used (the
// mod's NetAgreedFrom: every "not ready yet" flag in it is from then or later), the ports it was made with, and
// which report it used from each PC (a byte per seat: that frame - from; 0xFF = none). Whoever makes the next frame
// carries on from those, so the maker can change between frames (host authority, golf, auto golf).
#define AGR_WORDS  (REP_WORDS + 4)
#define AGR_FROM   (REP_WORDS)
#define AGR_PMAP   (REP_WORDS + 1)
#define AGR_SRC    (REP_WORDS + 2)
#define NET_MAGIC  0x4E33504Du      // "MP3N"
// SET: body = a GameSet. SAVE: body = the host's 2 KB save (Phase 3 step 2).
// LIST / GET / CHUNK: a guest getting the host's mod files (step 3; modfix.c).
//   LIST  guest->host: first = from which entry; host->guest: first, count = how many in all, body = GfEntry x <= 8
//   GET   guest->host: first = file, count = n, body = n chunk numbers (<= 16)
//   CHUNK host->guest: first = file, count = chunk number, body = up to 1 KB of the file
enum { PK_INPUT = 1, PK_FRAME = 2, PK_HELLO = 3, PK_PONG = 4, PK_SET = 5, PK_SAVE = 6, PK_LIST = 7, PK_GET = 8,
       PK_CHUNK = 9 };
// Lobby v2 group 6: RELAY host -> guest: reports of seat `rseat` (golf / auto golf: any PC may make the frames).
// MADE guest -> host: agreed packets this guest made (first, count).
#define PK_RELAY 14
#define PK_MADE 15
#define PK_RSYNC 16  // Lobby v2 group 7: a repair's questions (guest) and answers (host)
// areas: a byte per named area (players, board and turn, game-wide, story), folded from its hash, so the host can say
// roughly where a difference is (Lobby v2 group 2).
typedef struct { uint64_t sum; uint32_t frame, omovl, ms, areas; } NetDigest;
typedef struct {
    uint32_t magic, key_lo, key_hi, type, seat;
    uint32_t ack_a, ack_b;  // INPUT: agreed frames the guest has. FRAME: the guest's reports / digests the host has
    uint32_t first, count;  // reports (INPUT) or agreed packets (FRAME) from frame `first`
    uint32_t dfirst, dcount;  // INPUT: digests from frame dfirst
    uint32_t dump;            // FRAME: frame + 1 whose memory every copy should save (0 = none)
    uint32_t start;           // FRAME / PONG: the input delay + 1 the host picked (0 = not yet). HELLO: the one we got
    uint32_t rtt;             // HELLO: the guest's ping so far (ms), PONG: the time the HELLO carried, echoed
    uint32_t waiting;         // FRAME: seats the host is waiting for (bit per seat), so guests can say who
    uint32_t ended;           // FRAME: seat + 1 that left; the match is over for everyone (0 = going on)
    uint32_t seats;           // FRAME / PONG once started: how many play (the room decides it at Start)
    // Lobby v2 group 3: the latest buffer change (FRAME: from frame dchg_at on, every PC reports dchg_d frames ahead;
    // 0 = none yet) and the live ping (FRAME: tstamp = the host's clock, ping = this guest's ping in ms; INPUT:
    // techo = the newest tstamp the guest has, thold = ms it held it before this packet).
    uint32_t dchg_at, dchg_d;
    uint32_t tstamp, ping, techo, thold;
    // Lobby v2 group 5: FRAME / PONG once started: the ports (a byte per game port: 0 = CPU, else seat * 4 +
    // controller + 1). The host makes every agreed packet from it, so a change mid-match is on the same frame
    // everywhere by itself; the players use it to show who has which port and to count the controllers.
    uint32_t pmap;
    // Lobby v2 group 6 (network modes). FRAME / PONG: mode (MODE_*). FRAME: golf: from frame golf_at golf_seat makes
    // the frames, golf_prev before it (golf_seq counts the hand-overs); golf_stop = 1: you make the frames now, stop
    // (someone else gets control); made_has = the agreed frames the host has. INPUT: golf_stopped = the frame this
    // golfer stopped before (0 = not stopped); golf_req = 1: this PC asks for control; rhas = each seat's reports this
    // guest has (RELAY). RELAY: rseat = whose reports.
    uint32_t mode, golf_at, golf_seat, golf_prev, golf_seq, golf_stop, golf_stopped, golf_req, made_has, rseat;
    uint32_t rhas[MAX_SEATS];
    // Lobby v2 group 7 (repair). FRAME: rs_seq / rs_at: repair number rs_seq is at frame rs_at (0 = none for you).
    // INPUT: rs_done = the repair this guest finished (rs_ok = 1: its memory matches the host's now; rs_n = bytes
    // taken), rs_missed = one it heard of too late (it was past that frame). RSYNC: rs_seq, rs_kind (RS_*), rs_n.
    uint32_t rs_seq, rs_at, rs_kind, rs_n, rs_done, rs_ok, rs_missed;
} NetHead;

static SOCKET g_sock = INVALID_SOCKET;
static struct sockaddr_in g_peer[MAX_SEATS];  // host: each guest's address (learned); guest: [0] = the host
static int g_peer_known[MAX_SEATS];
static uint64_t g_key;
static int g_net_dead;
static uint32_t g_ping[MAX_SEATS];       // ping in ms (90th percentile of the hello round trips): host = each guest's,
static uint32_t g_ping_worst;            // guest = its own at [g_seat]; worst = the one the delay was picked from
// Waiting for the other PCs, a little at a time so the mod can show who we wait for (NetPending / NetResume).
static int g_pending;                    // this frame's agreed packet isn't here yet
static DWORD g_pend_start, g_pend_sent;  // when this frame's wait began; when we last resent
static uint32_t g_pend_local, g_pend_pads[PAD_WORDS];  // this frame's own flags / controllers (if the match ends)
static uint32_t g_ended;                 // seat + 1 that left: the match ended (this PC plays on alone)
#define ENDED_HOST 11       // g_ended: the host ended the match (it left, or pressed End match / Leave)
#define END_TIMEOUT 0       // g_end_kind: how this PC's g_ended came about: nothing heard for too long
#define END_BYE 1           //   the player said goodbye (Leave)
#define END_CHOSEN 2        //   we pressed End match
static int g_end_kind;
static void match_ui_setup(void);  // (matchbox.c; net_setup calls it)
static uint32_t g_host_waiting;          // guest: the host's latest "waiting for" seats
static DWORD g_host_heard;               // guest: when the host's last packet came
static DWORD g_give_up = 60000;          // ms without the missing player's packets before the match ends
// Host: every seat's reports by target frame, and how far each is contiguous (frames < D never get reports).
static uint32_t g_rep[MAX_SEATS][NET_RING][REP_WORDS];
static uint32_t g_rep_upto[MAX_SEATS];
static NetDigest g_dig[MAX_SEATS][NET_RING];  // fingerprints by frame (host: own = [0]; guests' as they arrive)
static uint32_t g_dig_upto[MAX_SEATS];          // contiguous frames with a fingerprint
static uint32_t g_cmp_next;                    // host: next frame to compare
static uint32_t g_agreed[NET_RING][AGR_WORDS];  // agreed packets by frame
static uint32_t g_agreed_upto;                 // contiguous agreed frames (made here or received)
// Network modes (Lobby v2 group 6; docs/netplay-lobby-v2.md section 14). Reports are kept by the frame they were made
// at. Fair: the host makes frame f once every PC's report from f - buffer is in (as before). Host: the host makes
// frame f at its own frame f with its own report from f (no delay for it) and each player's next report in order
// (theirs arrive a ping later); it waits for a player only when one is more than the max buffer behind. Golf: as
// Host, but the PC with control makes the frames (players' reports reach it through the host). Auto golf: control
// is the turn player's on the board (worked out by every PC from game memory), Fair or Host otherwise.
enum { MODE_FAIR = 0, MODE_HOST = 1, MODE_GOLF = 2, MODE_AUTO_FAIR = 3, MODE_AUTO_HOST = 4, MODE_N = 5 };
static const char* MODE_NAME[MODE_N] = {"Fair", "Host", "Golf", "Auto golf (Fair between turns)",
                                        "Auto golf (Host between turns)"};
static int g_mode;                    // locked at Start (every PC: the host's)
#define MAKER_FAIR (-1)               // maker_of: the host, once every report from `buffer` frames ago is in
#define AUTO_LEAD 30                  // auto golf: the turn read at frame n decides who makes frame n + 30 (1 s)
#define BACKLOG 3                     // a player's reports more than this many behind its newest are skipped
static int8_t g_auto[NET_RING];       // auto golf: who makes each frame (-1 = the fallback)
static uint32_t g_auto_upto;          //   known below this frame
static int g_auto_said = -2;          //   (the log: the last one said)
static uint32_t g_golf_at, g_golf_seq;  // golf: from g_golf_at g_golf_seat makes the frames, g_golf_prev before
static int g_golf_seat, g_golf_prev;
static int g_golf_want = -1;          // host: the PC to hand control to (-1 = none)
static int g_golf_asked;              // host: the golfer was asked to stop
static uint32_t g_golf_stop_at;       // this PC was the golfer and stopped: it makes nothing from here (0 = no)
static volatile LONG g_golf_req;      // this PC asks for control (F7 in the game, the launcher's button)
static DWORD g_golf_req_t;            // guest: asking since (sent for 2 s)
static uint32_t g_mk_d;               // host: the buffer the newest Fair frame was made with
static int g_made_any;                // guest: made frames (sends them to the host)
static uint32_t g_made_has;           // guest: agreed frames the host has
static uint32_t g_rel_has[MAX_SEATS][MAX_SEATS];  // host: [guest][seat] reports the guest has (RELAY)
static uint32_t g_lag_sum, g_lag_n, g_lag_max;  // guest: agreed frames here but not played yet (how far behind)
static uint32_t g_guest_has[MAX_SEATS];        // host: agreed frames each guest has confirmed
static uint32_t g_host_has_rep, g_host_has_dig;  // guest: what the host has confirmed of ours
static uint32_t g_wait_ms, g_wait_frames;      // time spent waiting for the other side (after the first 2 s)
// The buffer during the match (Lobby v2 group 3). The host decides a change while it makes the agreed packet of
// frame A-1 (so every packet that carries it, and every later one, says so) and every PC switches when it starts
// frame A. Going up: this PC repeats its last report for the frames between (as Dolphin does). Going down: the
// reports already sent for the next frames stay, and this PC sends nothing new until its new target is past them.
// Every PC applies the same rule on the same frame, so the agreed packets are the same everywhere.
#define NONE_FROM 0xFFFFFFFFu
static uint32_t g_dchg_at, g_dchg_d;           // the latest change (0 = none)
static uint32_t g_dchg_want;                   // host: a change to make (0 = none)
static char g_dchg_who[48];                    // host: who asked for it
static volatile LONG g_buf_req;                // a change asked for (F6 box: 1-20; host only)
static uint32_t g_from_now = NONE_FROM;        // this frame's agreed packet carries reports made at this frame
static uint32_t g_ping_live[MAX_SEATS];        // ms during the match: host = each guest's; guest = own at [g_seat]
static uint32_t g_tstamp_in;                   // guest: the host's newest clock stamp
static DWORD g_tstamp_at;                      //   ... and when it came
static uint32_t g_test_buf[16], g_test_buf_n;  // tests (MP3NET_TEST_BUF=3,6,2): the host changes it every 10 s
static long g_room_dset = -1;                  // host: the launcher's buffer setting as last seen in the match
static uint32_t g_wait_max;                    // longest single wait (ms)
// MP3NET_SNAPS=K (tests): keep the last K frames' RDRAM, so that when the host finds a difference (a few frames
// late) every copy can still save that frame's memory for rdiff. K x 8 MB of memory.
static uint8_t* g_snap;
static uint32_t g_snap_n, g_snap_frame[64];
static uint32_t g_dump_req;  // host: frame + 1 to save, sent to every guest; guest: the one it saved
static void snap_save(uint32_t f, const char* why) {
    char path[MAX_PATH];
    if (!g_snap || g_snap_frame[f % g_snap_n] != f) {
        say("frame %u: memory for it is no longer kept (MP3NET_SNAPS too small)\n", f);
        return;
    }
    snprintf(path, sizeof path, "%s\\autopsy-f%u-seat%d.bin", g_dir, f, g_seat);
    FILE* fo = fopen(path, "wb");
    if (!fo) return;
    fwrite(g_snap + (size_t)(f % g_snap_n) * RDRAM_SIZE, 1, RDRAM_SIZE, fo);
    fclose(fo);
    say("frame %u: saved RDRAM (%s): %s\n", f, why, path);
}
#define NET_WAIT_FROM 60                       // frames before this wait for the other copies to start: not counted

// ---- Repair (Lobby v2 group 7): the settings and state (the code is next to host_compare) ----
#define RS_PIECE 256u
#define RS_PIECES (RDRAM_SIZE / RS_PIECE)              // 32768
#define RS_PER_AREA (BUCKET_SIZE / RS_PIECE)           // 128 pieces in an area
#define RS_MAX_AREAS 100                               // more differ than this (3 MB): not repairable this way
#define RS_TRIES 3
#define RS_CHECK 60                                    // frames after R that must match
#define RS_GIVE_UP 20000                               // ms a player's game waits at R before giving up
#define RS_PER_PKT 6                                   // pieces in one RSYNC packet
enum { RS_AREAS = 1, RS_DIFF = 2, RS_ASK_PFP = 3, RS_PFP = 4, RS_ASK_PCS = 5, RS_PCS = 6 };
static uint8_t* g_rs_mem;              // this PC's memory at R, noise blanked (made at the first repair: 8 MB)
static uint32_t g_rs_seq, g_rs_at;     // the repair now: its number and frame R (host: 0 = none running)
static int g_rs_seat = -1;             // host: whose game it repairs
static int g_rs_have;                  // host: reached R (g_rs_mem, g_rs_area are R's)
static uint64_t g_rs_area[BUCKETS];    // host: its area fingerprints at R
static uint64_t g_rs_their[BUCKETS];   // host: the player's
static uint32_t g_rs_their_got;        //   (bit 0: areas 0-127 came, bit 1: 128-255)
static int g_rs_ndiff = -1;            // the areas that differ (-1 = not known yet)
static uint32_t g_rs_diff[RS_MAX_AREAS];
static uint64_t g_rs_dhash[RS_MAX_AREAS];  // guest: the host's fingerprint of each of them
static DWORD g_rs_t;                   // when it started (host: scheduled; guest: stopped at R)
static int g_rs_tries[MAX_SEATS];      // host: repairs so far, per seat
static uint32_t g_rs_last[MAX_SEATS];  // host: the R of the seat's latest repair (differences up to it are known)
static uint32_t g_rs_check[MAX_SEATS]; // host: frames up to this must match (0 = not checking)
static uint32_t g_rs_kb[MAX_SEATS];    // host: what the latest repair sent (bytes)
static int g_rs_off;                   // MP3NET_NO_REPAIR=1: never repair (only the out-of-step line, as before)
static int g_rs_test_skip;             // MP3NET_TEST_REPAIR_SKIP=1 (guest): take the pieces but don't write them
// guest
static int g_rs_stage;                 // 0 none, 1 told (going to R), 2 stopped at R, repairing
static uint32_t g_rs_done, g_rs_ok, g_rs_bytes, g_rs_missed;  // for the host (INPUT)
static uint8_t g_rs_pfp_got[RS_MAX_AREAS];
static uint8_t g_rs_need[RS_PIECES / 8], g_rs_got[RS_PIECES / 8];
static uint32_t g_rs_need_n, g_rs_got_n, g_rs_ask_goal;
static DWORD g_rs_sent;
static uint32_t g_played;              // frames whose agreed packet this PC has used (frame g_played is next)

// ---- Restart from this turn (Lobby v2 group 7b, docs/netplay-lobby-v2.md section 17) ----
// When a repair can't fix a game (or the host presses "Restart from this turn"), every game closes and opens again with
// the host's save as it was at the start of the last turn (Mario Party saves the board then, if the party's save
// setting allows), everyone comes back to the same room by itself, the match starts again with the same ports, and
// the players pick "continue" in the game's own menu.
#define ENDED_RESTART 12      // g_ended / FRAME ended: the host restarts the match (not a player leaving)
static volatile LONG g_restart_req;     // host: restart now (1 = the launcher's button, 2 = the repair gave up)
static int g_restart_said_no;           // host: said why it can't (once per match)
static uint32_t g_turn_saves;           // WriteEeprom calls while a board is on (the party's turn saves)
static FILETIME g_turn_saved_ft;        // when the last one happened (the file must be at least this new)
static wchar_t g_restart_save[MAX_PATH];  // MP3NET_RESTART_SAVE: host, after a restart: the save to send and play on
// MP3NET_AUTO_START ("n|name/c|name/c|name/c|name/c", "" = computer): host, after a restart: start by itself once the
// n PCs are back, with these ports. MP3NET_REJOIN=1: player, after a restart: wait longer for the room, Ready at once.
static int g_plan_n;
static char g_plan_name[4][48];
static int g_plan_ctl[4];
static DWORD g_plan_t;
static int g_rejoin;
// Guest: the host's start (input delay) taken. Before it, a FRAME that says the match ended is dropped: after a restart
// the room keeps its code, so its key too, and the old host's last "restarting" FRAMEs could reach the new game and
// look like the new match starting (punch_packet).
static int g_start_seen;

static const uint8_t* g_rdram;

static uint64_t key_hash(const char* s) {
    uint64_t h = 0xCBF29CE484222325ull;
    for (; *s; s++) h = (h ^ (uint8_t)*s) * 0x100000001B3ull;
    return h;
}

static void head_init(NetHead* h, uint32_t type, uint32_t seat);
static void net_send(int to, const NetHead* h, const void* body, size_t len);

// The input delay from the ping: a report has to reach the host and come back as part of the agreed packet (one
// round trip, even for a guest's own buttons) within D game frames (the game runs at 30 a second: 33.3 ms each).
// 15 ms spare for the resend timer and frame timing. 2 to 20 frames: at 1 there is no room at all for one PC's
// short hitch (the step 5 two-PC test, ping 0, delay 1: each PC's 60-110 ms hitches made the other wait, in bursts).
static uint32_t delay_for_ping(uint32_t ms) {
    uint32_t d = ((ms + 15) * 3 + 99) / 100;
    return d < 2 ? 2 : d > 20 ? 20 : d;
}

static uint32_t percentile90(const uint32_t* v, uint32_t n) {
    uint32_t s[64];
    if (n == 0) return 0;
    if (n > 64) n = 64;
    memcpy(s, v, n * 4);
    for (uint32_t i = 1; i < n; i++) {
        uint32_t x = s[i], j = i;
        for (; j > 0 && s[j - 1] > x; j--) s[j] = s[j - 1];
        s[j] = x;
    }
    return s[(n * 9) / 10 < n ? (n * 9) / 10 : n - 1];
}

// Before the first frame: each guest sends "hello" every 20 ms and the host answers each at once, so the guest
// measures its ping (round trip). Once every guest has 25 answers, the host picks the input delay from the worst ping
// (or keeps the number MP3NET_DELAY gave) and puts it in every answer and frame packet; a guest starts when it hears
// it. Gives up after 3 minutes (a player who never came: the old way, delay as set).
#define HS_SAMPLES 25
#define now_ms() GetTickCount()
static void pop_say(const char* text);
static RoomShm* g_room;              // the launcher's room block (room.c), or NULL
static volatile LONG g_rm_asking;    // player: the mods question is waiting for the launcher's answer
#include "gameset.c"  // the game set: what must match on every PC (Phase 3)
#include "modfix.c"   // a guest getting the host's mods (Phase 3 step 3)
#include "punch.c"    // connecting with invite / reply codes, no port forwarding (Phase 4 step 1)
#include "room.c"     // the room, shown in the launcher (UI milestone step 1)
static void ov_line(int kind, const char* name, const char* text);  // (overlay.c)
#include "msg.c"      // reliable messages + the room's chat (Lobby v2 group 1)

// The launcher's look (dark slate, 2026-12-08) for our in-match windows too: its theme.c, with what it expects.
// These windows have no top band (g_win = none), fixed pixel sizes (S(x) = x) and their own fonts.
static HWND g_th_no_page;
static HFONT g_th_dll_font;
#define g_win g_th_no_page
#define g_font g_th_dll_font
#define g_dpi 96
#define S(x) (x)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "../mp3_online/theme.c"
#pragma clang diagnostic pop
#undef S
#undef g_dpi
#undef g_font
#undef g_win
static void th_dll_init(void) {  // (once; any thread)
    static volatile LONG done;
    if (InterlockedExchange(&done, 1) == 0) th_init();
}

// A guest's game set, sent while connecting: same as the host's -> 1, different -> 2 (lines say what).
static int set_check(const GameSet* host, const GameSet* guest, int you, int player, char* problem, size_t cap) {
    char lines[8][160];
    int n = gs_diff(host, guest, you, player, lines, 8);
    if (n == 0) return 1;
    say("network: %s game differs from the host's:\n", you ? "this" : "a guest's");
    for (int i = 0; i < n && i < 8; i++) say("    %s\n", lines[i]);
    if (n > 8) say("    (and %d more)\n", n - 8);
    snprintf(problem, cap, "%s%s%s%s", lines[0], n > 1 ? ". " : "", n > 1 ? lines[1] : "",
             n > 2 ? " (and more: see the log)" : "");
    return 2;
}
static int set_read(const char* pkt, int n, GameSet* out) {  // a PK_SET's body -> out; 0 = malformed
    memset(out, 0, sizeof *out);
    if (n < (int)(sizeof(NetHead) + 4)) return 0;
    memcpy(&out->n, pkt + sizeof(NetHead), 4);
    if (out->n > GS_MAX || n < (int)(sizeof(NetHead) + 4 + out->n * sizeof(GsItem))) return 0;
    memcpy(out->it, pkt + sizeof(NetHead) + 4, out->n * sizeof(GsItem));
    for (uint32_t i = 0; i < out->n; i++) {
        out->it[i].id[sizeof out->it[i].id - 1] = 0;
        out->it[i].ver[sizeof out->it[i].ver - 1] = 0;
    }
    return 1;
}

// Everyone plays on the host's save (Phase 3 step 2). The game reads its save at frame 3 (the netplay mod logs it),
// after the connection is made at frame 0. The host reads its save file as the game would (the file, else its
// .bak, else all zeros: the runtime's read_save_file) and sends it; a guest writes it to
// <data>\saves\mp3_netplay\online.bin and the mod then calls recomp_change_save_file("online"), so the game reads
// the host's save and the match's saves go to that file: the guest's own save is never touched.
#define SAVE_SIZE 2048  // 16 Kbit EEPROM
static uint32_t g_save_ev[32][2], g_save_ev_n, g_save_ev_said;  // the game's save code, as it runs (NetSaveEvent)
static uint8_t g_save_buf[SAVE_SIZE];
static int g_have_host_save;  // guest: online.bin holds the host's save
// Lobby v2 group 4: which save (SAVE_*, room_shared.h). The host sends all zeros for SAVE_NONE. When the host picks
// another mode in the room, g_save_gen goes up: players get the new save (PK_SAVE count = gen, their HELLO says the
// gen they have in `dump`), and Start waits until everyone has it. At Start the host plays on online.bin too, so its
// own save file is never changed during the match (SAVE_KEEP: the launcher offers to keep it afterwards).
static int g_save_mode = -1;            // host: as last read from the room (-1 = not yet)
static uint32_t g_save_gen;             // host: the save now; player: the one in online.bin
static const char* save_words(int m) {
    return m == SAVE_NONE ? "a new, empty save (nothing unlocked)"
         : m == SAVE_KEEP ? "the host's save; the host can keep what this match saves"
                          : "the host's save; nothing from this match is kept";
}
static int g_save_switch;     // guest: the mod should switch to it (NetSaveSwitch)
static void save_load_own(void) {
    wchar_t path[MAX_PATH];
    FILE* f;
    memset(g_save_buf, 0, sizeof g_save_buf);
    swprintf(path, MAX_PATH, L"%ls\\saves\\marioparty3.n64.us.1.0.bin", g_data_dir);
    if (g_restart_save[0]) wcscpy(path, g_restart_save);  // (after a restart: the match's save, from its last turn)
    f = _wfopen(path, L"rb");
    if (!f) {
        wcscat(path, L".bak");
        f = _wfopen(path, L"rb");
    }
    if (f) {
        fread(g_save_buf, 1, sizeof g_save_buf, f);
        fclose(f);
    }
}
static int save_write_online(const uint8_t* data) {
    wchar_t path[MAX_PATH];
    FILE* f;
    swprintf(path, MAX_PATH, L"%ls\\saves", g_data_dir);
    CreateDirectoryW(path, NULL);
    swprintf(path, MAX_PATH, L"%ls\\saves\\mp3_netplay", g_data_dir);
    CreateDirectoryW(path, NULL);
    swprintf(path, MAX_PATH, L"%ls\\saves\\mp3_netplay\\online.bin", g_data_dir);
    f = _wfopen(path, L"wb");
    if (!f) return 0;
    if (fwrite(data, 1, SAVE_SIZE, f) != SAVE_SIZE) {
        fclose(f);
        return 0;
    }
    return fclose(f) == 0;
}
static void save_code(const uint8_t* data, char hx[17]) {
    Sha s;
    uint8_t c[16] = {0};
    if (sha_begin(&s)) {
        sha_add(&s, data, SAVE_SIZE);
        sha_end(&s, c);
    }
    hex8(c, hx);
}
// ---- The recording's head (Lobby v2 group 4) ----
#pragma pack(push, 1)
typedef struct {
    char ver[16];            // NETPLAY_VERSION that made it
    uint32_t seats;          // players (the controller count every PC used); 0 = not a network match
    uint32_t delay0;         // the buffer at the start
    uint32_t has_save;       // 1 = save[] is the save everyone played on
    uint32_t save_mode;      // SAVE_* (room matches)
    char names[4][48];       // the players' names (UTF-8; "" = unknown)
    uint8_t save[SAVE_SIZE];
    GameSet set;             // the game set it was played with
} RecHead;
#pragma pack(pop)
static uint32_t g_play_seats;   // replay: the recording's player count (0 = leave the game's count alone)
static DWORD g_play_end_t;      // replay: when the recording ended (the note goes away after a while)

static void rec_open(void) {
    RecHead h;
    if (!g_rec_path[0] || g_rec_out) return;
    g_rec_out = fopen(g_rec_path, "wb");
    if (!g_rec_out) {
        say("record: can't write %s\n", g_rec_path);
        return;
    }
    memset(&h, 0, sizeof h);
    snprintf(h.ver, sizeof h.ver, "%s", NETPLAY_VERSION);
    h.seats = g_net ? (uint32_t)(g_nports ? g_nports : g_seats) : 0;  // (the controller count every game used)
    h.delay0 = g_delay;
    h.has_save = g_net ? 1u : 0u;  // network: everyone played on g_save_buf (the host's, or all zeros)
    h.save_mode = (uint32_t)(g_save_mode < 0 ? SAVE_HOST : g_save_mode);
    if (h.has_save) memcpy(h.save, g_save_buf, SAVE_SIZE);
    if (g_room)
        for (int i = 0; i < 4 && i < ROOM_SEATS; i++)
            WideCharToMultiByte(CP_UTF8, 0, g_room->p[i].name, -1, h.names[i], sizeof h.names[i] - 1, NULL, NULL);
    if (!g_set_ready) gs_build();
    h.set = g_set;
    fwrite("MP3REC2\0", 1, 8, g_rec_out);
    fwrite(&h, sizeof h, 1, g_rec_out);
    fflush(g_rec_out);
    say("record: %s (%u players, buffer %u, save %s)\n", g_rec_path, h.seats, h.delay0, h.has_save ? "kept in it" : "none");
}

// Plays FILE back: reads it, checks this copy's game set against the recording's, puts its save in place.
static void replay_open(const char* file) {
    FILE* f = fopen(file, "rb");
    char magic[8];
    long len;
    int v2 = 0;
    RecHead h;
    memset(&h, 0, sizeof h);
    if (!f || fread(magic, 1, 8, f) != 8 || (memcmp(magic, "MP3REC1\0", 8) && memcmp(magic, "MP3REC2\0", 8))) {
        if (f) fclose(f);
        if (g_play_report) fprintf(g_play_report, "replay %s: not a recording\n", file);
        MessageBoxA(NULL, "This file isn't a Mario Party 3 Online replay, or it can't be read.", "Replay",
                    MB_OK | MB_ICONWARNING | MB_TOPMOST);
        return;
    }
    v2 = magic[6] == '2';
    if (v2 && fread(&h, sizeof h, 1, f) != 1) v2 = -1;
    fseek(f, 0, SEEK_END);
    len = ftell(f) - 8 - (v2 ? (long)sizeof h : 0);
    fseek(f, 8 + (v2 ? (long)sizeof h : 0), SEEK_SET);
    if (v2 == 1) {
        char lines[4][160], msg[900];
        int nd;
        gs_build();
        nd = gs_diff(&h.set, &g_set, 1, 0, lines, 4);
        if (nd) {
            int n = snprintf(msg, sizeof msg,
                             "This replay was recorded with a different game set-up, so it would not play the same:\n\n");
            for (int i = 0; i < nd && i < 4; i++) n += snprintf(msg + n, sizeof msg - n, "  %s\n", lines[i]);
            snprintf(msg + n, sizeof msg - n, "\n(Recorded with Mario Party 3 Online %.15s.)", h.ver);
            if (g_play_report) {
                fprintf(g_play_report, "replay %s: REFUSED, the game set differs:\n%s\n", file, msg);
                fclose(g_play_report);
                g_play_report = NULL;
            }
            fclose(f);
            MessageBoxA(NULL, msg, "Replay", MB_OK | MB_ICONWARNING | MB_TOPMOST);
            TerminateProcess(GetCurrentProcess(), 0);
        }
        g_play_seats = h.seats;
        if (h.seats >= 1 && h.seats <= 4) g_seats = (int)h.seats;  // (the controller count the match used)
        if (h.has_save && save_write_online(h.save)) g_save_switch = 1;  // the mod switches to it (NetSaveSwitch)
    }
    if (v2 >= 0) {
        uint32_t want = (uint32_t)(len / (long)(v2 ? sizeof(RecFrame) : sizeof(RecFrame1)));
        g_play = (RecFrame*)malloc(want * sizeof(RecFrame) + 1);
        if (g_play && v2) {
            g_play_n = (uint32_t)fread(g_play, sizeof(RecFrame), want, f);
        } else if (g_play) {
            RecFrame1 o;
            for (g_play_n = 0; g_play_n < want && fread(&o, sizeof o, 1, f) == 1; g_play_n++) {
                RecFrame* p = &g_play[g_play_n];
                p->frame = o.frame, p->rnd_seed = o.rnd_seed, p->flags = o.flags, p->from = o.frame;
                memcpy(p->pads, o.pads, sizeof p->pads);
            }
        }
    }
    fclose(f);
    if (g_play && !g_play_n) {
        free(g_play);
        g_play = NULL;
    }
    if (g_play_report) {
        fprintf(g_play_report, "replay %s: %u frames (format %d", file, g_play ? g_play_n : 0, v2 ? 2 : 1);
        if (v2 == 1)
            fprintf(g_play_report, "; made by %.15s, %u players, buffer %u, save %s; %s / %s / %s / %s", h.ver, h.seats,
                    h.delay0, h.has_save ? "in it" : "none", h.names[0], h.names[1], h.names[2], h.names[3]);
        fprintf(g_play_report, ")\n");
        fflush(g_play_report);
    }
}

// The mod asks once, right after the first frame's connecting: 1 = switch to the host's save now.
EXPORT void NetSaveSwitch(uint8_t* rdram, recomp_context* ctx) {
    char buf[8];
    (void)rdram;
    if (g_save_switch && GetEnvironmentVariableA("MP3NET_NO_HOST_SAVE", buf, sizeof buf)) {  // tests only
        say("frame %u: MP3NET_NO_HOST_SAVE: keeping this PC's own save (test)\n", g_frame);
        g_save_switch = 0;
    }
    ctx->r[2] = (gpr)g_save_switch;
    if (g_save_switch) say("frame %u: playing on the host's save (saves\\mp3_netplay\\online.bin)\n", g_frame);
    if (g_save_switch && g_save_ev_n)
        say("WARNING: the game had already read its own save; the PCs' games may differ\n");
    g_save_switch = 0;
}

static void net_handshake(void) {
    DWORD t0 = GetTickCount(), last = 0, decided_at = 0;
    uint32_t got[MAX_SEATS] = {0}, acked[MAX_SEATS] = {0}, samples[64], ns = 0, start = 0;
    int heard_any = 0, bad_key = 0, bad_seat = 0;  // for the box: anything from the other side; why it can't join
    char problem[400] = "";
    int set_state[MAX_SEATS] = {0};  // host: each guest's game set (0 not yet, 1 same, 2 different); guest: [0] = host's
    char set_problem[MAX_SEATS][400];
    DWORD set_sent = 0;
    int save_ok[MAX_SEATS] = {0};  // host: the guest has our save (its HELLO says so)
    uint32_t save_parts = 0;       // guest: halves of the host's save that came (bit per half)
    // Step 3. Host: each guest's set (a hash, to see it change when the guest comes back after getting mods), what its
    // HELLO says (bit 1 = got our mods, restarting; bit 2 = said No), when it last asked for files, bytes sent.
    uint64_t set_hash[MAX_SEATS] = {0};
    uint32_t guest_fix[MAX_SEATS] = {0}, sent_bytes[MAX_SEATS] = {0};
    DWORD fetch_at[MAX_SEATS] = {0}, fix_tick = 0;
    static uint8_t* file_data[GF_MAX];  // host: files read when first asked for
    static GameSet host_set;            // guest: the host's
    DWORD alive = t0;                   // the give-up timer: restarted while mods are being asked about / sent
    // the room (room.c): host = start pressed this turn; player = the host's player count at the start, when the host
    // was last heard, when the room was last sent / shown
    int rm_start_now = 0, rm_can_start = 0, rm_k = 0;
    int rejoin_asks = 0;    // (after a restart: places asked for again, see PK_ROOM)
    DWORD rejoin_ask_at = 0;
    const char* rm_port_why = "";
    int rm_was_present[MAX_SEATS] = {0}, rm_said_diff[MAX_SEATS] = {0}, rm_kicked_now[MAX_SEATS] = {0};
    char rm_was_name[MAX_SEATS][48];
    // Lobby v2 group 2. Host: each player's game set as it came (the game check table), players being checked again
    // (when asked; 0 = not), when Check again was last pressed. Player: restarting only to use the host's options; the
    // launcher already did that once for this room (MP3NET_OPTS_APPLIED: not again, so it can't loop).
    static GameSet gset[MAX_SEATS];
    int gset_ok[MAX_SEATS] = {0}, chk_round = 0;
    DWORD chk_pending[MAX_SEATS] = {0}, chk_at = 0;
    int opts_only = 0, opts_tried = GetEnvironmentVariableA("MP3NET_OPTS_APPLIED", NULL, 0) > 0;
    uint32_t final_seats = 0;
    DWORD rm_host_heard = 0, rm_sent = 0, rm_shown = 0, rm_no_connect_at = 0;
    char rm_why[400] = "";
    // a player's place in the room given up (left, removed, silent): everything about that seat starts over
#define RM_FREE(s)                                                                                                    \
    do {                                                                                                              \
        g_seat_taken[s] = 0, g_guest_has_reply[s] = 0, g_seat_note_at[s] = 0, g_peer_known[s] = 0;                   \
        memset(g_seat_gid[s], 0, 8);                                                                                  \
        got[s] = 0, acked[s] = 0, set_state[s] = 0, set_hash[s] = 0, save_ok[s] = 0, guest_fix[s] = 0;               \
        fetch_at[s] = 0, sent_bytes[s] = 0, set_problem[s][0] = 0;                                                    \
        g_rm_ready[s] = 0, g_rm_name[s][0] = 0, g_rm_heard[s] = 0, g_ping[s] = 0, g_rm_hello_t[s] = 0;               \
        g_rm_ver[s][0] = 0, rm_said_diff[s] = 0;                                                                      \
        gset_ok[s] = 0, chk_pending[s] = 0, g_chk_sent[s] = 0;                                                        \
        msg_reset(s);                                                                                                 \
    } while (0)
    memset(set_problem, 0, sizeof set_problem);
    memset(rm_was_name, 0, sizeof rm_was_name);
    for (int s = 0; s < MAX_SEATS; s++) msg_reset(s);
    gs_build();
    if (g_net == 1) {
        char hx[17];
        save_load_own();
        save_code(g_save_buf, hx);
        say("network: sending this PC's save to the others (code %s)\n", hx);
    }
    char pkt[2048];
    punch_start();
    for (;;) {
        fd_set rs;
        struct timeval tv = {0, 5000};
        struct sockaddr_in from;
        int fl = sizeof from, n;
        DWORD now;
        FD_ZERO(&rs);
        FD_SET(g_sock, &rs);
        select(0, &rs, NULL, NULL, &tv);
        while ((n = recvfrom(g_sock, pkt, sizeof pkt, 0, (struct sockaddr*)&from, &fl)) >= 0) {
            NetHead h, r;
            char who[INET_ADDRSTRLEN] = "?";
            fl = sizeof from;
            if (punch_packet(pkt, n, &from)) continue;  // STUN answers, punch packets (codes)
            if (n < (int)sizeof h) continue;
            memcpy(&h, pkt, sizeof h);
            inet_ntop(AF_INET, &from.sin_addr, who, sizeof who);
            if (h.magic != NET_MAGIC) continue;  // not our game's
            if (g_room && g_net == 1 && rm_from_kicked(&from)) continue;  // removed from the room just now
            heard_any = 1;
            if (h.key_lo != (uint32_t)g_key || h.key_hi != (uint32_t)(g_key >> 32)) {  // a player with another password
                if (!bad_key) {
                    say("network: %s tried to join with a different room password\n", who);
                    snprintf(problem, sizeof problem, "%s is using a different room password", who);
                }
                bad_key = 1;
                continue;
            }
            if (g_net == 1 && (h.type == PK_HELLO || h.type == PK_INPUT) && (h.seat < 1 || h.seat >= (uint32_t)g_seats)) {
                if (!bad_seat) {
                    say("network: %s joined as player %u, but this game has %d players\n", who, h.seat + 1, g_seats);
                    snprintf(problem, sizeof problem, "%s chose player %u, but this game has %d players", who,
                             h.seat + 1, g_seats);
                }
                bad_seat = 1;
                continue;
            }
            if (g_room && g_short && g_net == 1 && h.seat >= 1 && h.seat < (uint32_t)g_seats) {
                if (!g_seat_taken[h.seat]) {  // its place was given up (silent too long): it has to join again
                    if (h.type == PK_HELLO) {
                        head_init(&r, PK_ROOM, h.seat);
                        r.first = 3;
                        sendto(g_sock, (const char*)&r, sizeof r, 0, (const struct sockaddr*)&from, sizeof from);
                    }
                    continue;
                }
                g_rm_heard[h.seat] = now_ms();
            }
            if (g_net == 1 && h.type == PK_BYE && h.seat >= 1 && h.seat < (uint32_t)g_seats) {
                int s = (int)h.seat;
                if (g_seat_taken[s] || g_peer_known[s]) say("network: player %d (%s) left the room\n", s + 1, g_rm_name[s]);
                RM_FREE(s);
                continue;
            }
            if (h.type == PK_MSG) {  // reliable messages (msg.c): the room's chat
                if (g_net == 1 && h.seat >= 1 && h.seat < (uint32_t)g_seats && g_peer_known[h.seat])
                    msg_packet((int)h.seat, &h, pkt, n, rm_deliver);
                else if (g_net == 2 && h.seat == (uint32_t)g_seat)
                    msg_packet(0, &h, pkt, n, rm_deliver);
                continue;
            }
            if (g_net == 2 && h.type == PK_ROOM && h.seat == (uint32_t)g_seat) {
                if (h.first == 0 && n >= (int)(sizeof h + sizeof(RoomWire))) {
                    memcpy(&g_rm_wire, pkt + sizeof h, sizeof g_rm_wire);
                    for (int i = 0; i < ROOM_SEATS; i++) g_rm_wire.p[i].name[sizeof g_rm_wire.p[i].name - 1] = 0;
                    g_rm_have_wire = 1;
                    if (g_rm_wire.save_gen != (uint8_t)g_save_gen && g_have_host_save) {  // the host has another save
                        say("network: the host picked another save: getting it\n");
                        g_have_host_save = 0;
                        g_save_switch = 0;
                        save_parts = 0;
                    }
                } else if (h.first == 3 && g_room && g_rejoin && g_short && rejoin_asks < 3) {
                    // after a restart: the room keeps its code, so its mailbox too, and the host may have given our
                    // place to our own old join note and freed it before this game got there. Ask for a place again.
                    if (now_ms() - rejoin_ask_at > 5000) {
                        rejoin_asks++;
                        rejoin_ask_at = now_ms();
                        say("network: the host freed our place before we got there (after the restart): asking again\n");
                        punch_ask_again();
                    }
                } else if (h.first >= 1 && h.first <= 3 && g_room) {
                    if (h.first == 1 && n > (int)sizeof h + 1) {  // with the host's reason
                        char why[100], t[200];
                        int k = n - (int)sizeof h < (int)sizeof why - 1 ? n - (int)sizeof h : (int)sizeof why - 1;
                        memcpy(why, pkt + sizeof h, (size_t)k);
                        why[k] = 0;
                        rm_clean(why);
                        if (why[0]) {
                            snprintf(t, sizeof t, "The host removed you from the room: %s", why);
                            room_end_say(t);
                            room_quit("removed from the room (with a reason)");
                        }
                    }
                    room_end_say(h.first == 1   ? "The host removed you from the room."
                                 : h.first == 2 ? "The host closed the room."
                                                : "You lost your place in the room (no connection for a while). "
                                                  "Click Join to go back in.");
                    room_quit(h.first == 1 ? "removed from the room" : h.first == 2 ? "the host closed the room"
                                                                                    : "lost our place in the room");
                }
                rm_host_heard = alive = now_ms();
                continue;
            }
            if (g_net == 1 && h.type == PK_SET && h.seat >= 1 && h.seat < (uint32_t)g_seats) {
                GameSet theirs;
                int s = (int)h.seat;
                if (set_read(pkt, n, &theirs)) {
                    uint64_t hh = key_hash("");
                    gset[s] = theirs;
                    gset_ok[s] = 1;
                    if (chk_pending[s]) say("network: seat %d checked its game again\n", s);
                    chk_pending[s] = 0;
                    for (size_t k = 0; k < 4 + theirs.n * sizeof(GsItem); k++)
                        hh = (hh ^ ((const uint8_t*)&theirs)[k]) * 0x100000001B3ull;
                    if (!set_state[s] || hh != set_hash[s]) {  // new, or changed (back with the host's mods)
                        if (set_state[s]) {
                            say("network: seat %d is back with a changed game set\n", s);
                            alive = now_ms();
                        }
                        set_hash[s] = hh;
                        set_state[s] = set_check(&g_set, &theirs, 0, s + 1, set_problem[s], sizeof set_problem[s]);
                        say("network: seat %d's game set %s\n", s, set_state[s] == 1 ? "matches" : "DIFFERS");
                    }
                    g_peer[s] = from;
                    g_peer_known[s] = 1;
                    head_init(&r, PK_SET, (uint32_t)s);  // ours back, so the guest can say what differs too
                    net_send(s, &r, &g_set, 4 + g_set.n * sizeof(GsItem));
                    for (uint32_t part = 0; part < 2; part++) {  // and our save, in two 1 KB halves (small packets)
                        head_init(&r, PK_SAVE, (uint32_t)s);
                        r.first = part;
                        r.count = g_save_gen;
                        net_send(s, &r, g_save_buf + part * (SAVE_SIZE / 2), SAVE_SIZE / 2);
                    }
                }
                continue;
            }
            if (g_net == 2 && h.type == PK_SET && h.seat == (uint32_t)g_seat) {
                GameSet theirs;
                if (!set_state[0] && set_read(pkt, n, &theirs)) {
                    set_state[0] = set_check(&theirs, &g_set, 1, g_seat + 1, set_problem[0], sizeof set_problem[0]);
                    say("network: the host's game set %s\n", set_state[0] == 1 ? "matches" : "DIFFERS");
                    host_set = theirs;
                    if (set_state[0] == 2 && g_fix_state == FIX_NONE && fix_possible(&host_set, &g_set)) {
                        g_fix_state = FIX_LIST;  // mods differ: ask for the host's
                        g_fix_total = 0xFFFFFFFFu;
                        g_fix_have = 0;
                        alive = now_ms();
                    } else if (set_state[0] == 2 && g_fix_state == FIX_NONE && g_room && !opts_tried &&
                               gs_only_options_differ(&host_set, &g_set)) {
                        say("network: only game options differ: the launcher puts the host's in and restarts the game\n");
                        g_fix_state = FIX_DONE;  // (nothing to download or install: the launcher does it)
                        opts_only = 1;
                        alive = now_ms();
                    } else if (set_state[0] == 2 && opts_tried && gs_only_options_differ(&host_set, &g_set)) {
                        say("network: options still differ after the launcher put the host's in (not trying again)\n");
                    }
                }
                continue;
            }
            // ---- step 3: mod files ----
            if (g_net == 1 && h.type == PK_LIST && h.seat >= 1 && h.seat < (uint32_t)g_seats) {
                int s = (int)h.seat;
                uint32_t k = h.first, m = 0;
                GfEntry body[8];
                for (; k < g_nfiles && m < 8; k++) body[m++] = g_files[k];
                head_init(&r, PK_LIST, (uint32_t)s);
                r.first = h.first;
                r.count = g_nfiles;
                g_peer[s] = from;
                net_send(s, &r, body, m * sizeof(GfEntry));
                if (!fetch_at[s]) say("network: seat %d asked for the list of our mod files\n", s);
                fetch_at[s] = alive = now_ms();
                continue;
            }
            if (g_net == 1 && h.type == PK_GET && h.seat >= 1 && h.seat < (uint32_t)g_seats && h.first < g_nfiles &&
                h.count <= 16 && n >= (int)(sizeof(NetHead) + h.count * 4)) {
                int s = (int)h.seat;
                uint32_t f = h.first;
                if (!file_data[f]) {
                    size_t len = 0;
                    file_data[f] = (uint8_t*)read_whole(g_file_path[f], &len);
                    if (file_data[f] && len != g_files[f].size) {  // changed since the start: don't send it
                        free(file_data[f]);
                        file_data[f] = NULL;
                    }
                }
                for (uint32_t k = 0; k < h.count && file_data[f]; k++) {
                    uint32_t c, off, len;
                    memcpy(&c, pkt + sizeof(NetHead) + 4 * k, 4);
                    off = c * 1024;
                    if (off >= g_files[f].size) continue;
                    len = g_files[f].size - off < 1024 ? g_files[f].size - off : 1024;
                    head_init(&r, PK_CHUNK, (uint32_t)s);
                    r.first = f;
                    r.count = c;
                    net_send(s, &r, file_data[f] + off, len);
                    sent_bytes[s] += len;
                }
                g_peer[s] = from;
                fetch_at[s] = alive = now_ms();
                continue;
            }
            if (g_net == 2 && h.type == PK_LIST && h.seat == (uint32_t)g_seat && g_fix_state == FIX_LIST) {
                uint32_t m = (uint32_t)(n - (int)sizeof(NetHead)) / sizeof(GfEntry);
                if (h.count > GF_MAX) {
                    g_fix_state = FIX_FAIL;
                    snprintf(g_fix_why, sizeof g_fix_why, "the host offered too many files");
                    continue;
                }
                g_fix_total = h.count;
                if (h.first == g_fix_have) {
                    for (uint32_t k = 0; k < m && g_fix_have < g_fix_total; k++) {
                        GfEntry* e = &g_fix[g_fix_have].e;
                        memcpy(e, pkt + sizeof(NetHead) + k * sizeof(GfEntry), sizeof *e);
                        e->mod[sizeof e->mod - 1] = 0;
                        e->name[sizeof e->name - 1] = 0;
                        if (!fix_name_ok(e->name) || e->size > (32u << 20)) {
                            g_fix_state = FIX_FAIL;
                            snprintf(g_fix_why, sizeof g_fix_why, "the host offered a file that isn't a mod file (%s)",
                                     e->name);
                            say("network: %s\n", g_fix_why);
                            break;
                        }
                        g_fix_have++;
                    }
                }
                if (g_fix_state == FIX_LIST && g_fix_have == g_fix_total) {
                    int n_get = fix_plan(&host_set, &g_set);
                    say("network: the host's mod files: %u; %d mods to get (%u KB), %d to turn on\n", g_fix_total,
                        n_get, (g_fix_bytes + 1023) / 1024, g_fix_n_on);
                    g_fix_state = FIX_ASK;
                    InterlockedExchange(&g_fix_answer, 0);
                    fix_ask();
                    alive = now_ms();
                }
                continue;
            }
            if (g_net == 2 && h.type == PK_CHUNK && h.seat == (uint32_t)g_seat && g_fix_state == FIX_GET &&
                h.first < g_fix_total && g_fix[h.first].need && h.count < g_fix[h.first].nchunks) {
                FixFile* ff = &g_fix[h.first];
                uint32_t off = h.count * 1024, len = ff->e.size - off < 1024 ? ff->e.size - off : 1024;
                if (!ff->got[h.count] && n >= (int)(sizeof(NetHead) + len)) {
                    memcpy(ff->data + off, pkt + sizeof(NetHead), len);
                    ff->got[h.count] = 1;
                    ff->ngot++;
                    g_fix_bytes_got += len;
                    alive = now_ms();
                    if (ff->ngot == ff->nchunks) {  // whole: the code must be the host's
                        uint8_t sha[32];
                        sha_mem(ff->data, ff->e.size, sha);
                        if (memcmp(sha, ff->e.sha, 32) != 0) {
                            g_fix_state = FIX_FAIL;
                            snprintf(g_fix_why, sizeof g_fix_why, "%s came over damaged", ff->e.name);
                        } else {
                            say("network: got %s (%u bytes, code checked)\n", ff->e.name, ff->e.size);
                        }
                    }
                }
                continue;
            }
            if (g_net == 2 && h.type == PK_SAVE && h.seat == (uint32_t)g_seat) {
                if (h.count != g_save_gen && h.first < 2) {  // another save (the host picked another mode)
                    g_save_gen = h.count;
                    g_have_host_save = 0;
                    g_save_switch = 0;
                    save_parts = 0;
                }
                if (!g_have_host_save && h.first < 2 && n >= (int)(sizeof(NetHead) + SAVE_SIZE / 2)) {
                    char hx[17];
                    memcpy(g_save_buf + h.first * (SAVE_SIZE / 2), pkt + sizeof(NetHead), SAVE_SIZE / 2);
                    save_parts |= 1u << h.first;
                    if (save_parts != 3) continue;  // the other half is still on its way
                    save_code(g_save_buf, hx);
                    if (save_write_online(g_save_buf)) {
                        g_have_host_save = 1;
                        g_save_switch = 1;
                        say("network: got the host's save (code %s)\n", hx);
                    } else {
                        say("network: got the host's save but can't write saves\\mp3_netplay\\online.bin\n");
                    }
                }
                continue;
            }
            if (g_net == 1 && (h.type == PK_HELLO || h.type == PK_INPUT) && h.seat >= 1 && h.seat < (uint32_t)g_seats) {
                int s = (int)h.seat;
                if (!g_peer_known[s]) say("network: seat %d said hello\n", s);
                g_peer[s] = from;
                g_peer_known[s] = 1;
                if (h.type == PK_INPUT || (start && h.start == start)) {  // it has the delay (an input packet: started)
                    acked[s] = 1;
                    continue;
                }
                g_ping[s] = h.rtt;
                got[s] = h.count;
                // its name and Ready (the room); not from a HELLO older than the last one read (packets can come out
                // of order: the Ready mark would flicker)
                if (n >= (int)(sizeof h + sizeof(RoomHello)) &&
                    (!g_rm_hello_t[s] || (int32_t)(h.ack_a - g_rm_hello_t[s]) >= 0)) {
                    RoomHello b;
                    g_rm_hello_t[s] = h.ack_a ? h.ack_a : 1;
                    memcpy(&b, pkt + sizeof h, sizeof b);
                    b.name[sizeof b.name - 1] = 0;
                    for (char* c = b.name; *c; c++) {
                        if ((uint8_t)*c < 32) *c = ' ';
                    }
                    if (strcmp(g_rm_name[s], b.name)) {
                        snprintf(g_rm_name[s], sizeof g_rm_name[s], "%s", b.name);
                        say("network: player %d's name is \"%s\"\n", s + 1, b.name);
                    }
                    b.ver[sizeof b.ver - 1] = 0;
                    rm_clean(b.ver);
                    snprintf(g_rm_ver[s], sizeof g_rm_ver[s], "%s", b.ver[0] ? b.ver : "?");
                    if (g_rm_ready[s] != (b.ready != 0)) say("network: player %d %s\n", s + 1, b.ready ? "is ready" : "is not ready");
                    g_rm_ready[s] = b.ready != 0;
                }
                save_ok[s] = (h.waiting & 1) && h.dump == g_save_gen + 1;  // HELLO: it has our save (that gen)
                if ((h.waiting & 6) && !(guest_fix[s] & 6)) {
                    say("network: seat %d %s\n", s, !(h.waiting & 2) ? "said No to our mods"
                                                    : h.waiting & 8 ? "is restarting its game with our options"
                                                                    : "got our mods and is restarting its game");
                    if (h.waiting & 2)
                        room_line(RL_SYSTEM, -1, "", "%s is restarting their game to use your %s.",
                                  g_rm_name[s][0] ? g_rm_name[s] : "A player",
                                  h.waiting & 8 ? "game options" : "mods");
                }
                guest_fix[s] = h.waiting;
                head_init(&r, PK_PONG, (uint32_t)s);
                r.rtt = h.ack_a;
                r.start = start;
                r.seats = start ? (uint32_t)g_seats : 0;
                r.pmap = start ? g_pmap : 0;
                r.mode = start ? (uint32_t)g_mode : 0;
                net_send(s, &r, NULL, 0);
            } else if (g_net == 2 && (h.type == PK_PONG || h.type == PK_FRAME) && h.seat == (uint32_t)g_seat) {
                if (h.type == PK_PONG && ns < 64) samples[ns++] = GetTickCount() - h.rtt;
                if (h.start) start = h.start, g_mode = h.mode < MODE_N ? (int)h.mode : MODE_FAIR, g_start_seen = 1;
                if (h.seats >= 2 && h.seats <= MAX_SEATS) final_seats = h.seats;
                if (h.pmap) g_pmap = h.pmap;
                rm_host_heard = now_ms();
                if (g_room) alive = rm_host_heard;
            }
        }
        now = GetTickCount();
        punch_tick(now, got);
        if (g_room && g_net == 1) {  // ---- the room, host ----
            int present[MAX_SEATS] = {0}, joining = 0, gap = 0, guests = 0, kick;
            RoomWire w;
            for (int s = 1; s < MAX_SEATS; s++) {
                DWORD limit = (guest_fix[s] & 2) ? ROOM_RESTART_MS : got[s] ? ROOM_LEFT_MS : ROOM_JOINING_MS;
                if (g_seat_taken[s] && !g_rm_heard[s]) g_rm_heard[s] = now;  // (a number just given out)
                if ((g_seat_taken[s] || g_peer_known[s]) && g_rm_heard[s] && now - g_rm_heard[s] > limit) {
                    say("network: player %d (%s) stopped answering: their place in the room is free again\n", s + 1,
                        g_rm_name[s][0] ? g_rm_name[s] : "not named yet");
                    if (!got[s]) rm_no_connect_at = now;  // never got through: their network and ours (the room says so)
                    RM_FREE(s);
                }
            }
            if ((kick = InterlockedExchange(&g_room->cmd_kick, 0)) >= 2 && kick <= MAX_SEATS) {
                int s = kick - 1;
                if (g_seat_taken[s] || g_peer_known[s]) {
                    int i = g_rm_nkicked % 8;
                    char why[100];
                    {
                        wchar_t wr[80];
                        memcpy(wr, (const void*)g_room->kick_reason, sizeof wr);
                        wr[79] = 0;
                        if (!WideCharToMultiByte(CP_UTF8, 0, wr, -1, why, sizeof why, NULL, NULL)) why[0] = 0;
                        why[sizeof why - 1] = 0;
                        rm_clean(why);
                    }
                    say("network: the host removed player %d (%s) from the room%s\n", s + 1, g_rm_name[s],
                        why[0] ? " (with a reason)" : "");
                    memcpy(g_rm_kicked[i], g_seat_gid[s], 8);
                    g_rm_kicked_addr[i] = g_peer[s];
                    g_rm_kicked_at[i] = now;
                    if (g_rm_nkicked < 8) g_rm_nkicked++;
                    if (g_peer_known[s]) {
                        NetHead r;
                        head_init(&r, PK_ROOM, (uint32_t)s);
                        r.first = 1;
                        for (int k = 0; k < 3; k++) net_send(s, &r, why, strlen(why));
                    }
                    {
                        char nm[48];
                        snprintf(nm, sizeof nm, "%s", g_rm_name[s][0] ? g_rm_name[s] : "A player");
                        RM_FREE(s);
                        rm_kicked_now[s] = 1;
                        if (why[0]) room_line(RL_WARN, -1, "", "The host removed %s: %s", nm, why);
                        else room_line(RL_WARN, -1, "", "The host removed %s.", nm);
                    }
                }
            }
            if (InterlockedExchange(&g_room->cmd_leave, 0)) {
                NetHead r;
                for (int s = 1; s < MAX_SEATS; s++) {
                    if (!g_peer_known[s]) continue;
                    head_init(&r, PK_ROOM, (uint32_t)s);
                    r.first = 2;
                    for (int k = 0; k < 3; k++) net_send(s, &r, NULL, 0);
                }
                room_end_say("You closed the room.");
                note_room_closed();
                room_quit("the host closed the room");
            }
            if (InterlockedExchange(&g_room->cmd_manual, 0)) g_cw_manual = 1;  // (punch_tick then opens the window)
            if (InterlockedExchange(&g_room->cmd_check, 0) && !start && (!chk_at || now - chk_at > 3000)) {
                // Check again: this PC's game set afresh, and every player asked for theirs
                say("network: the host pressed Check again\n");
                room_line(RL_SYSTEM, -1, "", "%s is checking everyone's game again ...",
                          g_rm_name[0][0] ? g_rm_name[0] : "The host");
                gs_recheck();
                chk_round = 1;
                for (int s = 1; s < MAX_SEATS; s++) {
                    if (!g_peer_known[s]) continue;
                    set_hash[s] = 0;  // (its next set is compared again even if it didn't change)
                    if (gset_ok[s]) set_state[s] = set_check(&g_set, &gset[s], 0, s + 1, set_problem[s], sizeof set_problem[s]);
                    rm_said_diff[s] = 0;
                    if (!(guest_fix[s] & 6)) {  // (not while restarting or after a No)
                        chk_pending[s] = now;
                        msg_send(s, MS_RECHECK, "", 0);
                    }
                }
                chk_at = GetTickCount();
            }
            for (int s = 1; s < MAX_SEATS; s++) {
                if (chk_pending[s] && now - chk_pending[s] > 15000) {
                    say("network: seat %d didn't answer Check again\n", s);
                    chk_pending[s] = 0;
                }
            }
            // who is here, and can the match start?
            memset(&w, 0, sizeof w);
            w.p[0].here = 1;
            w.p[0].mods = RM_HOST;
            w.p[0].ready = 1;
            snprintf(w.p[0].name, sizeof w.p[0].name, "%s", g_rm_name[0]);
            snprintf(w.p[0].ver, sizeof w.p[0].ver, "%s", NETPLAY_VERSION);
            rm_k = 0;
            for (int s = 1; s < MAX_SEATS; s++) {
                present[s] = g_peer_known[s] && got[s] > 0;
                if (present[s]) guests++, rm_k = s;
                else if (g_seat_taken[s]) joining = 1;
                w.p[s].here = present[s] || g_seat_taken[s];
                w.p[s].mods = !set_state[s]                          ? RM_UNKNOWN
                              : set_state[s] == 1                    ? RM_SAME
                              : (guest_fix[s] & 2)                   ? RM_RESTART
                              : (guest_fix[s] & 4)                   ? RM_SAID_NO
                              : fetch_at[s] && now - fetch_at[s] < 3000 ? RM_GETTING
                                                                     : RM_DIFFER;
                w.p[s].ready = (uint8_t)g_rm_ready[s];
                w.p[s].ping = (uint16_t)(g_ping[s] > 9999 ? 9999 : g_ping[s]);
                snprintf(w.p[s].name, sizeof w.p[s].name, "%s", g_rm_name[s][0] ? g_rm_name[s] : "");
                snprintf(w.p[s].ver, sizeof w.p[s].ver, "%s", g_rm_ver[s]);
            }
            if (!start) {  // the save (Lobby v2 group 4): the launcher's setting; a change sends everyone the new one
                long sm = g_room->save_mode;
                if (sm < SAVE_HOST || sm > SAVE_KEEP) sm = SAVE_HOST;
                if (sm != g_save_mode) {
                    if (sm == SAVE_NONE && !g_restart_save[0]) memset(g_save_buf, 0, sizeof g_save_buf);
                    else save_load_own();
                    {  // (also the first time: a player who came before this turn gets it again)
                        char hx[17];
                        g_save_gen++;
                        for (int s = 1; s < MAX_SEATS; s++) save_ok[s] = 0;
                        save_code(g_save_buf, hx);
                        say("network: save setting %ld: sending everyone that save (code %s)\n", sm, hx);
                        if (g_save_mode >= 0) room_line(RL_SYSTEM, -1, "", "Save: %s.", save_words((int)sm));
                    }
                    g_save_mode = (int)sm;
                }
            }
            w.save_mode = (uint8_t)(g_save_mode < 0 ? SAVE_HOST : g_save_mode);
            w.save_gen = (uint8_t)g_save_gen;
            {  // the network mode (Lobby v2 group 6): the launcher's setting; locked at Start
                static long said = -1;
                long md = g_room->mode_set;
                if (md < 0 || md >= MODE_N) md = MODE_FAIR;
                if (!start) g_mode = (int)md;
                if (!start && md != said && (guests || said >= 0)) {
                    if (said >= 0) room_line(RL_SYSTEM, -1, "", "Mode: %s.", MODE_NAME[md]);
                    said = md;
                }
                w.mode = (uint8_t)g_mode;
            }
            {  // the ports (Lobby v2 group 5): the launcher's, or automatic (1, 2, 3, 4 as players came)
                static uint32_t said_map, said_watch;
                int here[MAX_SEATS];
                uint32_t watch = 0;  // (PCs here with no port: a new watcher gets the line too)
                uint32_t m = 0;
                for (int s = 0; s < MAX_SEATS; s++) here[s] = s == 0 || present[s];
                if (g_room->ports_on)
                    for (int p = 0; p < 4; p++) m |= (uint32_t)(g_room->ports_set[p] & 0xFF) << (8 * p);
                else
                    m = pm_auto(rm_k + 1);
                rm_port_why = pm_problem(m, here, MAX_SEATS);
                if (!start) g_pmap = m;
                for (int s = 0; s < MAX_SEATS; s++) {
                    int has = 0;
                    for (int p = 0; p < 4; p++) has |= pm_at(m, p) && (pm_at(m, p) - 1) / 4 == s;
                    if (here[s] && !has) watch |= 1u << s;
                }
                if (!start && !rm_port_why[0] && (m != said_map || watch != said_watch) && (guests || said_map)) {
                    said_map = m;
                    said_watch = watch;
                    pm_line(m, "Ports: ");
                }
            }
            w.pmap = g_pmap;
            {  // the buffer: the launcher's setting, and Auto's pick from the worst ping of those here
                uint32_t worst = 0;
                long ds = g_room->delay_set;
                for (int s = 1; s < MAX_SEATS; s++) {
                    if (present[s] && g_ping[s] > worst) worst = g_ping[s];
                }
                w.delay_set = (uint8_t)(ds >= 1 && ds <= 20 ? ds : 0);
                w.delay_suggest = (uint8_t)delay_for_ping(worst);
            }
            // the room's chat: who came, who went, whose game differs; lines typed here
            for (int s = 1; s < MAX_SEATS; s++) {
                if (present[s] && !rm_was_present[s]) {
                    msg_reset(s);  // (a new game there, e.g. back after a restart: its messages count from 0 again)
                    g_chk_sent[s] = 0;
                    room_history_to(s);
                    room_line(RL_SYSTEM, -1, "", "%s joined the room.", g_rm_name[s][0] ? g_rm_name[s] : "A player");
                } else if (!present[s] && rm_was_present[s] && !rm_kicked_now[s]) {
                    room_line(RL_SYSTEM, -1, "", "%s left the room.", rm_was_name[s][0] ? rm_was_name[s] : "A player");
                }
                if (present[s] && set_state[s] == 2 && !rm_said_diff[s] && !(guest_fix[s] & 2)) {
                    rm_said_diff[s] = 1;
                    room_line(RL_WARN, -1, "", "%s's game differs from the host's: %s.",
                              g_rm_name[s][0] ? g_rm_name[s] : "A player", set_problem[s]);
                }
                if (set_state[s] == 1) rm_said_diff[s] = 0;
                rm_was_present[s] = present[s];
                rm_kicked_now[s] = 0;
                if (present[s]) snprintf(rm_was_name[s], sizeof rm_was_name[s], "%s", g_rm_name[s]);
            }
            room_chat_tick();
            for (int s = 1; s < MAX_SEATS; s++) {
                if (g_peer_known[s]) msg_flush(s, now);
            }
            for (int s = 1; s < rm_k; s++) gap |= !present[s];
            rm_can_start = 0;
            if (!guests && !joining) {
                snprintf(rm_why, sizeof rm_why, g_my_code[0] ? "Nobody is here yet. Copy the room code and send it to "
                                                               "your friends (any chat)."
                                                             : "Making the room ...");
            } else if (joining) {
                snprintf(rm_why, sizeof rm_why, "Someone is joining ...");
            } else if (gap) {
                int s = 1;
                while (present[s]) s++;
                snprintf(rm_why, sizeof rm_why, "Player %d's place is empty (they left), so the players can't be "
                                                "numbered 1 to %d. Wait for someone to join, or ask Player %d to leave "
                                                "and join again.", s + 1, rm_k + 1, rm_k + 1);
            } else {
                rm_why[0] = 0;
                for (int s = 1; s <= rm_k && !rm_why[0]; s++) {
                    const char* nm = g_rm_name[s][0] ? g_rm_name[s] : "A player";
                    if (w.p[s].mods == RM_RESTART)
                        snprintf(rm_why, sizeof rm_why, "%s is restarting their game to use your %s ...", nm,
                                 guest_fix[s] & 8 ? "game options" : "mods");
                    else if (w.p[s].mods == RM_GETTING)
                        snprintf(rm_why, sizeof rm_why, "%s is getting your mods: %u KB sent ...", nm, sent_bytes[s] / 1024);
                    else if (w.p[s].mods == RM_SAID_NO)
                        snprintf(rm_why, sizeof rm_why, "%s said No to your mods, so they can't play in this room. "
                                                        "Remove them, or they can leave.", nm);
                    else if (w.p[s].mods == RM_DIFFER)
                        snprintf(rm_why, sizeof rm_why, "%s's game differs from yours: %s.", nm, set_problem[s]);
                }
                for (int s = 1; s <= rm_k && !rm_why[0]; s++) {
                    if (got[s] < HS_SAMPLES || set_state[s] != 1 || !save_ok[s])
                        snprintf(rm_why, sizeof rm_why, "%s is connecting ...", g_rm_name[s][0] ? g_rm_name[s] : "A player");
                }
                for (int s = 1; s <= rm_k && !rm_why[0]; s++) {
                    if (!g_rm_ready[s])
                        snprintf(rm_why, sizeof rm_why, "Waiting for %s to press Ready.",
                                 g_rm_name[s][0] ? g_rm_name[s] : "a player");
                }
                if (!rm_why[0] && rm_port_why[0])
                    snprintf(rm_why, sizeof rm_why, "The ports can't be used like this: %s Change them in Ports.",
                             rm_port_why);
                if (!rm_why[0]) {
                    rm_can_start = 1;
                    snprintf(rm_why, sizeof rm_why, "Everyone is ready: press Start match (%d PCs, %d playing).", rm_k + 1, pm_count(g_pmap));
                }
            }
            if (problem[0]) snprintf(rm_why + strlen(rm_why), sizeof rm_why - strlen(rm_why), " (Someone else couldn't "
                                     "join: %s.)", problem);
            if (g_short && g_mb_failures >= 2 && !g_mb_connected && !guests && !joining)  // the code can't work now
                snprintf(rm_why, sizeof rm_why, "Friends can't join right now: this PC can't reach the room service "
                                                "(ntfy.sh). Check your internet; the room keeps trying.");
            if (rm_no_connect_at && now - rm_no_connect_at < 60000)
                snprintf(rm_why + strlen(rm_why), sizeof rm_why - strlen(rm_why), " (Someone found your room but "
                         "couldn't connect: their network and yours can't reach each other. They can try again.)");
            if (g_other_ver_at && now - g_other_ver_at < 60000)
                snprintf(rm_why + strlen(rm_why), sizeof rm_why - strlen(rm_why), " (Someone with another version of "
                         "Mario Party 3 Online tried to join. You have %s: both need the same.)", NETPLAY_VERSION);
            {  // after a restart (MP3NET_AUTO_START): the same PCs back -> the same ports -> start by itself
                int rm_auto = 0;
                if (g_plan_n && !start && GetTickCount() - g_plan_t > 150000) {
                    g_plan_n = 0;
                    room_line(RL_WARN, -1, "", "Not everyone came back after the restart. Press Start match when "
                              "everyone is here.");
                } else if (g_plan_n && !start && rm_k + 1 == g_plan_n) {
                    long want[4];
                    uint32_t wmap = 0;
                    int all = 1;
                    for (int q = 0; q < 4; q++) {
                        int who = -1;
                        want[q] = 0;
                        if (!g_plan_name[q][0]) continue;
                        for (int t = 0; t <= rm_k && who < 0; t++)
                            if ((t == 0 || present[t]) && !strcmp(g_rm_name[t], g_plan_name[q])) who = t;
                        if (who < 0) all = 0;
                        else want[q] = who * 4 + g_plan_ctl[q] + 1;
                        wmap |= (uint32_t)(want[q] & 0xFF) << (8 * q);
                    }
                    if (all && g_pmap != wmap) {
                        for (int q = 0; q < 4; q++) InterlockedExchange(&g_room->ports_set[q], want[q]);
                        InterlockedExchange(&g_room->ports_on, 1);
                    } else if (all && rm_can_start) {
                        rm_auto = 1;
                    }
                }
                rm_start_now = (InterlockedExchange(&g_room->cmd_start, 0) || rm_auto) && rm_can_start && !start;
                if (rm_start_now && g_plan_n) {
                    g_plan_n = 0;
                    say("network: everyone is back after the restart: starting\n");
                    room_line(RL_SYSTEM, -1, "", "Everyone is back: the match starts again. Pick your save file and "
                              "continue the party in the game's menu.");
                }
            }
            if (now - rm_sent >= 300) {  // the room to everyone in it
                for (int s = 1; s < MAX_SEATS; s++) {
                    NetHead r;
                    if (!g_peer_known[s]) continue;
                    head_init(&r, PK_ROOM, (uint32_t)s);
                    net_send(s, &r, &w, sizeof w);
                }
                rm_sent = now;
            }
            if (guests || joining) alive = now;
            if (chk_round) {  // Check again: done when every player answered (or gave up)
                int waiting = 0, differ = 0;
                for (int s = 1; s < MAX_SEATS; s++) waiting |= chk_pending[s] != 0, differ += present[s] && set_state[s] == 2;
                if (!waiting) {
                    chk_round = 0;
                    if (differ) room_line(RL_WARN, -1, "", "Game check done: %d player%s game%s differ%s from the host's "
                                          "(see Check games).", differ, differ > 1 ? "s'" : "'s", differ > 1 ? "s" : "",
                                          differ > 1 ? "" : "s");
                    else room_line(RL_SYSTEM, -1, "", "Game check done: everyone's game matches the host's.");
                }
            }
            if (now - rm_shown >= 100) {  // the game check table (to this PC's block and to the players)
                const GameSet* sets[MAX_SEATS];
                int pres[MAX_SEATS], chk[MAX_SEATS];
                for (int s = 0; s < MAX_SEATS; s++) {
                    sets[s] = s == 0 ? &g_set : gset_ok[s] ? &gset[s] : NULL;
                    pres[s] = s == 0 || present[s];
                    chk[s] = chk_pending[s] != 0;
                }
                gs_table(&g_chk, sets, pres, chk, save_ok);
                chk_publish(now);
            }
            if (now - rm_shown >= 100) {
                rm_begin();
                g_room->phase = start ? RP_PLAYING : g_my_code[0] ? RP_ROOM : RP_CONNECTING;
                g_room->host = 1;
                g_room->my_seat = 0;
                g_room->can_start = (uint32_t)rm_can_start;
                MultiByteToWideChar(CP_UTF8, 0, g_my_code, -1, g_room->code, 32);
                rm_w(g_room->status, 400, start ? "Starting the match ..." : rm_why);
                for (int s = 0; s < ROOM_SEATS; s++) {
                    RoomPlayer* q = &g_room->p[s];
                    q->here = w.p[s].here;
                    q->ping = w.p[s].ping;
                    q->mods = w.p[s].mods;
                    q->ready = w.p[s].ready;
                    q->you = s == 0;
                    rm_w(q->name, ROOM_NAME_MAX + 1, w.p[s].name);
                    rm_w(q->problem, 160, s ? set_problem[s] : "");
                    rm_w(q->ver, 16, w.p[s].ver);
                    if (w.p[s].here) pm_text(g_pmap, s, q->ports, 16);
                    else q->ports[0] = 0;
                }
                g_room->port_map = g_pmap;
                rm_w(g_room->port_why, 160, rm_port_why);
                g_room->delay_host = w.delay_set;
                g_room->delay_suggest = w.delay_suggest;
                g_room->save_host = w.save_mode;
                g_room->mode_host = w.mode;
                {  // room info (Advanced): this PC's addresses, its port, the router forward
                    char a[64];
                    struct in_addr ia;
                    a[0] = 0;
                    if (g_me.nlan) {
                        ia.s_addr = g_me.lan[0];
                        inet_ntop(AF_INET, &ia, a, sizeof a);
                        snprintf(a + strlen(a), sizeof a - strlen(a), ":%u", ntohs(g_me.lan_port));
                    }
                    rm_w(g_room->local_addr, 64, a);
                    a[0] = 0;
                    if (g_upnp_state == 2 && g_upnp_ext_ip) {
                        ia.s_addr = g_upnp_ext_ip;
                        inet_ntop(AF_INET, &ia, a, sizeof a);
                        snprintf(a + strlen(a), sizeof a - strlen(a), ":%u", ntohs(g_upnp_ext_port));
                    } else if (g_me.pub.ip) {
                        ia.s_addr = g_me.pub.ip;
                        inet_ntop(AF_INET, &ia, a, sizeof a);
                        snprintf(a + strlen(a), sizeof a - strlen(a), ":%u", ntohs(g_me.pub.port));
                    }
                    rm_w(g_room->ext_addr, 64, a);
                    g_room->port = ntohs(g_me.lan_port);
                    g_room->upnp = (uint32_t)g_upnp_state;
                    rm_w(g_room->upnp_why, 160, g_upnp_state == 3 ? g_upnp_why : "");
                }
                rm_end();
                rm_shown = now;
            }
        } else if (g_room && g_net == 2) {  // ---- the room, player ----
            uint32_t phase;
            if (g_rm_removed) {
                room_end_say("The host removed you from the room.");
                room_quit("removed from the room");
            }
            if (g_mb_full) {
                room_end_say("That room is full (8 PCs). Ask your host whether someone can leave.");
                room_quit("the room is full");
            }
            if (!g_rm_have_wire) {  // not in the room yet: give up soon, with one plain sentence (the log has details)
                const char* why = NULL;
                char t[300];
                if (g_host_ver[0]) {
                    snprintf(t, sizeof t, "The host has a different version of Mario Party 3 Online (%s; yours is %s). "
                             "Both of you need the same version: update the older one.",
                             strcmp(g_host_ver, "?") ? g_host_ver : "an older one", NETPLAY_VERSION);
                    why = t;
                } else if (g_room_closed && g_seat_given < 0 && !g_rejoin) {
                    why = "That room has closed. Ask your host for a new code.";
                } else if (!g_mb_ever && g_mb_failures >= 2 && now - t0 > 15000) {
                    why = "Can't reach the room service (ntfy.sh). Check your internet and try again. If your internet "
                          "works, ask your host for a manual code (Manual codes, in their room).";
                } else if (g_mb_ever && !g_have_host_note && now - t0 > (g_rejoin ? 120000u : ROOM_FIND_MS)) {
                    why = "Couldn't find that room. Check the code with your host, and that their room is still open.";
                } else if (g_have_host_note && g_seat_given < 0 && g_join_first_at &&
                           now - g_join_first_at > (g_rejoin ? 120000u : ROOM_FIND_MS)) {
                    why = "The host's room isn't answering: it may have closed. Ask your host for a new code.";
                } else if (g_seat_given_at && !rm_host_heard && now - g_seat_given_at > ROOM_REACH_MS) {
                    why = "Found the room, but your network and the host's can't connect to each other. Try again; if "
                          "it keeps failing, one of you try another internet connection (not a phone hotspot or school "
                          "or work Wi-Fi), or ask the host to turn on UPnP in their router.";
                }
                if (why) {
                    room_end_say(why);
                    room_quit("couldn't join the room");
                }
            }
            if (InterlockedExchange(&g_room->cmd_leave, 0)) {
                if (g_seat_ready) {
                    NetHead r;
                    head_init(&r, PK_BYE, (uint32_t)g_seat);
                    for (int k = 0; k < 3; k++) net_send(0, &r, NULL, 0);
                }
                room_end_say("You left the room.");
                room_quit("left the room");
            }
            room_chat_tick();
            if (g_seat_ready && g_peer_known[0]) msg_flush(0, now);
            if (InterlockedExchange(&g_recheck_req, 0) && g_fix_state == FIX_NONE && !start) {
                gs_recheck();  // our set afresh; sent again below until the host answers with its own
                set_state[0] = 0;
                set_sent = 0;
            }
            if (g_rm_asking && g_room->mods_answer) {
                InterlockedExchange(&g_fix_answer, g_room->mods_answer == 1 ? 1 : 2);
                InterlockedExchange(&g_room->mods_answer, 0);
                InterlockedExchange(&g_rm_asking, 0);
            }
            if (g_fix_state == FIX_DONE || g_fix_state == FIX_NO || g_fix_state == FIX_FAIL) {
                NetHead r;  // tell the host now (its room shows it), then close: the launcher takes over
                head_init(&r, PK_HELLO, (uint32_t)g_seat);
                r.waiting = (uint32_t)g_have_host_save | (g_fix_state == FIX_DONE ? 2u : 0) | (g_fix_state == FIX_NO ? 4u : 0) |
                            (opts_only ? 8u : 0);
                for (int k = 0; k < 3; k++) net_send(0, &r, NULL, 0);
                if (g_fix_state == FIX_DONE) {
                    char lines[300], said[300] = "";
                    size_t k = 0;
                    gs_opt_lines(&host_set, &g_set, lines, sizeof lines);
                    for (int o = 0; o < 5; o++) {  // "Board Movement: Fast, ..." for the sentence
                        const GsItem *a = gs_find(&host_set, GS_OPTION, GS_OPTS[o][2]),
                                     *b = gs_find(&g_set, GS_OPTION, GS_OPTS[o][2]);
                        if (a && (!b || strcmp(a->ver, b->ver)))
                            k += (size_t)snprintf(said + k, k < sizeof said ? sizeof said - k : 0, "%s%s: %s",
                                                  k ? ", " : "", GS_OPTS[o][2], a->ver);
                    }
                    if (lines[0]) say("network: the host's options for the launcher:\n%s", lines);
                    rm_begin();
                    g_room->phase = RP_RESTART;
                    rm_w(g_room->host_opts, 400, lines);
                    if (opts_only) {
                        char t[400];
                        snprintf(t, sizeof t, "Your game options differ from the host's (%s). Restarting the game with "
                                              "the host's ...", said);
                        rm_w(g_room->status, 400, t);
                    } else {
                        rm_w(g_room->status, 400, "Got the host's mods. Restarting the game to use them ...");
                    }
                    rm_end();
                    room_quit(opts_only ? "restarting with the host's options" : "got the host's mods");
                }
                if (g_fix_state == FIX_NO) {
                    room_end_say("You said No to the host's mods, so you can't play in this room.");
                    room_quit("said No to the host's mods");
                }
                {
                    char t[300];
                    snprintf(t, sizeof t, "Couldn't get the host's mods: %s. Try joining again.", g_fix_why);
                    room_end_say(t);
                    room_quit("couldn't get the host's mods");
                }
            }
            if (g_rm_have_wire && now - rm_host_heard > 30000) {
                room_end_say("The host's game stopped answering, so the room is gone.");
                room_quit("the host stopped answering");
            }
            phase = start                       ? RP_PLAYING
                    : g_rm_asking               ? RP_MODS_ASK
                    : g_fix_state == FIX_LIST || g_fix_state == FIX_GET || g_fix_state == FIX_ASK ? RP_MODS_GET
                    : g_rm_have_wire            ? RP_ROOM
                                                : RP_CONNECTING;
            if (now - rm_shown >= 100) {
                const char* host_name = g_rm_wire.p[0].name[0] ? g_rm_wire.p[0].name : "the host";
                char t[400];
                if (phase == RP_ROOM && set_state[0] == 2)
                    snprintf(t, sizeof t, "%s", g_rm_status);
                else if (phase == RP_ROOM)
                    snprintf(t, sizeof t, g_room->ready ? "Waiting for %s to start the match." : "Press Ready when you "
                             "are.", host_name);
                else if (phase == RP_PLAYING)
                    snprintf(t, sizeof t, "Starting the match ...");
                else if (phase == RP_MODS_ASK)
                    snprintf(t, sizeof t, "%s plays with mods you don't have.", host_name);
                else
                    snprintf(t, sizeof t, "%s", g_rm_status[0] ? g_rm_status : "Joining the room ...");
                rm_begin();
                g_room->phase = phase;
                g_room->host = 0;
                g_room->my_seat = (uint32_t)g_seat;
                if (phase == RP_MODS_ASK) {
                    wcsncpy(g_room->question, g_fix_question, 1199);
                    g_room->question[1199] = 0;
                }
                rm_w(g_room->status, 400, t);
                for (int s = 0; s < ROOM_SEATS; s++) {
                    RoomPlayer* q = &g_room->p[s];
                    const RoomWireP* o = &g_rm_wire.p[s];
                    int me = g_seat_ready && s == g_seat;
                    q->here = g_rm_have_wire ? o->here : me;
                    q->ping = o->ping;
                    q->mods = me && set_state[0] ? (uint32_t)(set_state[0] == 1 ? RM_SAME : RM_DIFFER) : o->mods;
                    q->ready = me ? (g_room->ready != 0) : o->ready;
                    q->you = (uint32_t)me;
                    rm_w(q->name, ROOM_NAME_MAX + 1, me ? g_rm_name[0] : o->name);
                    rm_w(q->problem, 160, me ? set_problem[0] : "");
                    rm_w(q->ver, 16, me ? NETPLAY_VERSION : o->ver);
                    if (q->here) pm_text(g_rm_wire.pmap ? g_rm_wire.pmap : pm_auto(MAX_SEATS), s, q->ports, 16);
                    else q->ports[0] = 0;
                }
                g_room->port_map = g_rm_wire.pmap;
                g_room->delay_host = g_rm_wire.delay_set;
                g_room->delay_suggest = g_rm_wire.delay_suggest;
                g_room->save_host = g_rm_wire.save_mode;
                g_room->mode_host = g_rm_wire.mode < MODE_N ? g_rm_wire.mode : 0;
                rm_end();
                rm_shown = now;
            }
        }
        if (now - t0 >= 1000) {  // the game window stays black meanwhile: say what we're doing
            char text[512];
            int here = 1, differs = -1, silent = -1;
            for (int s = 1; s < g_seats; s++) here += got[s] > 0 && set_state[s] == 1;
            for (int s = 0; s < g_seats; s++) {
                if (set_state[s] == 2 && differs < 0) differs = s;
                // heard plenty from it, but no game set: an older netplay mod
                if (!set_state[s] && silent < 0 && s != g_seat && (g_net == 1 ? (s > 0 && got[s] >= HS_SAMPLES)
                                                                              : (s == 0 && ns >= HS_SAMPLES)))
                    silent = s;
            }
            if (g_net == 2 && g_fix_state != FIX_NONE) {  // getting the host's mods (step 3)
                if (g_fix_state == FIX_LIST) {
                    snprintf(text, sizeof text, "Your mods differ from the host's: asking the host which it uses ...");
                } else if (g_fix_state == FIX_ASK) {
                    snprintf(text, sizeof text, "Your mods differ from the host's: answer the window that opened "
                                                "(get the host's mods?)");
                } else if (g_fix_state == FIX_GET) {
                    snprintf(text, sizeof text, "Getting the host's mods: %u of %u KB ...", g_fix_bytes_got / 1024,
                             (g_fix_bytes + 1023) / 1024);
                } else if (g_fix_state == FIX_DONE) {
                    snprintf(text, sizeof text, "Got the host's mods. Close the game, then start it again (Start in "
                                                "the launcher) to play.");
                } else if (g_fix_state == FIX_NO) {
                    snprintf(text, sizeof text, "You said No to the host's mods, so you can't play together. Close the "
                                                "game.");
                } else {
                    snprintf(text, sizeof text, "Couldn't get the host's mods: %s. Close the game and try again.",
                             g_fix_why);
                }
            } else if (g_net == 1 && differs > 0 && (guest_fix[differs] & 2)) {
                snprintf(text, sizeof text, "Player %d got your mods and is restarting their game: waiting for them ...",
                         differs + 1);
            } else if (g_net == 1 && differs > 0 && (guest_fix[differs] & 4)) {
                snprintf(text, sizeof text, "Player %d said No to your mods: can't play together.", differs + 1);
            } else if (g_net == 1 && differs > 0 && fetch_at[differs] && now - fetch_at[differs] < 3000) {
                snprintf(text, sizeof text, "Player %d is getting mods from you: %u KB sent ...", differs + 1,
                         sent_bytes[differs] / 1024);
            } else if (differs >= 0) {  // the games aren't the same: say what
                snprintf(text, sizeof text, "Can't play together: %s. Fix it, then start again.", set_problem[differs]);
            } else if (silent >= 0) {
                snprintf(text, sizeof text, "Can't play together: %s has an older version of the netplay mod",
                         g_net == 1 ? (g_rm_name[silent][0] ? g_rm_name[silent] : "a player") : "the host");
            } else if (problem[0]) {  // someone reached us but can't join: say why
                snprintf(text, sizeof text, "Can't join: %s", problem);
            } else if (g_net == 1) {
                snprintf(text, sizeof text, "Waiting for players to join: %d of %d here ...  %lu s", here, g_seats,
                         (unsigned long)((now - t0) / 1000));
            } else if (g_net == 2 && g_short && !g_seat_ready) {
                snprintf(text, sizeof text, "%s  %lu s", punch_guest_status(), (unsigned long)((now - t0) / 1000));
            } else if (g_codes && !g_short && !heard_any) {
                snprintf(text, sizeof text, "Connecting to the host: send the host your reply code (in the codes "
                                            "window) ...  %lu s", (unsigned long)((now - t0) / 1000));
            } else if (!heard_any && now - t0 >= 5000) {
                snprintf(text, sizeof text, "No answer from %s yet ...  %lu s  (check the address; the host's firewall)",
                         g_join_text, (unsigned long)((now - t0) / 1000));
            } else {
                snprintf(text, sizeof text, "Connecting to the host %s ...  %lu s", g_join_text,
                         (unsigned long)((now - t0) / 1000));
            }
            pop_say(text);
        }
        if (g_net == 1) {
            int all = 1, all_acked = 1;
            for (int s = 1; s < g_seats; s++) {
                // everyone here, with the same game, and with our save
                if (got[s] < HS_SAMPLES || set_state[s] != 1 || !save_ok[s]) all = 0;
                if (!acked[s]) all_acked = 0;
            }
            if (g_room) {  // the room: the host presses Start match; whoever is in the room plays
                all = rm_start_now;
                if (all) {
                    g_seats = rm_k + 1;
                    g_nports = pm_count(g_pmap);
                    say("network: the host pressed Start match: %d PCs, ports %08x (%d controllers)\n", g_seats,
                        g_pmap, g_nports);
                    for (int s = 0; s < g_seats; s++) say("    PC %d: %s\n", s + 1, g_rm_name[s]);
                }
            }
            if (!start && all) {
                g_ping_worst = 0;
                for (int s = 1; s < g_seats; s++) {
                    if (g_ping[s] > g_ping_worst) g_ping_worst = g_ping[s];
                }
                if (g_room && g_room->delay_set >= 1 && g_room->delay_set <= 20) {  // set in the room
                    g_delay = (uint32_t)g_room->delay_set;
                    g_delay_auto = 0;
                } else if (g_room) {
                    g_delay_auto = 1;
                }
                if (g_delay_auto) g_delay = delay_for_ping(g_ping_worst);
                start = g_delay + 1;
                {  // the network mode (Lobby v2 group 6): the room's, or MP3NET_MODE (tests without a room)
                    char mb[8];
                    if (g_room) g_mode = (int)g_room->mode_set;
                    else if (GetEnvironmentVariableA("MP3NET_MODE", mb, sizeof mb)) g_mode = atoi(mb);
                    if (g_mode < 0 || g_mode >= MODE_N) g_mode = MODE_FAIR;
                    if (g_room) room_line(RL_SYSTEM, -1, "", "Mode: %s.", MODE_NAME[g_mode]);
                }
                if (g_room) {
                    char hx[17];
                    room_line(RL_SYSTEM, -1, "", "Buffer %u (%s).", g_delay,
                              g_delay_auto ? "Auto, from the worst ping" : "set by the host");
                    // the host plays on online.bin too: its own save file isn't changed during the match
                    save_code(g_save_buf, hx);
                    if (save_write_online(g_save_buf)) {
                        g_save_switch = 1;
                        say("network: the host plays on saves\\mp3_netplay\\online.bin (save setting %d, code %s)\n",
                            g_save_mode, hx);
                    }
                    room_line(RL_SYSTEM, -1, "", "Save: %s.", save_words(g_save_mode < 0 ? SAVE_HOST : g_save_mode));
                }
                decided_at = now;
                say("network: pings");
                for (int s = 1; s < g_seats; s++) say(" seat %d %u ms;", s, g_ping[s]);
                say(" input delay %u frames (%u ms)%s\n", g_delay, g_delay * 100 / 3,
                    g_delay_auto ? ", picked from the worst ping" : ", as set");
            }
            if (start && (all_acked || now - decided_at > 3000)) break;  // the rest hear it in the frame packets
        } else if (g_seat_ready) {  // (short codes: once the host gave us a player number)
            if (start) {
                NetHead h;
                if (final_seats) g_seats = (int)final_seats;  // (the room: the host's count at Start)
                if (!g_pmap) g_pmap = pm_auto(g_seats);
                g_nports = pm_count(g_pmap);
                say("network: ports %08x: %d controller(s)\n", g_pmap, g_nports);
                g_delay = start - 1;
                g_ping[g_seat] = percentile90(samples, ns);
                g_ping_worst = g_ping[g_seat];
                head_init(&h, PK_HELLO, (uint32_t)g_seat);
                h.start = start;
                for (int k = 0; k < 3; k++) net_send(0, &h, NULL, 0);
                say("network: ping %u ms; the host set input delay %u frames (%u ms)\n", g_ping[g_seat], g_delay,
                    g_delay * 100 / 3);
                break;
            }
            // our game set, until the host's set and save come (the host answers each with both)
            if ((!set_state[0] || !g_have_host_save) && (!set_sent || now - set_sent >= 250)) {
                NetHead h;
                head_init(&h, PK_SET, (uint32_t)g_seat);
                net_send(0, &h, &g_set, 4 + g_set.n * sizeof(GsItem));
                set_sent = now;
            }
            // step 3: the host's file list; the player's answer; the files
            if (g_fix_state == FIX_LIST && now - fix_tick >= 200) {
                NetHead h;
                head_init(&h, PK_LIST, (uint32_t)g_seat);
                h.first = g_fix_have;
                net_send(0, &h, NULL, 0);
                fix_tick = now;
            } else if (g_fix_state == FIX_ASK && g_fix_answer) {
                say("network: the player said %s\n", g_fix_answer == 1 ? "Yes" : "No");
                alive = now;
                g_fix_state = g_fix_answer == 2 ? FIX_NO : g_fix_bytes ? FIX_GET : FIX_DONE;
                if (g_fix_state == FIX_DONE && !fix_install(&host_set, &g_set)) g_fix_state = FIX_FAIL;
            } else if (g_fix_state == FIX_GET && now - fix_tick >= 60 + percentile90(samples, ns)) {
                // up to 16 missing chunks of the first file not complete (asked again until they come)
                uint32_t f = 0;
                while (f < g_fix_total && (!g_fix[f].need || g_fix[f].ngot == g_fix[f].nchunks)) f++;
                if (f == g_fix_total) {  // all here and checked
                    g_fix_state = fix_install(&host_set, &g_set) ? FIX_DONE : FIX_FAIL;
                    if (g_fix_state == FIX_FAIL) say("network: couldn't install the host's mods: %s\n", g_fix_why);
                } else {
                    NetHead h;
                    uint32_t want[16], m = 0;
                    for (uint32_t c = 0; c < g_fix[f].nchunks && m < 16; c++) {
                        if (!g_fix[f].got[c]) want[m++] = c;
                    }
                    head_init(&h, PK_GET, (uint32_t)g_seat);
                    h.first = f;
                    h.count = m;
                    net_send(0, &h, want, m * 4);
                }
                fix_tick = now;
            }
            if (now - last >= 20) {
                NetHead h;
                head_init(&h, PK_HELLO, (uint32_t)g_seat);
                h.ack_a = now;
                h.count = ns;
                h.rtt = percentile90(samples, ns);
                // bit 0: we have the host's save; bit 1: got the host's mods, restarting; bit 2: said No to them
                h.waiting = (uint32_t)g_have_host_save | (g_fix_state == FIX_DONE ? 2u : 0) |
                            (g_fix_state == FIX_NO ? 4u : 0) | (opts_only ? 8u : 0);
                h.dump = g_save_gen + 1;  // (which save we have)
                {
                    RoomHello b;  // our name and Ready (the host's room shows them)
                    room_hello_body(&b);
                    net_send(0, &h, &b, sizeof b);
                }
                last = now;
            }
        }
        // nobody (or not everybody) came in 3 min (counted again while mods are being asked about or sent; not while
        // the Yes/No window is open): play offline, and say so
        if (g_fix_state == FIX_ASK && !g_fix_answer) alive = now;
        if (now - alive > (g_room && g_net == 1 ? ROOM_IDLE_MS : 3 * g_give_up)) {
            int differs = 0;
            for (int s = 0; s < g_seats; s++) differs |= set_state[s] == 2;
            say("network: not everyone answered in %lu s (%s); playing offline\n", (unsigned long)(3 * g_give_up / 1000),
                g_fix_state == FIX_DONE ? "waiting for a restart with the host's mods"
                : differs              ? "the games differ"
                : heard_any            ? "heard from some"
                                       : "heard nothing at all");
            // "restart with the host's mods" / "games differ" / "couldn't connect" (NetPending; the mod's note)
            g_ended = g_fix_state == FIX_DONE ? 10 : differs ? 9 : 8;
            g_net_dead = 1;
            break;
        }
    }
    punch_stop();
    if (g_room) {  // the room is over: the match starts, or this game closes and the launcher says why
        if (g_net_dead) {
            if (g_net == 1) note_room_closed();
            room_end_say(g_net == 1                ? "Nobody joined for 30 minutes, so the room closed."
                         : g_ended == 9            ? "Your game differs from the host's, so you can't play together."
                         : g_have_host_note || heard_any ? "Lost the connection to the host."
                                                   : "Couldn't find that room. Check the code with your host, and that "
                                                     "the host's game is still open.");
            room_quit("the room is over");
        }
        rm_begin();
        g_room->phase = RP_PLAYING;
        g_room->players = (uint32_t)g_seats;
        g_room->delay_now = g_delay;
        rm_w(g_room->status, 400, "The match is on: play in the game window.");
        rm_end();
        g_rm_playing = 1;
    }
    pop_say("");
}

static void net_setup(void) {
    char buf[256], bind_addr[64] = "0.0.0.0";
    WSADATA wsa;
    struct sockaddr_in me;
    u_long nb = 1;
    BOOL off = FALSE;
    DWORD ret = 0;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return;
    g_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (g_sock == INVALID_SOCKET) return;
    ioctlsocket(g_sock, FIONBIO, &nb);
    // Windows turns a "port unreachable" reply into an error on the next receive; a guest starting late would
    // otherwise break the host's socket.
    WSAIoctl(g_sock, SIO_UDP_CONNRESET, &off, sizeof off, NULL, 0, &ret, NULL, NULL);
    GetEnvironmentVariableA("MP3NET_KEY", buf, sizeof buf) ? (void)0 : (void)strcpy(buf, "mp3net");
    g_key = key_hash(buf);
    memset(&me, 0, sizeof me);
    me.sin_family = AF_INET;
    room_open();
    match_ui_setup();  // the launcher's room (room.c), if it made one
    if (GetEnvironmentVariableA("MP3NET_HOST", buf, sizeof buf)) {
        g_net = 1;
        g_seat = 0;
        if (g_room) g_seats = MAX_SEATS;  // the room: up to 4 come; Start match decides how many play
        me.sin_port = htons((u_short)atoi(buf));
        GetEnvironmentVariableA("MP3NET_BIND", bind_addr, sizeof bind_addr);
        inet_pton(AF_INET, bind_addr, &me.sin_addr);
        if (bind(g_sock, (struct sockaddr*)&me, sizeof me) != 0) {
            say("network: can't listen on %s:%s (error %d)\n", bind_addr, buf, WSAGetLastError());
            closesocket(g_sock);
            g_sock = INVALID_SOCKET;
            return;
        }
        punch_host_setup();
        say("network: hosting on %s:%s, %d seats, input delay %s%s\n", bind_addr, buf, g_seats,
            g_delay_auto ? "from the ping" : "as set", g_codes ? "; players join with codes" : "");
    } else if (GetEnvironmentVariableA("MP3NET_JOIN", buf, sizeof buf)) {
        struct addrinfo hints, *res = NULL;
        char* colon;
        if (buf[0] != '@') {  // spaces typed around the address or the port are not part of it (@file: tests)
            char tmp[256];
            size_t k = 0;
            for (const char* c = buf; *c && k + 1 < sizeof tmp; c++) {
                if (*c != ' ' && *c != '\t') tmp[k++] = *c;
            }
            tmp[k] = 0;
            memcpy(buf, tmp, k + 1);
        }
        g_net = 2;
        if (g_seat < 1) g_seat = 1;
        if (punch_guest_setup(buf)) {  // an invite code instead of an address
            char lp[16];
            // MP3NET_LOCAL_PORT: the same port each start, so a restart can keep its reply code; else (or if it's
            // taken) any port
            if (GetEnvironmentVariableA("MP3NET_LOCAL_PORT", lp, sizeof lp)) me.sin_port = htons((u_short)atoi(lp));
            if (bind(g_sock, (struct sockaddr*)&me, sizeof me) != 0) {
                me.sin_port = 0;
                bind(g_sock, (struct sockaddr*)&me, sizeof me);
            }
            if (g_short) say("network: joining with a short invite code (the host gives the player number)\n");
            else say("network: joining with an invite code as seat %d of %d\n", g_seat, g_seats);
            goto joined;
        }
        colon = strrchr(buf, ':');
        if (!colon) return;
        *colon = 0;
        memset(&hints, 0, sizeof hints);
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        if (getaddrinfo(buf, colon + 1, &hints, &res) != 0 || !res) {
            say("network: can't find the host %s\n", buf);
            return;
        }
        memcpy(&g_peer[0], res->ai_addr, sizeof g_peer[0]);
        snprintf(g_join_text, sizeof g_join_text, "%s:%s", buf, colon + 1);
        g_peer_known[0] = 1;
        freeaddrinfo(res);
        bind(g_sock, (struct sockaddr*)&me, sizeof me);  // any local port
        say("network: joining %s:%s as seat %d of %d\n", buf, colon + 1, g_seat, g_seats);
    }
joined:
    if (GetEnvironmentVariableA("MP3NET_GIVE_UP", buf, sizeof buf) && atoi(buf) > 0) g_give_up = (DWORD)atoi(buf) * 1000;
    if (GetEnvironmentVariableA("MP3NET_NO_REPAIR", buf, sizeof buf) && atoi(buf)) g_rs_off = 1;
    if (GetEnvironmentVariableA("MP3NET_REJOIN", buf, sizeof buf) && atoi(buf)) g_rejoin = 1;
    if (GetEnvironmentVariableA("MP3NET_AUTO_START", buf, sizeof buf)) {  // "n|name/c|name/c|name/c|name/c"
        char* c = buf;
        g_plan_n = atoi(c);
        for (int q = 0; q < 4; q++) {
            char* e;
            c = strchr(c, '|');
            if (!c) break;
            c++;
            e = strchr(c, '|');
            {
                size_t len = e ? (size_t)(e - c) : strlen(c);
                char* sl;
                if (len >= sizeof g_plan_name[q]) len = sizeof g_plan_name[q] - 1;
                memcpy(g_plan_name[q], c, len);
                g_plan_name[q][len] = 0;
                sl = strrchr(g_plan_name[q], '/');
                g_plan_ctl[q] = sl ? atoi(sl + 1) : 0;
                if (sl) *sl = 0;
            }
        }
        g_plan_t = GetTickCount();
        if (g_plan_n < 2) g_plan_n = 0;
    }
    {
        wchar_t w[MAX_PATH];
        if (GetEnvironmentVariableW(L"MP3NET_RESTART_SAVE", w, MAX_PATH) && w[0]) wcscpy(g_restart_save, w);
    }
    if (GetEnvironmentVariableA("MP3NET_TEST_REPAIR_SKIP", buf, sizeof buf) && atoi(buf)) g_rs_test_skip = 1;
    if (GetEnvironmentVariableA("MP3NET_SNAPS", buf, sizeof buf) && atoi(buf) > 0) {
        g_snap_n = (uint32_t)atoi(buf);
        if (g_snap_n > 64) g_snap_n = 64;
        g_snap = (uint8_t*)malloc((size_t)g_snap_n * RDRAM_SIZE);
        memset(g_snap_frame, 0xFF, sizeof g_snap_frame);
        say("network: keeping the last %u frames of memory for autopsies%s\n", g_snap_n, g_snap ? "" : " (NO MEMORY)");
    }
    net_handshake();
    g_delay0 = g_delay;
    if (GetEnvironmentVariableA("MP3NET_TEST_BUF", buf, sizeof buf)) {
        for (char* c = buf; *c && g_test_buf_n < 16;) {
            uint32_t d = (uint32_t)strtoul(c, &c, 10);
            if (d >= 1 && d <= 20) g_test_buf[g_test_buf_n++] = d;
            while (*c && (*c < '0' || *c > '9')) c++;
        }
    }
    for (int s = 0; s < MAX_SEATS; s++) g_rep_upto[s] = 0;  // (reports by the frame they were made at: group 6)
    g_agreed_upto = g_delay;
    g_mk_d = g_delay;
    g_cmp_next = 0;
    if (g_mode < 0 || g_mode >= MODE_N) g_mode = MODE_FAIR;
    if (g_net) say("network: mode %s%s\n", MODE_NAME[g_mode], g_mode == MODE_GOLF ? " (the host has control first)" : "");
}

static uint64_t digest_sum(const DigestRecord* r) {
    uint64_t h = 0x9E3779B97F4A7C15ull ^ r->rnd_seed ^ ((uint64_t)(uint32_t)r->omovl << 32);
    h = hash_words((const uint8_t*)r->named, sizeof r->named, h);
    return hash_words((const uint8_t*)r->bucket, sizeof r->bucket, h);
}

static void net_send(int to, const NetHead* h, const void* body, size_t len) {
    char pkt[2048];  // the biggest: a FRAME/INPUT batch (~1.3 KB) or a GameSet (~1.3 KB)
    if (len > sizeof pkt - sizeof *h) return;
    if (g_test_deaf) return;  // (tests, MP3NET_TEST_DEAF: no way through in either direction)
    memcpy(pkt, h, sizeof *h);
    memcpy(pkt + sizeof *h, body, len);
    sendto(g_sock, pkt, (int)(sizeof *h + len), 0, (struct sockaddr*)&g_peer[to], sizeof g_peer[to]);
}

static void head_init(NetHead* h, uint32_t type, uint32_t seat) {
    memset(h, 0, sizeof *h);
    h->magic = NET_MAGIC;
    h->key_lo = (uint32_t)g_key;
    h->key_hi = (uint32_t)(g_key >> 32);
    h->type = type;
    h->seat = seat;
}

static uint32_t seats_missing(uint32_t n);
// Host: every agreed packet a guest hasn't confirmed (up to 16), plus what we have of its reports and digests.
static void host_send(int s) {
    uint32_t body[NET_BATCH * REP_WORDS];
    NetHead h;
    if (!g_peer_known[s]) return;
    head_init(&h, PK_FRAME, (uint32_t)s);
    h.ack_a = g_rep_upto[s];
    h.ack_b = g_dig_upto[s];
    h.dump = g_dump_req;
    h.start = g_delay0 + 1;
    h.ended = g_ended;
    h.dchg_at = g_dchg_at;
    h.dchg_d = g_dchg_d;
    h.tstamp = GetTickCount() | 1;
    h.ping = g_ping_live[s];
    h.seats = (uint32_t)g_seats;
    h.pmap = g_pmap;
    h.waiting = seats_missing(g_rec.frame);
    h.mode = (uint32_t)g_mode;
    h.golf_at = g_golf_at;
    h.golf_seat = (uint32_t)g_golf_seat;
    h.golf_prev = (uint32_t)g_golf_prev;
    h.golf_seq = g_golf_seq;
    h.golf_stop = g_golf_asked && s == g_golf_seat;
    h.made_has = g_agreed_upto;
    if (g_rs_seat == s) h.rs_seq = g_rs_seq, h.rs_at = g_rs_at;
    h.first = g_guest_has[s] < g_delay0 ? g_delay0 : g_guest_has[s];
    h.count = h.first < g_agreed_upto ? g_agreed_upto - h.first : 0;
    if (h.count > NET_BATCH) h.count = NET_BATCH;
    for (uint32_t i = 0; i < h.count; i++) memcpy(body + i * AGR_WORDS, g_agreed[(h.first + i) % NET_RING], AGR_WORDS * 4);
    net_send(s, &h, body, h.count * AGR_WORDS * 4);
}

// Host (golf, auto golf): every other seat's reports guest s doesn't have yet, so it can make frames when it has
// control (a packet per seat, up to 16 reports each).
static void host_relay(int s) {
    uint32_t body[NET_BATCH * REP_WORDS];
    if ((g_mode != MODE_GOLF && g_mode != MODE_AUTO_FAIR && g_mode != MODE_AUTO_HOST) || !g_peer_known[s]) return;
    for (int k = 0; k < g_seats; k++) {
        NetHead h;
        uint32_t first = g_rel_has[s][k], up = g_rep_upto[k];
        if (k == s || first >= up) continue;
        if (up - first > NET_RING - NET_BATCH) first = up - (NET_RING - NET_BATCH);  // (too far behind: what's kept)
        head_init(&h, PK_RELAY, (uint32_t)s);
        h.rseat = (uint32_t)k;
        h.first = first;
        h.count = up - first > NET_BATCH ? NET_BATCH : up - first;
        for (uint32_t i = 0; i < h.count; i++) memcpy(body + i * REP_WORDS, g_rep[k][(first + i) % NET_RING], REP_WORDS * 4);
        net_send(s, &h, body, h.count * REP_WORDS * 4);
    }
}

// Guest that made frames (golf, auto golf): the ones the host doesn't have yet.
static void guest_send_made(void) {
    uint32_t body[NET_BATCH * AGR_WORDS];
    NetHead h;
    if (!g_made_any || g_made_has >= g_agreed_upto) return;
    head_init(&h, PK_MADE, (uint32_t)g_seat);
    h.first = g_made_has < g_delay0 ? g_delay0 : g_made_has;
    h.count = h.first < g_agreed_upto ? g_agreed_upto - h.first : 0;
    if (h.count > NET_BATCH) h.count = NET_BATCH;
    for (uint32_t i = 0; i < h.count; i++) memcpy(body + i * AGR_WORDS, g_agreed[(h.first + i) % NET_RING], AGR_WORDS * 4);
    if (h.count) net_send(0, &h, body, h.count * AGR_WORDS * 4);
}

// Guest: our reports and fingerprints the host hasn't confirmed (up to 16 each), plus the agreed frames we have.
static void guest_send(void) {
    uint32_t body[NET_BATCH * REP_WORDS + NET_BATCH * sizeof(NetDigest) / 4];
    NetHead h;
    head_init(&h, PK_INPUT, (uint32_t)g_seat);
    h.ack_a = g_agreed_upto;
    h.first = g_host_has_rep;
    h.golf_stopped = g_golf_stop_at && g_golf_seat == g_seat ? g_golf_stop_at : 0;
    if (g_golf_req) g_golf_req = 0, g_golf_req_t = GetTickCount() | 1;
    h.golf_req = g_golf_req_t && GetTickCount() - g_golf_req_t < 2000;
    for (int k = 0; k < MAX_SEATS; k++) h.rhas[k] = g_rep_upto[k];
    h.rs_done = g_rs_done;
    h.rs_ok = g_rs_ok;
    h.rs_n = g_rs_bytes;
    h.rs_missed = g_rs_missed;
    h.techo = g_tstamp_in;
    h.thold = g_tstamp_in ? GetTickCount() - g_tstamp_at : 0;
    h.count = h.first < g_rep_upto[g_seat] ? g_rep_upto[g_seat] - h.first : 0;
    if (h.count > NET_BATCH) h.count = NET_BATCH;
    for (uint32_t i = 0; i < h.count; i++) memcpy(body + i * REP_WORDS, g_rep[g_seat][(h.first + i) % NET_RING], REP_WORDS * 4);
    h.dfirst = g_host_has_dig;
    h.dcount = h.dfirst < g_dig_upto[g_seat] ? g_dig_upto[g_seat] - h.dfirst : 0;
    if (h.dcount > NET_BATCH) h.dcount = NET_BATCH;
    for (uint32_t i = 0; i < h.dcount; i++)
        memcpy((uint8_t*)(body + h.count * REP_WORDS) + i * sizeof(NetDigest), &g_dig[g_seat][(h.dfirst + i) % NET_RING],
               sizeof(NetDigest));
    net_send(0, &h, body, h.count * REP_WORDS * 4 + h.dcount * sizeof(NetDigest));
}

// The max buffer (Host, golf): a player this many frames behind the maker is waited for. Twice the buffer + 6.
static uint32_t max_buf(void) {
    uint32_t m = 2 * g_delay + 6;
    return m > 120 ? 120 : m;
}

// Who makes frame f: MAKER_FAIR (the host, waiting for everyone) or a seat. *known = 0: not decided yet (auto golf).
static int maker_of(uint32_t f, int* known) {
    if (known) *known = 1;
    switch (g_mode) {
    case MODE_HOST:
        return 0;
    case MODE_GOLF:
        return f >= g_golf_at ? g_golf_seat : g_golf_prev;
    case MODE_AUTO_FAIR:
    case MODE_AUTO_HOST: {
        int fb = g_mode == MODE_AUTO_HOST ? 0 : MAKER_FAIR;
        if (f < AUTO_LEAD) return fb;
        if (g_auto_upto <= f) {
            if (known) *known = 0;
            return fb;
        }
        return g_auto[f % NET_RING] < 0 ? fb : g_auto[f % NET_RING];
    }
    default:
        return MAKER_FAIR;
    }
}

static uint32_t src_of(const uint32_t* a, int s) {  // the report frame an agreed packet used from seat s
    uint32_t b = (a[AGR_SRC + s / 4] >> (8 * (s % 4))) & 0xFF;
    return b == 0xFF || a[AGR_FROM] == NONE_FROM ? NONE_FROM : a[AGR_FROM] + b;
}

static uint8_t rd8(uint32_t addr) { return g_rdram[(addr - 0x80000000u) ^ 3]; }  // (bytes are swapped in words)

// Auto golf, every PC at the start of frame n (the same memory everywhere): on a board, a human turn player's PC
// makes frame n + AUTO_LEAD; otherwise the fallback (-1). GwSystem.current_player_index, GwPlayer.pad / .stat.
static void auto_note(uint32_t n) {
    int x = -1, ov = g_rec.omovl;
    if (g_mode != MODE_AUTO_FAIR && g_mode != MODE_AUTO_HOST) return;
    if (n > g_delay0 && ((ov >= 0x48 && ov <= 0x4E) || (ov >= 0x5B && ov <= 0x61))) {
        int p = (int8_t)rd8(0x800CD067u);
        if (p >= 0 && p < 4) {
            uint32_t g = 0x800D1108u + (uint32_t)p * 0x38;
            int port = rd8(g + 2), cpu = rd8(g + 4) & 1;
            uint32_t pm = g_agreed[(n - 1) % NET_RING][AGR_PMAP];
            int e = port < 4 ? pm_at(pm, port) : 0;
            if (!cpu && e) x = (e - 1) / 4;
        }
    }
    {  // only a turn that stays for half a second counts (the board flashes the old turn player while it loads)
        static int cand = -1, eff = -1;
        static uint32_t since;
        if (x != cand) cand = x, since = n;
        if (n - since >= 15) eff = cand;
        x = eff;
    }
    g_auto[(n + AUTO_LEAD) % NET_RING] = (int8_t)x;
    g_auto_upto = n + AUTO_LEAD + 1;
    if (x != g_auto_said) {
        char nm[48] = "the fallback";
        if (x >= 0) seat_name(x, nm, sizeof nm);
        say("frame %u: auto golf: %s makes the frames from frame %u (overlay %#x)\n", n, x >= 0 ? nm : "the fallback",
            n + AUTO_LEAD, ov);
        g_auto_said = x;
    }
}

// Make every agreed packet this PC can make now (the host in Fair; the maker in the other modes). Returns how many.
static int make_frames(void) {
    int made = 0;
    for (;;) {
        uint32_t f = g_agreed_upto, *a = g_agreed[f % NET_RING], t[MAX_SEATS], from = NONE_FROM, D = 0;
        int known, mk = maker_of(f, &known);
        if (!known) return made;
        if (mk == MAKER_FAIR ? g_net != 1 : mk != g_seat) return made;
        if (mk != MAKER_FAIR && (g_rep_upto[g_seat] <= f || (g_golf_stop_at && f >= g_golf_stop_at))) return made;
        if (mk == MAKER_FAIR) D = g_dchg_at && f >= g_dchg_at ? g_dchg_d : g_mk_d;
        const uint32_t* prev = f > g_delay0 ? g_agreed[(f - 1) % NET_RING] : NULL;
        uint32_t M = max_buf();
        for (int s = 0; s < g_seats; s++) {
            uint32_t last = prev ? src_of(prev, s) : NONE_FROM, up = g_rep_upto[s], ts;
            if (mk == MAKER_FAIR) {  // the report from D frames ago (the last one again if that's older)
                uint32_t need = f >= D ? f - D : 0;
                if (up <= need) return made;
                ts = last != NONE_FROM && need <= last ? last : need;
            } else if (s == mk) {  // the maker: its report from this frame
                ts = f;
            } else {  // the others: their next report in order (the last one again if none came)
                uint32_t next = last == NONE_FROM ? 0 : last + 1;
                if (!up || up + M <= f) return made;  // (more than the max buffer behind: wait for it)
                if (next > up - 1) ts = last;
                else ts = up - 1 - next > BACKLOG ? up - 1 - BACKLOG : next;
            }
            t[s] = ts;
            if (from == NONE_FROM || ts < from) from = ts;
        }
        a[0] = 0;
        for (int s = 0; s < g_seats; s++) a[0] |= g_rep[s][t[s] % NET_RING][0];
        uint32_t* pads = a + 1;
        for (int p = 0; p < 4; p++) {  // port p = the PC and controller the ports say (Lobby v2 group 5)
            int e = pm_at(g_pmap, p), c = e ? (e - 1) % 4 : 0;
            const uint32_t* src = e && (e - 1) / 4 < g_seats ? g_rep[(e - 1) / 4][t[(e - 1) / 4] % NET_RING] + 1 : NULL;
            for (int k = 0; k < NP_READS; k++) pads[p * NP_READS + k] = src ? src[c * NP_READS + k] : 0;
            pads[PAD_ERR(p)] = src ? src[PAD_ERR(c)] : NO_CONTROLLER;
        }
        a[AGR_FROM] = from;
        a[AGR_PMAP] = g_pmap;
        a[AGR_SRC] = a[AGR_SRC + 1] = 0xFFFFFFFFu;
        for (int s = 0; s < g_seats; s++) {
            uint32_t dlt = t[s] - from > 0xFE ? 0xFE : t[s] - from;
            a[AGR_SRC + s / 4] = (a[AGR_SRC + s / 4] & ~(0xFFu << (8 * (s % 4)))) | (dlt << (8 * (s % 4)));
        }
        if (mk == MAKER_FAIR) g_mk_d = D;
        else if (g_net == 2) g_made_any = 1;
        g_agreed_upto = f + 1;
        made++;
    }
}

// Host: the PCs frame n's packet waits for (bit per seat): the golfer when it makes them, else the players whose
// reports are missing (Fair: from `buffer` frames ago; Host / auto golf: more than the max buffer behind).
static uint32_t seats_missing(uint32_t n) {
    uint32_t m = 0, need;
    int known, mk;
    if (g_agreed_upto > n) return 0;
    mk = maker_of(n, &known);
    if (!known) return 0;
    if (mk > 0) return 1u << mk;
    need = mk == MAKER_FAIR ? (n >= g_mk_d ? n - g_mk_d : 0) : (n >= max_buf() ? n - max_buf() : 0);
    for (int s = 1; s < g_seats; s++) {
        if (g_rep_upto[s] <= need) m |= 1u << s;
    }
    return m;
}

static void room_line(int kind, int seat, const char* name, const char* fmt, ...);
// Host, golf: hand control over. The PC that has it stops first (it says at which frame), then the new one carries on
// from there, so no frame is made twice or not at all.
static void golf_switch(uint32_t at) {
    char a[48], b[48];
    seat_name(g_golf_seat, a, sizeof a);
    seat_name(g_golf_want, b, sizeof b);
    g_golf_prev = g_golf_seat;
    g_golf_seat = g_golf_want;
    g_golf_at = at;
    g_golf_seq++;
    g_golf_want = -1;
    g_golf_asked = 0;
    g_golf_stop_at = 0;
    say("frame %u: golf: %s has control from frame %u (was %s)\n", g_rec.frame, b, at, a);
    if (g_room) room_line(RL_SYSTEM, -1, "", "Golf: %s has control now.", b);
}
static void host_golf_tick(void) {
    if (g_mode != MODE_GOLF) return;
    if (InterlockedExchange(&g_golf_req, 0) && g_golf_want < 0) g_golf_want = 0;  // the host's own F7 / button
    if (g_room && g_rm_playing) {
        long give = InterlockedExchange(&g_room->golf_give, 0);
        if (give >= 1 && give <= g_seats && g_golf_want < 0) g_golf_want = (int)give - 1;
    }
    if (g_golf_want < 0) return;
    {
        int has = 0;
        for (int p = 0; p < 4; p++) has |= pm_at(g_pmap, p) && (pm_at(g_pmap, p) - 1) / 4 == g_golf_want;
        if (!has || g_golf_want == g_golf_seat || g_golf_want >= g_seats) {  // (watchers play nothing: no control)
            g_golf_want = -1;
            g_golf_asked = 0;
            return;
        }
    }
    if (!g_golf_asked) {
        g_golf_asked = 1;
        say("frame %u: golf: asking seat %d to hand over control to seat %d\n", g_rec.frame, g_golf_seat, g_golf_want);
    }
    if (g_golf_seat == 0) golf_switch(g_agreed_upto > g_golf_at ? g_agreed_upto : g_golf_at);  // (the host had it)
}

// Host, right after making new agreed packets (none sent yet): a buffer change asked for starts at the frame after
// the newest one. Only one at a time: the last one must have been played by every PC (their fingerprints say so).
static void room_line(int kind, int seat, const char* name, const char* fmt, ...);
static void host_buffer_decide(void) {
    uint32_t a = g_agreed_upto;
    if (!g_dchg_want || a < 60) return;
    if (g_dchg_at) {
        if (g_rec.frame <= g_dchg_at) return;
        for (int s = 1; s < g_seats; s++) {
            if (g_dig_upto[s] <= g_dchg_at) return;
        }
    }
    if (g_dchg_want != g_delay) {
        g_dchg_at = a;
        g_dchg_d = g_dchg_want;
        say("frame %u: buffer %u -> %u from frame %u (%s)\n", g_rec.frame, g_delay, g_dchg_d, a, g_dchg_who);
        if (g_room) room_line(RL_SYSTEM, -1, "", "Buffer changed to %u by %s.", g_dchg_d, g_dchg_who);
    }
    g_dchg_want = 0;
}

// Who has port p: "Luigi", "Luigi (controller 2)", "computer"
static int pm_who(uint32_t m, int p, char* out, size_t cap) {
    int e = pm_at(m, p);
    char nm[48];
    if (!e) return snprintf(out, cap, "computer");
    seat_name((e - 1) / 4, nm, sizeof nm);
    if ((e - 1) % 4) return snprintf(out, cap, "%s (controller %d)", nm, (e - 1) % 4 + 1);
    return snprintf(out, cap, "%s", nm);
}
static int pm_words(uint32_t m, int p, char* out, size_t cap) {  // "port 3: Luigi"
    char w[72];
    pm_who(m, p, w, sizeof w);
    return snprintf(out, cap, "port %d: %s", p + 1, w);
}
static void pm_line(uint32_t m, const char* lead) {  // a chat line with every port, and who watches
    char t[400], one[80];
    size_t k = (size_t)snprintf(t, sizeof t, "%s", lead);
    int watch = 0;
    for (int p = 0; p < 4; p++) {
        pm_words(m, p, one, sizeof one);
        k += (size_t)snprintf(t + k, k < sizeof t ? sizeof t - k : 0, "%s%s", p ? ", " : "", one);
    }
    for (int s = 0; s < g_seats && s < MAX_SEATS && k < sizeof t; s++) {
        int has = 0;
        if (g_net == 1 && s > 0 && !g_peer_known[s] && !g_rm_playing) continue;
        for (int p = 0; p < 4; p++) has |= pm_at(m, p) && (pm_at(m, p) - 1) / 4 == s;
        if (!has && (s == 0 || g_rm_name[s][0])) {
            k += (size_t)snprintf(t + k, sizeof t - k, "%s%s", watch ? ", " : ". Watching: ", g_rm_name[s]);
            watch = 1;
        }
    }
    if (k < sizeof t) snprintf(t + k, sizeof t - k, ".");
    room_line(RL_SYSTEM, -1, "", "%s", t);
}

// Host, each frame: the ports the launcher asks for during the match. Only to another PC's controller (the game
// decided who is a computer player when the match began); the agreed packets made from now on use them.
static uint32_t g_ports_refused;
static void host_ports_asks(void) {
    uint32_t want = 0;
    int here[MAX_SEATS];
    const char* why;
    if (!g_room || !g_rm_playing) return;
    if (g_room->ports_on)
        for (int p = 0; p < 4; p++) want |= (uint32_t)(g_room->ports_set[p] & 0xFF) << (8 * p);
    else
        want = pm_auto(g_seats);
    if (want == g_pmap || want == g_ports_refused) return;
    for (int s = 0; s < MAX_SEATS; s++) here[s] = s < g_seats;
    why = pm_problem(want, here, g_seats);
    if (!why[0] && pm_count(want) != g_nports) why = "During the match a port can only go to another PC's controller "
                                                     "(the game chose the computer players at the start).";
    if (why[0]) {
        g_ports_refused = want;
        say("frame %u: ports %08x refused: %s\n", g_rec.frame, want, why);
        room_line(RL_WARN, -1, "", "Can't change the ports that way: %s", why);
        return;
    }
    say("frame %u: ports %08x -> %08x from frame %u\n", g_rec.frame, g_pmap, want, g_agreed_upto);
    for (int p = 0; p < 4; p++) {
        if (pm_at(want, p) != pm_at(g_pmap, p)) {
            char a[72], b[80];
            pm_who(g_pmap, p, a, sizeof a);
            pm_words(want, p, b, sizeof b);
            room_line(RL_SYSTEM, -1, "", "Ports changed by %s: %s (was %s).", g_rm_name[0][0] ? g_rm_name[0] : "the host",
                      b, a);
        }
    }
    g_pmap = want;
}

// Host: a seat's game went out of step: once per seat, a line in the room's chat (every PC's launcher) saying when
// and roughly where (Lobby v2 group 2; Dolphin says "Possible desync detected: X might have desynced at frame N").
static int g_desync_said[MAX_SEATS];
static int rs_can(int s);
static void desync_line(uint32_t f, int s, const NetDigest* mine, const NetDigest* o) {
    static const char* AREA[4] = {"the players' coins, stars, items or places", "the board or the turn",
                                  "game-wide state", "story mode"};
    char where[200] = "";
    size_t k = 0;
    uint32_t secs = f / 30;
    if (o->omovl != mine->omovl) k += (size_t)snprintf(where + k, sizeof where - k, "a different screen is showing");
    for (int a = 0; a < 4; a++) {
        if (((o->areas ^ mine->areas) >> (8 * a)) & 0xFF)
            k += (size_t)snprintf(where + k, k < sizeof where ? sizeof where - k : 0, "%s%s", k ? "; " : "", AREA[a]);
    }
    if (!k) snprintf(where, sizeof where, "other game memory, such as a random number");
    if (rs_can(s))
        room_line(RL_WARN, -1, "", "%s's game went out of step with the host's at frame %u (%u:%02u in). Differs in: "
                  "%s. Repairing it: the host sends the parts of game memory that differ.",
                  g_rm_name[s][0] ? g_rm_name[s] : "A player", f, secs / 60, secs % 60, where);
    else
        room_line(RL_WARN, -1, "", "%s's game went out of step with the host's at frame %u (%u:%02u in). Differs in: "
                  "%s. Their game may now show something else: to be safe, leave (F8) and start a new match.",
                  g_rm_name[s][0] ? g_rm_name[s] : "A player", f, secs / 60, secs % 60, where);
}

// ---- Repair (Lobby v2 group 7, docs/netplay-lobby-v2.md section 15) ----
// When a player's game goes out of step, the host picks a frame R a little ahead (past any frame that player can have
// played). At R both PCs keep a copy of their memory with the noise ranges blanked (screen buffers, sound: they're
// never compared). The player's game stops at R while it asks the host, in turn: which 32 KB areas differ (it sends
// its fingerprint of each area), the fingerprints of the 256-byte pieces in those areas, then the pieces that differ.
// It writes them into its memory (never into its noise ranges), checks the areas now match, and plays on. Only
// pieces that differ ever go over the network: the parts loaded from the ROM are the same on every PC (the game
// check compares the ROMs' hashes), so they never differ and are never sent. The host then checks the next 60
// frames' fingerprints: all equal = repaired. Each player gets up to 3 repairs a match.

static int rs_can(int s) { return !g_rs_off && g_rs_tries[s] < RS_TRIES; }

// A copy of this frame's memory with the noise ranges blanked (build_active's list, this frame's).
static int rs_snapshot(void) {
    if (!g_rs_mem) g_rs_mem = (uint8_t*)malloc(RDRAM_SIZE);
    if (!g_rs_mem) return 0;
    memcpy(g_rs_mem, g_rdram, RDRAM_SIZE);
    for (int i = 0; i < g_act_n; i++) memset(g_rs_mem + g_act_lo[i], 0, g_act_hi[i] - g_act_lo[i]);
    return 1;
}
static uint64_t rs_piece_fp(uint32_t p) {
    return hash_words(g_rs_mem + (size_t)p * RS_PIECE, RS_PIECE, 0x9E3779B97F4A7C15ull ^ p);
}
// Write a piece of the host's memory into the game's, leaving this PC's noise ranges alone.
static void rs_write(uint32_t p, const uint8_t* src) {
    uint8_t* mem = (uint8_t*)g_rdram;
    uint32_t lo = p * RS_PIECE, hi = lo + RS_PIECE, cur = lo;
    for (int i = 0; i < g_act_n && cur < hi; i++) {
        uint32_t nlo = g_act_lo[i], nhi = g_act_hi[i];
        if (nhi <= cur) continue;
        if (nlo >= hi) break;
        if (nlo > cur) memcpy(mem + cur, src + (cur - lo), nlo - cur);
        cur = nhi < hi ? nhi : hi;
    }
    if (cur < hi) memcpy(mem + cur, src + (cur - lo), hi - cur);
}
static void rs_send(int to, uint32_t kind, uint32_t n, const void* body, size_t len) {
    NetHead h;
    head_init(&h, PK_RSYNC, (uint32_t)(g_net == 1 ? to : g_seat));
    h.rs_seq = g_rs_seq;
    h.rs_at = g_rs_at;
    h.rs_kind = kind;
    h.rs_n = n;
    net_send(to, &h, body, len);
}

// Host: start a repair of seat s (one at a time). R is past every frame the player can have played: the newest agreed
// frame plus the most a maker can run ahead (golf), plus half a second.
static void rs_start(int s) {
    g_rs_seat = s;
    g_rs_seq++;
    g_rs_at = g_agreed_upto + max_buf() + 15;
    if (g_rs_at <= g_rec.frame) g_rs_at = g_rec.frame + 1;
    g_rs_have = 0;
    g_rs_their_got = 0;
    g_rs_ndiff = -1;
    g_rs_t = GetTickCount();
    g_rs_kb[s] = 0;
    g_rs_last[s] = g_rs_at;
    g_rs_check[s] = 0;
    say("frame %u: repair %u of seat %d: at frame %u\n", g_rec.frame, g_rs_seq, s, g_rs_at);
}

static void rs_fail(int s, const char* why) {
    g_rs_check[s] = 0;
    say("frame %u: repair of seat %d FAILED: %s\n", g_rec.frame, s, why);
    room_line(RL_WARN, -1, "", "Couldn't repair %s's game (%s). %s", g_rm_name[s][0] ? g_rm_name[s] : "a player", why,
              rs_can(s) ? "Trying again." : g_turn_saves ? "Restarting from the last turn instead."
                                          : "Their game may now show something else: to be safe, leave (F8) and "
                                            "start a new match.");
    if (!rs_can(s)) {
        g_desync_said[s] = 1;
        g_restart_req = 2;  // (B: restart from the last turn, if the party saved one)
    }
}

// Host, at the start of frame n (its fingerprint is made): R's memory.
static void rs_host_frame(uint32_t n) {
    if (g_rs_seat < 0 || n != g_rs_at || g_rs_have) return;
    g_rs_have = rs_snapshot();
    memcpy(g_rs_area, g_rec.bucket, sizeof g_rs_area);
    say("frame %u: repair %u: the host's memory at R kept%s\n", n, g_rs_seq, g_rs_have ? "" : " (NO MEMORY)");
}

// Host: what a guest's INPUT says about the repair.
static void rs_host_input(int s, const NetHead* h) {
    if (s != g_rs_seat || !g_rs_seq) return;
    if (h->rs_missed == g_rs_seq) {  // it was past R already: again, later
        say("frame %u: repair %u: seat %d was past frame %u; again\n", g_rec.frame, g_rs_seq, s, g_rs_at);
        rs_start(s);
        return;
    }
    if (h->rs_done != g_rs_seq) return;
    g_rs_seat = -1;
    g_rs_kb[s] = h->rs_n;  // (what the player took: each piece once)
    if (h->rs_ok) {
        g_rs_check[s] = g_rs_at + RS_CHECK;  // the next frames must match (host_compare says when they do)
        say("frame %u: repair %u: seat %d took %u bytes and matches at R; checking frames to %u\n", g_rec.frame,
            g_rs_seq, s, h->rs_n, g_rs_check[s]);
    } else {
        rs_fail(s, g_rs_ndiff > RS_MAX_AREAS ? "too much of the game differs" : "it didn't work");
    }
}

// Host: a RSYNC packet from guest s.
static void rs_host_packet(int s, const NetHead* h, const uint8_t* body, int len) {
    if (s != g_rs_seat || h->rs_seq != g_rs_seq || !g_rs_have) return;
    if (h->rs_kind == RS_AREAS && h->rs_n < 2 && len >= 128 * 8) {
        memcpy(g_rs_their + 128 * h->rs_n, body, 128 * 8);
        g_rs_their_got |= 1u << h->rs_n;
        if (g_rs_their_got == 3 && g_rs_ndiff < 0) {
            int n = 0;
            for (uint32_t b = 0; b < BUCKETS; b++) {
                if (g_rs_their[b] == g_rs_area[b]) continue;
                if (n < RS_MAX_AREAS) g_rs_diff[n] = b;
                n++;
            }
            g_rs_ndiff = n;
            say("frame %u: repair %u: %d area(s) of 32 KB differ\n", g_rec.frame, g_rs_seq, n);
        }
        if (g_rs_ndiff >= 0) {  // the list: (area, its fingerprint) each
            uint32_t out[RS_MAX_AREAS * 3];
            int n = g_rs_ndiff > RS_MAX_AREAS ? 0 : g_rs_ndiff;
            for (int i = 0; i < n; i++) {
                out[3 * i] = g_rs_diff[i];
                out[3 * i + 1] = (uint32_t)g_rs_area[g_rs_diff[i]];
                out[3 * i + 2] = (uint32_t)(g_rs_area[g_rs_diff[i]] >> 32);
            }
            rs_send(s, RS_DIFF, g_rs_ndiff > RS_MAX_AREAS ? 0xFFFFu : (uint32_t)n, out, (size_t)n * 12);
        }
    } else if (h->rs_kind == RS_ASK_PFP && h->rs_n <= 16 && len >= (int)h->rs_n * 4) {
        const uint32_t* areas = (const uint32_t*)body;
        for (uint32_t i = 0; i < h->rs_n && i < 8; i++) {  // the pieces' fingerprints of each area asked for
            uint64_t fp[RS_PER_AREA];
            uint32_t b = areas[i];
            if (b >= BUCKETS) continue;
            for (uint32_t k = 0; k < RS_PER_AREA; k++) fp[k] = rs_piece_fp(b * RS_PER_AREA + k);
            rs_send(s, RS_PFP, b, fp, sizeof fp);
        }
    } else if (h->rs_kind == RS_ASK_PCS && h->rs_n <= 48 && len >= (int)h->rs_n * 4) {
        const uint32_t* want = (const uint32_t*)body;
        for (uint32_t i = 0; i < h->rs_n; i += RS_PER_PKT) {  // the pieces asked for, RS_PER_PKT a packet
            uint8_t out[RS_PER_PKT * (4 + RS_PIECE)];
            uint32_t k = 0;
            for (; k < RS_PER_PKT && i + k < h->rs_n; k++) {
                uint32_t p = want[i + k] < RS_PIECES ? want[i + k] : 0;
                memcpy(out + k * 4, &p, 4);
                memcpy(out + RS_PER_PKT * 4 + k * RS_PIECE, g_rs_mem + (size_t)p * RS_PIECE, RS_PIECE);
            }
            rs_send(s, RS_PCS, k, out, sizeof out);
        }
    }
}

// Guest: the host's FRAME says repair rs_seq is at frame rs_at.
static void rs_guest_told(const NetHead* h) {
    if (!h->rs_seq || h->rs_seq == g_rs_seq) return;
    g_rs_seq = h->rs_seq;
    g_rs_at = h->rs_at;
    if (g_played > g_rs_at) {  // too late: we played that frame already
        g_rs_missed = g_rs_seq;
        g_rs_stage = 0;
        say("frame %u: repair %u at frame %u: past it already\n", g_rec.frame, g_rs_seq, g_rs_at);
        return;
    }
    g_rs_stage = 1;
    g_rs_ndiff = -1;
    say("frame %u: repair %u: this game stops at frame %u to take the host's memory\n", g_rec.frame, g_rs_seq,
        g_rs_at);
}

static void rs_guest_finish(int ok, const char* why) {
    int match = 0;
    if (ok) {  // do the areas match the host's now?
        build_active();  // (the same list as at R: NetSetDynNoise and the mask haven't changed since)
        for (int i = 0; i < g_rs_ndiff; i++) match += hash_bucket(g_rdram, g_rs_diff[i]) == g_rs_dhash[i];
        ok = match == g_rs_ndiff;
    }
    say("frame %u: repair %u %s: %u bytes taken, %d of %d area(s) match the host's now%s%s (%u ms)\n", g_rec.frame,
        g_rs_seq, ok ? "done" : "FAILED", g_rs_bytes, match, g_rs_ndiff < 0 ? 0 : g_rs_ndiff, why ? ": " : "",
        why ? why : "", GetTickCount() - g_rs_t);
    g_rs_done = g_rs_seq;
    g_rs_ok = (uint32_t)ok;
    g_rs_stage = 0;
}

// Guest: is this frame held for a repair? (net_wait asks every turn of its loop.)
static int rs_hold(uint32_t n) {
    if (g_net != 2 || !g_rs_stage || n != g_rs_at) return 0;
    if (g_rs_stage == 1) {  // just got here: our memory at R
        if (!rs_snapshot()) {
            rs_guest_finish(0, "no memory for the copy");
            return 0;
        }
        g_rs_stage = 2;
        g_rs_t = GetTickCount();
        g_rs_sent = 0;
        g_rs_bytes = 0;
        g_rs_need_n = g_rs_got_n = 0;
        memset(g_rs_pfp_got, 0, sizeof g_rs_pfp_got);
        memset(g_rs_need, 0, sizeof g_rs_need);
        memset(g_rs_got, 0, sizeof g_rs_got);
        say("frame %u: repair %u: stopped here; asking the host\n", n, g_rs_seq);
    }
    if (GetTickCount() - g_rs_t > RS_GIVE_UP) rs_guest_finish(0, "the host didn't answer in time");
    return g_rs_stage == 2;
}

// Guest: ask for the next thing while stopped at R: again after a ping and a bit if the answer hasn't come (sooner
// would only get the same answer twice), at once when a step is complete (g_rs_sent = 0).
static void rs_guest_tick(void) {
    DWORD now = GetTickCount();
    if (g_net != 2 || g_rs_stage != 2 || (g_rs_sent && now - g_rs_sent < 30 + g_ping_live[g_seat] * 3 / 2)) return;
    g_rs_sent = now;
    if (g_rs_ndiff < 0) {  // 1: our area fingerprints (in two halves)
        rs_send(0, RS_AREAS, 0, g_rec.bucket, 128 * 8);
        rs_send(0, RS_AREAS, 1, g_rec.bucket + 128, 128 * 8);
        return;
    }
    uint32_t ask[48], n = 0;
    for (int i = 0; i < g_rs_ndiff && n < 8; i++) {  // 2: the pieces' fingerprints of the areas that differ
        if (!g_rs_pfp_got[i]) ask[n++] = g_rs_diff[i];
    }
    if (n) {
        rs_send(0, RS_ASK_PFP, n, ask, n * 4);
        return;
    }
    for (uint32_t p = 0; p < RS_PIECES && n < 48; p++) {  // 3: the pieces that differ
        if (((g_rs_need[p >> 3] >> (p & 7)) & 1) && !((g_rs_got[p >> 3] >> (p & 7)) & 1)) ask[n++] = p;
    }
    if (n) {
        g_rs_ask_goal = g_rs_got_n + n;
        rs_send(0, RS_ASK_PCS, n, ask, n * 4);
        return;
    }
    rs_guest_finish(1, NULL);  // 4: everything is here
}

// Guest: a RSYNC packet from the host.
static void rs_guest_packet(const NetHead* h, const uint8_t* body, int len) {
    if (h->rs_seq != g_rs_seq || g_rs_stage != 2) return;
    if (h->rs_kind == RS_DIFF) {
        if (g_rs_ndiff >= 0) return;
        if (h->rs_n == 0xFFFFu) {
            g_rs_ndiff = RS_MAX_AREAS + 1;
            rs_guest_finish(0, "too much differs");
            return;
        }
        if (h->rs_n > RS_MAX_AREAS || len < (int)h->rs_n * 12) return;
        const uint32_t* w = (const uint32_t*)body;
        for (uint32_t i = 0; i < h->rs_n; i++) {
            g_rs_diff[i] = w[3 * i] < BUCKETS ? w[3 * i] : 0;
            g_rs_dhash[i] = w[3 * i + 1] | ((uint64_t)w[3 * i + 2] << 32);
        }
        g_rs_ndiff = (int)h->rs_n;
        say("frame %u: repair %u: %d area(s) differ\n", g_rec.frame, g_rs_seq, g_rs_ndiff);
        g_rs_sent = 0;  // (ask for the next thing now)
    } else if (h->rs_kind == RS_PFP && len >= (int)(RS_PER_AREA * 8)) {
        const uint64_t* fp = (const uint64_t*)body;
        for (int i = 0; i < g_rs_ndiff; i++) {
            if (g_rs_diff[i] != h->rs_n || g_rs_pfp_got[i]) continue;
            g_rs_pfp_got[i] = 1;
            for (uint32_t k = 0; k < RS_PER_AREA; k++) {
                uint32_t p = h->rs_n * RS_PER_AREA + k;
                if (rs_piece_fp(p) != fp[k]) g_rs_need[p >> 3] |= (uint8_t)(1u << (p & 7)), g_rs_need_n++;
            }
        }
        {
            int all = 1;
            for (int i = 0; i < g_rs_ndiff; i++) all &= g_rs_pfp_got[i];
            if (all) g_rs_sent = 0;  // (on to the pieces now)
        }
    } else if (h->rs_kind == RS_PCS && h->rs_n <= RS_PER_PKT && len >= (int)(RS_PER_PKT * (4 + RS_PIECE))) {
        for (uint32_t k = 0; k < h->rs_n; k++) {
            uint32_t p;
            memcpy(&p, body + k * 4, 4);
            if (p >= RS_PIECES || !((g_rs_need[p >> 3] >> (p & 7)) & 1) || ((g_rs_got[p >> 3] >> (p & 7)) & 1))
                continue;
            if (!g_rs_test_skip) rs_write(p, body + RS_PER_PKT * 4 + k * RS_PIECE);
            g_rs_got[p >> 3] |= (uint8_t)(1u << (p & 7));
            g_rs_got_n++;
            g_rs_bytes += RS_PIECE;
        }
        if (g_rs_got_n >= g_rs_ask_goal) g_rs_sent = 0;  // (everything asked for came: on at once)
    }
}


// ---- Restart from this turn (Lobby v2 group 7b): the code ----
static void net_receive(void);
static void net_send_all(void);
// The plan for after the restart, for the launcher: "PCs|name/controller|..." per game port ("" = computer).
static void rst_plan(char* out, size_t cap) {
    size_t k = (size_t)snprintf(out, cap, "%d", g_seats);
    for (int q = 0; q < 4 && k < cap; q++) {
        int e = pm_at(g_pmap, q);
        if (e && (e - 1) / 4 < MAX_SEATS)
            k += (size_t)snprintf(out + k, cap - k, "|%s/%d", g_rm_name[(e - 1) / 4], (e - 1) % 4);
        else
            k += (size_t)snprintf(out + k, cap - k, "|");
    }
}

// Host: is the match's save file on disk at least as new as the last turn save? (The game writes it a moment later.)
static int rst_save_written(void) {
    wchar_t path[MAX_PATH];
    WIN32_FILE_ATTRIBUTE_DATA a;
    swprintf(path, MAX_PATH, L"%ls\\saves\\mp3_netplay\\online.bin", g_data_dir);
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &a)) return 0;
    return CompareFileTime(&a.ftLastWriteTime, &g_turn_saved_ft) >= 0;
}

// Host: restart now (g_restart_req): tell everyone, then close; the launcher opens the room again.
static void rst_host(void) {
    char plan[300];
    DWORD t0;
    int why = (int)InterlockedExchange(&g_restart_req, 0);
    if (!why || g_ended) return;
    if (!g_turn_saves) {
        if (!g_restart_said_no) {
            g_restart_said_no = 1;
            room_line(RL_WARN, -1, "", "Can't restart from this turn: this party hasn't saved a turn (the party's save "
                      "setting may be off). To be safe, leave (F8) and start a new match.");
        }
        say("frame %u: restart asked (%s) but no turn was saved in this match\n", g_rec.frame,
            why == 2 ? "the repair gave up" : "the host's button");
        return;
    }
    rst_plan(plan, sizeof plan);
    say("frame %u: RESTART from the last turn (%s; %u turn saves; plan %s)\n", g_rec.frame,
        why == 2 ? "the repair gave up" : "the host's button", g_turn_saves, plan);
    room_line(RL_SYSTEM, -1, "", "Restarting from the start of the last turn: every game closes and opens again with "
              "the host's save, and comes back to this room by itself. Then pick your save file and continue the party "
              "in the game's menu.");
    g_ended = ENDED_RESTART;
    t0 = GetTickCount();
    while (GetTickCount() - t0 < 1500) {  // (the players hear it: FRAME `ended`, and the chat line)
        net_receive();
        net_send_all();
        Sleep(20);
    }
    while (!rst_save_written() && GetTickCount() - t0 < 6000) Sleep(50);
    say("frame %u: the save file is %s\n", g_rec.frame, rst_save_written() ? "written" : "NOT newer than the turn save");
    if (g_room) {
        rm_begin();
        g_room->phase = RP_REOPEN;
        rm_w(g_room->restart_plan, 300, plan);
        rm_w(g_room->status, 400, "Restarting the match from the last turn ...");
        rm_end();
    }
    room_quit("restarting the match from the last turn");
}

// Player: the host restarts the match: close; the launcher starts the game again and joins the same room.
static void rst_guest(void) {
    say("frame %u: the host restarts the match from the last turn\n", g_rec.frame);
    if (g_room) {
        rm_begin();
        g_room->phase = RP_RESTART;
        g_room->restart_kind = 1;
        g_room->host_opts[0] = 0;
        rm_w(g_room->status, 400, "The host is restarting the match from the last turn: your game opens again and "
                                  "comes back to the room by itself.");
        rm_end();
    }
    room_quit("the host restarts the match");
}

// Every frame (and while waiting): a restart asked for or announced?
static void rst_tick(void) {
    if (g_net == 1 && g_room && InterlockedExchange(&g_room->cmd_restart, 0)) g_restart_req = 1;
    if (g_net == 1 && g_restart_req) rst_host();
    if (g_net == 2 && g_ended == ENDED_RESTART) rst_guest();
}

// Host: compare every frame all seats have fingerprinted.
static void host_compare(void) {
    for (;;) {
        uint32_t f = g_cmp_next;
        int first = -1;
        for (int s = 0; s < g_seats; s++) {
            if (g_dig_upto[s] <= f) return;
        }
        const NetDigest* mine = &g_dig[0][f % NET_RING];
        for (int s = 1; s < g_seats; s++) {
            const NetDigest* o = &g_dig[s][f % NET_RING];
            if (o->sum == mine->sum) {
                if (g_rs_check[s] && f >= g_rs_check[s]) {  // every frame from R to here matched: repaired
                    g_rs_check[s] = 0;
                    g_desync_said[s] = 0;  // (a new difference later gets its line and a repair again)
                    say("frame %u: repair of seat %d CHECKED: frames %u-%u match\n", f, s, g_rs_last[s] + 1, f);
                    room_line(RL_SYSTEM, -1, "", "Repaired: %s's game matches the host's again (%u KB of game "
                              "memory sent).", g_rm_name[s][0] ? g_rm_name[s] : "A player", (g_rs_kb[s] + 1023) / 1024);
                }
                continue;
            }
            if (first < 0) first = s;
            if (g_rs_last[s] && f <= g_rs_last[s]) continue;  // (known: the repair at g_rs_last[s] is for it)
            if (g_rs_check[s]) rs_fail(s, "it went out of step again right after");
            if (!g_desync_said[s]) {
                g_desync_said[s] = 1;
                desync_line(f, s, mine, o);
            }
            if (rs_can(s) && g_rs_seat < 0) {
                g_rs_tries[s]++;
                rs_start(s);
            }
        }
        if (first > 0) {
            const NetDigest* o = &g_dig[first][f % NET_RING];
            g_mismatches++;
            if (g_mismatches <= 20 || (g_mismatches % 300) == 0) {
                say("frame %u (overlay %#x, %u ms): DIFFERENT: fingerprint vs seat %d (overlay %#x there)%s\n", f,
                    mine->omovl, mine->ms, first, o->omovl, g_mismatches == 1 ? " [new area]" : "");
            }
            if (!g_dump_req) {  // the first difference: this copy's memory now, the guests' when they hear
                g_dump_req = f + 1;
                snap_save(f, "first difference");
            }
        }
        g_cmp_next = f + 1;
    }
}

static void net_receive(void) {
    char pkt[2048];
    struct sockaddr_in from;
    int fl = sizeof from, n;
    while ((n = recvfrom(g_sock, pkt, sizeof pkt, 0, (struct sockaddr*)&from, &fl)) >= (int)sizeof(NetHead)) {
        NetHead h;
        memcpy(&h, pkt, sizeof h);
        fl = sizeof from;
        if (h.magic != NET_MAGIC || h.key_lo != (uint32_t)g_key || h.key_hi != (uint32_t)(g_key >> 32)) continue;
        if (h.type == PK_MSG) {  // the room's messages go on during the match (chat, out-of-step lines)
            if (g_net == 1 && h.seat >= 1 && h.seat < (uint32_t)g_seats && g_peer_known[h.seat])
                msg_packet((int)h.seat, &h, pkt, n, rm_deliver);
            else if (g_net == 2 && h.seat == (uint32_t)g_seat)
                msg_packet(0, &h, pkt, n, rm_deliver);
            continue;
        }
        if (h.count > NET_BATCH || h.dcount > NET_BATCH) continue;
        const uint32_t* body = (const uint32_t*)(pkt + sizeof h);
        if (g_net == 1 && h.type == PK_INPUT && h.seat >= 1 && h.seat < (uint32_t)g_seats &&
            n >= (int)(sizeof h + h.count * REP_WORDS * 4 + h.dcount * sizeof(NetDigest))) {
            int s = (int)h.seat;
            if (!g_peer_known[s]) say("network: seat %d joined\n", s);
            g_peer[s] = from;  // (re)learned every packet: a guest's address may change behind its router
            g_peer_known[s] = 1;
            if (h.ack_a > g_guest_has[s]) g_guest_has[s] = h.ack_a;
            if (h.techo) {
                uint32_t smp = GetTickCount() - h.techo - h.thold;
                if (smp < 10000) g_ping_live[s] = g_ping_live[s] ? (3 * g_ping_live[s] + smp + 2) / 4 : smp;
            }
            for (int k = 0; k < MAX_SEATS; k++) {
                if (h.rhas[k] > g_rel_has[s][k]) g_rel_has[s][k] = h.rhas[k];
            }
            rs_host_input(s, &h);  // (before the digests: a finished repair's check starts with them)
            if (g_mode == MODE_GOLF && h.golf_req && g_golf_want < 0 && s != g_golf_seat) g_golf_want = s;
            if (g_mode == MODE_GOLF && h.golf_stopped && g_golf_asked && s == g_golf_seat && g_golf_want >= 0)
                golf_switch(h.golf_stopped);
            for (uint32_t i = 0; i < h.count; i++) {
                uint32_t f = h.first + i;
                if (f == g_rep_upto[s]) {  // only the next one in order (older = repeats; newer = come again)
                    memcpy(g_rep[s][f % NET_RING], body + i * REP_WORDS, REP_WORDS * 4);
                    g_rep_upto[s] = f + 1;
                }
            }
            const NetDigest* d = (const NetDigest*)(body + h.count * REP_WORDS);
            for (uint32_t i = 0; i < h.dcount; i++) {
                uint32_t f = h.dfirst + i;
                if (f == g_dig_upto[s]) {
                    memcpy(&g_dig[s][f % NET_RING], &d[i], sizeof d[i]);
                    g_dig_upto[s] = f + 1;
                }
            }
        } else if (g_net == 1 && h.type == PK_MADE && h.seat >= 1 && h.seat < (uint32_t)g_seats &&
                   n >= (int)(sizeof h + h.count * AGR_WORDS * 4)) {
            for (uint32_t i = 0; i < h.count; i++) {  // a guest with control made these: in order, from that guest only
                uint32_t f = h.first + i;
                int known, mk;
                if (f != g_agreed_upto) continue;
                mk = maker_of(f, &known);
                if (known && mk != (int)h.seat) break;
                memcpy(g_agreed[f % NET_RING], body + i * AGR_WORDS, AGR_WORDS * 4);
                g_agreed_upto = f + 1;
            }
        } else if (g_net == 2 && h.type == PK_RELAY && h.seat == (uint32_t)g_seat && h.rseat < (uint32_t)g_seats &&
                   h.rseat != (uint32_t)g_seat && n >= (int)(sizeof h + h.count * REP_WORDS * 4)) {
            int k = (int)h.rseat;
            for (uint32_t i = 0; i < h.count; i++) {
                uint32_t f = h.first + i;
                if (f == g_rep_upto[k] || (i == 0 && f > g_rep_upto[k])) {  // (a jump: what the host no longer keeps)
                    memcpy(g_rep[k][f % NET_RING], body + i * REP_WORDS, REP_WORDS * 4);
                    g_rep_upto[k] = f + 1;
                }
            }
        } else if (h.type == PK_RSYNC && n >= (int)sizeof h) {
            if (g_net == 1 && h.seat >= 1 && h.seat < (uint32_t)g_seats && g_peer_known[h.seat])
                rs_host_packet((int)h.seat, &h, (const uint8_t*)body, n - (int)sizeof h);
            else if (g_net == 2 && h.seat == (uint32_t)g_seat)
                rs_guest_packet(&h, (const uint8_t*)body, n - (int)sizeof h);
        } else if (g_net == 1 && h.type == PK_BYE && h.seat >= 1 && h.seat < (uint32_t)g_seats && g_rm_playing) {
            if (!g_ended) {  // a player left on purpose (F8 / Leave match / End match): the match ends for everyone now
                g_ended = h.seat + 1;
                g_end_kind = END_BYE;
                say("network: player %u said goodbye: the match ends\n", h.seat + 1);
            }
        } else if (g_net == 2 && h.type == PK_FRAME && h.seat == (uint32_t)g_seat &&
                   n >= (int)(sizeof h + h.count * AGR_WORDS * 4)) {
            if (h.made_has > g_made_has) g_made_has = h.made_has;
            if (h.golf_seq != g_golf_seq && g_mode == MODE_GOLF) {  // a hand-over (golf)
                g_golf_seq = h.golf_seq;
                g_golf_at = h.golf_at;
                g_golf_seat = (int)h.golf_seat;
                g_golf_prev = (int)h.golf_prev;
                g_golf_stop_at = 0;
                say("frame %u: golf: seat %d has control from frame %u\n", g_rec.frame, g_golf_seat, g_golf_at);
            }
            if (h.golf_stop && g_golf_seat == g_seat && !g_golf_stop_at) {  // the host asks us to hand over control
                g_golf_stop_at = g_agreed_upto > g_golf_at ? g_agreed_upto : g_golf_at;
                say("frame %u: golf: handing over control: making no frames from %u\n", g_rec.frame, g_golf_stop_at);
            }
            rs_guest_told(&h);
            if (h.ack_a > g_host_has_rep) g_host_has_rep = h.ack_a;
            if (h.ack_b > g_host_has_dig) g_host_has_dig = h.ack_b;
            g_host_heard = GetTickCount();
            g_host_waiting = h.waiting;
            if (h.ended && !g_ended) g_ended = h.ended;
            if (h.tstamp) g_tstamp_in = h.tstamp, g_tstamp_at = g_host_heard;
            if (h.ping) g_ping_live[g_seat] = h.ping;
            if (h.pmap && h.pmap != g_pmap) {
                if (g_pmap) say("frame %u: the host changed the ports: %08x -> %08x\n", g_rec.frame, g_pmap, h.pmap);
                g_pmap = h.pmap;
            }
            if (h.dchg_at > g_dchg_at && h.dchg_d >= 1 && h.dchg_d <= 30) {
                g_dchg_at = h.dchg_at;
                g_dchg_d = h.dchg_d;
                say("frame %u: the host changes the buffer to %u from frame %u\n", g_rec.frame, g_dchg_d, g_dchg_at);
            }
            if (h.dump && !g_dump_req) {
                g_dump_req = h.dump;
                snap_save(h.dump - 1, "first difference, asked by the host");
            }
            for (uint32_t i = 0; i < h.count; i++) {
                uint32_t f = h.first + i;
                if (f == g_agreed_upto) {
                    memcpy(g_agreed[f % NET_RING], body + i * AGR_WORDS, AGR_WORDS * 4);
                    g_agreed_upto = f + 1;
                }
            }
        }
    }
    if (g_net == 1) {
        if (g_rs_seat >= 0 && GetTickCount() - g_rs_t > RS_GIVE_UP + 15000) {  // (no answer at all)
            int s = g_rs_seat;
            g_rs_seat = -1;
            rs_fail(s, "it didn't answer in time");
        }
        host_golf_tick();
        int made = make_frames();
        if (made || (g_mode != MODE_FAIR && g_agreed_upto > g_rec.frame + 1)) host_buffer_decide();  // (right after making: before sending)
        host_compare();
    } else {
        make_frames();
    }
}

static void net_send_all(void) {
    DWORD now = GetTickCount();
    room_chat_tick();  // (a line typed in the launcher during the match)
    if (g_net == 1) {
        for (int s = 1; s < g_seats; s++) {
            host_send(s);
            host_relay(s);
            if (g_peer_known[s]) msg_flush(s, now);
        }
    } else {
        guest_send();
        guest_send_made();
        rs_guest_tick();
        msg_flush(0, now);
    }
}

// One frame over the network. Returns the agreed flags and writes the agreed controllers (frames < D: nothing
// pressed, every flag set, as in pair mode).
static uint32_t net_wait(uint32_t* pads_out, DWORD budget);
static int ov_typing(void);
static void host_buffer_asks(uint32_t n);
static void host_ports_asks(void);
static uint32_t net_step(uint32_t local, const uint32_t* pads_in, uint32_t* pads_out) {
    uint32_t n = g_rec.frame;
    rst_tick();
    if (g_net == 1) host_buffer_asks(n);
    if (g_net == 1) host_ports_asks();
    if (g_dchg_at && n >= g_dchg_at && g_delay != g_dchg_d) {  // a buffer change starts now (Lobby v2 group 3)
        if (n > g_dchg_at) say("frame %u: LATE buffer change (it was for frame %u)\n", n, g_dchg_at);
        say("frame %u: buffer %u -> %u\n", n, g_delay, g_dchg_d);
        g_delay = g_dchg_d;
    }
    // Our report from this frame (kept by the frame it was made at; whoever makes the frames picks which to use:
    // Lobby v2 group 6), and our fingerprint of it.
    g_rep[g_seat][n % NET_RING][0] = local;
    memcpy(g_rep[g_seat][n % NET_RING] + 1, pads_in, PAD_WORDS * 4);
    if (ov_typing()) memset(g_rep[g_seat][n % NET_RING] + 1, 0, 4 * NP_READS * 4);  // (F6 box: nothing pressed)
    g_rep_upto[g_seat] = n + 1;
    g_from_now = NONE_FROM;
    auto_note(n);
    if (g_snap) {  // this frame's memory, as the fingerprint below sees it
        memcpy(g_snap + (size_t)(n % g_snap_n) * RDRAM_SIZE, g_rdram, RDRAM_SIZE);
        g_snap_frame[n % g_snap_n] = n;
    }
    NetDigest* d = &g_dig[g_seat][n % NET_RING];
    d->sum = digest_sum(&g_rec);
    d->frame = n;
    d->omovl = (uint32_t)g_rec.omovl;
    d->ms = g_rec.ms;
    d->areas = 0;
    for (int k = 0; k < 4; k++) {
        uint64_t x = g_rec.named[k];
        x ^= x >> 32;
        x ^= x >> 16;
        x ^= x >> 8;
        d->areas |= (uint32_t)(x & 0xFF) << (8 * k);
    }
    g_dig_upto[g_seat] = n + 1;
    if (g_net == 1) rs_host_frame(n);
    net_receive();
    net_send_all();
    if (n < g_delay0) {
        for (int p = 0; p < 4; p++) {
            for (int k = 0; k < NP_READS; k++) pads_out[p * NP_READS + k] = 0;
            pads_out[PAD_ERR(p)] = pm_at(g_pmap, p) ? 0 : NO_CONTROLLER;
        }
        g_played = n + 1;
        return 0xFFFFFFFFu;
    }
    g_pend_start = g_pend_sent = GetTickCount();
    g_pend_local = local;
    memcpy(g_pend_pads, pads_in, PAD_WORDS * 4);
    if (g_agreed_upto <= n && n >= NET_WAIT_FROM) g_wait_frames++;
    return net_wait(pads_out, 100);
}

// Seats this PC is waiting for (bit per seat): the host knows; a guest goes by the host's word, or the host itself
// when the host has been silent for a second (or says nothing is missing: then it's our link to it).
static uint32_t waiting_for(void) {
    if (g_net == 1) return seats_missing(g_rec.frame);
    if (GetTickCount() - g_host_heard > 1000 || g_host_waiting == 0) return 1;
    return g_host_waiting;
}

// ---- "Waiting for Player 3 ... 5 s" ----
// While this PC waits for the network the game window doesn't redraw (the game thread is held in NetResume), so the
// game's own UI can't say anything then. Instead a little window of ours, always on top of the game window's
// top-left corner, not taking focus or clicks, drawn by a thread of its own. Shown after a second of waiting.
static HANDLE g_pop_thread;
static HWND g_pop, g_game_win;
static CRITICAL_SECTION g_pop_lock;
static char g_pop_text[512];
#define WM_POP_UPDATE (WM_APP + 1)

static BOOL CALLBACK find_game_window(HWND w, LPARAM lp) {
    DWORD pid = 0;
    RECT r;
    (void)lp;
    char cls[16];
    GetWindowThreadProcessId(w, &pid);
    if (pid != GetCurrentProcessId() || !GetClassNameA(w, cls, sizeof cls) || !strncmp(cls, "mp3net", 6)) return TRUE;
    if (w != g_pop && IsWindowVisible(w) && GetClientRect(w, &r) && r.right > 200) {  // (not one of our own windows)
        g_game_win = w;
        return FALSE;
    }
    return TRUE;
}

// The in-match windows stay with the game window (Lobby v2 section 18; user, 2026-12-08: "these messages should be
// attached to the game"). They are separate windows of our own threads (the game thread may stand still in a network
// wait, so they are never owned by the game window: an owner on another thread would tie their input to it). Instead
// every placing goes through win_follow: the game window minimised or hidden = our window hidden; this program in
// front = on top; another program in front = just above the game window, so that program covers it like the game.
static int win_game_gone(void) {
    if (!g_game_win || !IsWindow(g_game_win)) EnumWindows(find_game_window, 0);
    return g_game_win && (IsIconic(g_game_win) || !IsWindowVisible(g_game_win));
}
static HWND win_above_game(void) {  // the window to go right after (under) so ours sits just above the game
    DWORD pid = 0;
    HWND f = GetForegroundWindow(), prev;
    if (f) GetWindowThreadProcessId(f, &pid);
    if (!g_game_win || pid == GetCurrentProcessId()) return HWND_TOPMOST;
    prev = GetWindow(g_game_win, GW_HWNDPREV);
    while (prev) {  // (past our own windows)
        pid = 0;
        GetWindowThreadProcessId(prev, &pid);
        if (pid != GetCurrentProcessId()) break;
        prev = GetWindow(prev, GW_HWNDPREV);
    }
    if (!prev || (GetWindowLongW(prev, GWL_EXSTYLE) & WS_EX_TOPMOST)) return HWND_NOTOPMOST;
    return prev;
}
// Show w at x, y (cx, cy) with the game; returns 0 when it was hidden instead (the game minimised).
static int win_follow(HWND w, int x, int y, int cx, int cy) {
    if (win_game_gone()) {
        if (IsWindowVisible(w)) {
            ShowWindow(w, SW_HIDE);
        }
        return 0;
    }
    SetWindowPos(w, win_above_game(), x, y, cx, cy, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    return 1;
}

static LRESULT CALLBACK pop_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        RECT r;
        char text[512];
        HDC dc = BeginPaint(w, &ps);
        HFONT font = CreateFontA(-20, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
        EnterCriticalSection(&g_pop_lock);
        memcpy(text, g_pop_text, sizeof text);
        LeaveCriticalSection(&g_pop_lock);
        GetClientRect(w, &r);
        {
            HBRUSH bg = CreateSolidBrush(TH_HEAD), edge = CreateSolidBrush(TH_ACCENT);
            RECT bar = {0, 0, 4, r.bottom};
            FillRect(dc, &r, bg);
            FillRect(dc, &bar, edge);
            DeleteObject(bg);
            DeleteObject(edge);
        }
        SelectObject(dc, font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, TH_TEXT);
        r.left += 14;
        r.top += 8;
        r.right -= 14;
        DrawTextA(dc, text, -1, &r, DT_WORDBREAK | DT_LEFT | DT_NOPREFIX);
        DeleteObject(font);
        EndPaint(w, &ps);
        return 0;
    }
    if (msg == WM_POP_UPDATE || msg == WM_TIMER) {  // (the timer: keep with the game window)
        int show;
        EnterCriticalSection(&g_pop_lock);
        show = g_pop_text[0] != 0;
        LeaveCriticalSection(&g_pop_lock);
        if (show) {
            POINT p = {24, 24};
            if (!g_game_win || !IsWindow(g_game_win)) EnumWindows(find_game_window, 0);
            SIZE sz = {400, 24};
            HDC dc = GetDC(w);
            HFONT font = CreateFontA(-20, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                                     "Segoe UI");
            HGDIOBJ old = SelectObject(dc, font);
            {  // the box fits the text, wrapped to stay inside the game window (300-900 px)
                RECT tr = {0, 0, 900, 0}, gr;
                if (g_game_win && GetClientRect(g_game_win, &gr) && gr.right - 76 < tr.right)
                    tr.right = gr.right - 76 < 300 ? 300 : gr.right - 76;
                EnterCriticalSection(&g_pop_lock);
                DrawTextA(dc, g_pop_text, -1, &tr, DT_CALCRECT | DT_WORDBREAK | DT_LEFT | DT_NOPREFIX);
                LeaveCriticalSection(&g_pop_lock);
                sz.cx = tr.right;
                sz.cy = tr.bottom;
            }
            SelectObject(dc, old);
            DeleteObject(font);
            ReleaseDC(w, dc);
            if (g_game_win) ClientToScreen(g_game_win, &p);
            if (win_follow(w, p.x, p.y, sz.cx + 28, sz.cy + 16) && msg == WM_POP_UPDATE) InvalidateRect(w, NULL, TRUE);
        } else {
            ShowWindow(w, SW_HIDE);
        }
        return 0;
    }
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    return DefWindowProcA(w, msg, wp, lp);
}

static DWORD WINAPI pop_thread(LPVOID arg) {
    WNDCLASSA wc;
    MSG m;
    (void)arg;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = pop_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "mp3net_waiting";
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    RegisterClassA(&wc);
    g_pop = CreateWindowExA(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT,
                            wc.lpszClassName, "", WS_POPUP, 0, 0, 520, 40, NULL, NULL, wc.hInstance, NULL);
    if (!g_pop) return 0;
    SetLayeredWindowAttributes(g_pop, 0, 215, LWA_ALPHA);
    SetTimer(g_pop, 1, 200, NULL);
    PostMessageA(g_pop, WM_POP_UPDATE, 0, 0);
    while (GetMessageA(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    return 0;
}

// text = what to say, or "" to hide it.
static void pop_say(const char* text) {
    if (g_room && !g_rm_playing) {  // in the room: the launcher shows it
        room_status(text);
        return;
    }
    if (!g_pop_thread) {
        if (!text[0]) return;
        InitializeCriticalSection(&g_pop_lock);
        g_pop_thread = CreateThread(NULL, 0, pop_thread, NULL, 0, NULL);
    }
    EnterCriticalSection(&g_pop_lock);
    int same = strcmp(g_pop_text, text) == 0;
    if (!same) snprintf(g_pop_text, sizeof g_pop_text, "%s", text);
    LeaveCriticalSection(&g_pop_lock);
    if (!same && g_pop) PostMessageA(g_pop, WM_POP_UPDATE, 0, 0);
}

static uint32_t waiting_for(void);
static void pop_waiting(void) {
    char text[128];
    DWORD secs = (GetTickCount() - g_pend_start) / 1000;
    uint32_t m;
    int n = 0, first = 1;
    if (secs < 1) return;
    m = waiting_for();
    n = snprintf(text, sizeof text, "Waiting for ");
    for (int s = 0; s < MAX_SEATS; s++) {
        if (m & (1u << s)) {
            n += snprintf(text + n, sizeof text - n, "%sPlayer %d", first ? "" : ", ", s + 1);
            first = 0;
        }
    }
    snprintf(text + n, sizeof text - n, " ...  %lu s  (the match ends at %lu s)", (unsigned long)secs,
             (unsigned long)(g_give_up / 1000));
    pop_say(text);
}

#include "matchbox.c"  // the in-match boxes (UI milestone step 3)
#include "overlay.c"   // the in-match overlay: corner note, chat lines, F6 box (Lobby v2 group 3)

// The match is over (a player left, or the host said so): tell the guests (host), then play on alone.
static uint32_t net_end(uint32_t* pads_out) {
    rst_tick();
    if (!g_ended) {
        uint32_t m = waiting_for();
        int s = 0;
        while (s < MAX_SEATS - 1 && !(m & (1u << s))) s++;
        g_ended = (uint32_t)s + 1;
    }
    say("frame %u: player %u (seat %u) left; the match has ended, going on alone\n", g_rec.frame, g_ended, g_ended - 1);
    if (g_net == 1) {
        for (int k = 0; k < 5; k++) net_send_all();
    }
    g_net_dead = 1;
    g_pending = 0;
    pop_say("");
    ask_hide(ASK_WAIT);
    match_ended_say();
    memcpy(pads_out, g_pend_pads, PAD_WORDS * 4);
    return g_pend_local;
}

// Waits up to `budget` ms for this frame's agreed packet. Returns its flags and writes its controllers, or, if it
// isn't here yet, leaves g_pending set for the mod to call NetResume (which comes back here).
static uint32_t net_wait(uint32_t* pads_out, DWORD budget) {
    uint32_t n = g_rec.frame;
    DWORD entered = GetTickCount();
    g_pending = 1;
    while (g_agreed_upto <= n || rs_hold(n)) {  // (rs_hold: stopped here for a repair)
        DWORD now = GetTickCount();
        rst_tick();
        if (g_ended) return net_end(pads_out);
        // Out of patience: a minute (3 at the very start, while everyone's game loads) without the frame (plus a
        // minute for each Keep waiting).
        if (now - g_pend_start > (n < 2 + g_delay0 ? 3 * g_give_up : g_give_up) + g_wait_extra) return net_end(pads_out);
        if (now - entered >= budget) {
            if (g_room && g_rm_playing) {
                match_ui_tick();
                if (match_waiting((now - g_pend_start) / 1000)) return net_end(pads_out);
            } else {
                pop_waiting();
            }
            return 0;
        }
        fd_set rs;
        struct timeval tv = {0, 10000};
        FD_ZERO(&rs);
        FD_SET(g_sock, &rs);
        select(0, &rs, NULL, NULL, &tv);
        net_receive();
        now = GetTickCount();
        if (now - g_pend_sent >= 10) {
            net_send_all();
            g_pend_sent = now;
        }
    }
    g_pending = 0;
    g_played = n + 1;
    if (g_pop_text[0]) pop_say("");
    match_wait_over();
    if (n >= NET_WAIT_FROM) {
        DWORD w = GetTickCount() - g_pend_start;
        g_wait_ms += w;
        if (w > g_wait_max) g_wait_max = w;
    }
    if (n % 900 == 899) {
        say("frame %u (%u ms): waited for the network on %u frames, %u ms in all, longest %u ms; %u different so far\n",
            n, g_rec.ms, g_wait_frames, g_wait_ms, g_wait_max, g_mismatches);
        if (g_net == 1) say("    fingerprints compared for frames 0-%u\n", g_cmp_next ? g_cmp_next - 1 : 0);
        if (g_rdram)  // (where the game is: screen, and on a board the turn, player and save setting)
            say("    screen 0x%02X; board turn %d of %d, player %d, save setting %d\n", g_rec.omovl,
                (int8_t)rd8(0x800CD05B), (int8_t)rd8(0x800CD05A), (int8_t)rd8(0x800CD067), (int8_t)rd8(0x800CD06A));
    }
    const uint32_t* a = g_agreed[n % NET_RING];
    memcpy(pads_out, a + 1, PAD_WORDS * 4);
    g_from_now = a[AGR_FROM];
    if (g_net == 2 && n >= NET_WAIT_FROM) {  // frames here but not played yet: how far behind the maker this PC runs
        uint32_t ahead = g_agreed_upto - n - 1;
        g_lag_sum += ahead, g_lag_n++;
        if (ahead > g_lag_max) g_lag_max = ahead;
        if (n % 900 == 899) {
            say("    frames waiting to be played: %u on average, at most %u\n", g_lag_n ? g_lag_sum / g_lag_n : 0,
                g_lag_max);
            g_lag_sum = g_lag_n = g_lag_max = 0;
        }
    }
    return a[0];
}

static void finish_frame(uint32_t agreed, const uint32_t* pads_out);

// Is this frame's agreed packet still on its way? 0 = no (go on). Else 1 | seats waited for << 8 (bit per seat) |
// seconds waited << 16. Also bit 1 = the match has ended (a player left; seat + 1 in bits 4-6): this PC plays on alone.
EXPORT void NetPending(uint8_t* rdram, recomp_context* ctx) {
    uint32_t r = 0;
    (void)rdram;
    if (g_pending) {
        uint32_t secs = (GetTickCount() - g_pend_start) / 1000;
        r = 1 | (waiting_for() << 8) | ((secs > 0xFFFF ? 0xFFFF : secs) << 16);
    }
    if (g_ended) r |= 2 | ((g_ended & 0xF) << 4);
    ctx->r[2] = r;
}

// Waits a little more (up to 100 ms) for this frame's agreed packet: a0 = where to write the agreed controllers.
// Returns the agreed flags (when NetPending then says 0) like NetDigestFrame.
EXPORT void NetResume(uint8_t* rdram, recomp_context* ctx) {
    uint32_t* pads_out = (uint32_t*)(rdram + ((uint32_t)ctx->r[4] - 0x80000000u));
    uint32_t agreed = 0;
    if (g_pending) {
        agreed = net_wait(pads_out, 100);
        if (!g_pending) finish_frame(agreed, pads_out);
    }
    ctx->r[2] = agreed;
}

// For the mod's on-screen note: input delay | ping (ms, capped at 65535) << 8 | network mode << 24 (0 none,
// 1 host, 2 guest) | picked from the ping << 26. Called after the first NetDigestFrame.
EXPORT void NetGetInfo(uint8_t* rdram, recomp_context* ctx) {
    uint32_t ping = g_ping_worst > 0xFFFF ? 0xFFFF : g_ping_worst;
    (void)rdram;
    ctx->r[2] = (g_delay & 0xFF) | (ping << 8) | ((uint32_t)(g_net & 3) << 24) | ((uint32_t)(g_delay_auto != 0) << 26);
}

// The frame whose reports this frame's agreed flags carry (0xFFFFFFFF = none: the first frames, defaults). The mod
// compares agreed flags with its own state at that frame (pictures) and keeps its start windows open until then
// (songs, voices). Fixed delay D: frame - D. The buffer can change in a match, so the DLL says (Lobby v2 group 3).
// Called after the frame's agreed packet is here (NetDigestFrame / NetResume).
EXPORT void NetAgreedFrom(uint8_t* rdram, recomp_context* ctx) {
    uint32_t n = g_rec.frame, r = n;
    (void)rdram;
    if (g_play) r = n < g_play_n ? g_play[n].from : n;  // (replays: as recorded)
    else if (g_shared && !g_pair_dead) r = n >= g_delay ? n - g_delay : NONE_FROM;
    else if (g_net && g_sock != INVALID_SOCKET && !g_net_dead) r = g_from_now;
    ctx->r[2] = r;
}

// Input delay for the mod (0 unless pair mode set one). Called after the first NetDigestFrame, which reads settings.
EXPORT void NetGetDelay(uint8_t* rdram, recomp_context* ctx) {
    (void)rdram;
    ctx->r[2] = g_delay;
}

// The fake controller (MP3NET_FAKE_PAD): taps A every 1.5 s and B every 2.3 s, and walks the stick left / centre /
// right every 2/3 s. Different per seat so the copies' players don't move in step.
static uint32_t fake_read(uint32_t frame) {
    uint32_t f = frame + 17u * (uint32_t)g_seat, b = 0;
    if (f % 45 < 2) b |= 0x8000;  // A
    if (f % 70 < 2) b |= 0x4000;  // B
    int8_t x = (int8_t)((int)((f / 20) % 3) * 60 - 60);
    return (b << 16) | ((uint32_t)(uint8_t)x << 8);
}

// MP3NET_FAKE_PAD2: controller 2's pattern (Z every 1.3 s, R every 1.9 s, the stick up / centre / down every 0.5 s)
static uint32_t fake_read2(uint32_t frame) {
    uint32_t f = frame + 17u * (uint32_t)(g_seat + 4), b = 0;
    if (f % 39 < 2) b |= 0x2000;  // Z
    if (f % 57 < 2) b |= 0x0010;  // R
    int8_t y = (int8_t)((int)((f / 15) % 3) * 50 - 50);
    return (b << 16) | (uint32_t)(uint8_t)y;
}

// The end of a frame: what it ran with into the recording (agreed, so a netplay seat records the shared run).
static void finish_frame(uint32_t agreed, const uint32_t* pads_out) {
    if (g_rec_out) {
        RecFrame rf;
        rf.frame = g_rec.frame;
        rf.rnd_seed = g_rec.rnd_seed;
        rf.flags = agreed;
        rf.from = g_play ? g_rec.frame
                : g_shared && !g_pair_dead ? (g_rec.frame >= g_delay ? g_rec.frame - g_delay : NONE_FROM)
                : g_net && g_sock != INVALID_SOCKET && !g_net_dead ? g_from_now : g_rec.frame;
        memcpy(rf.pads, pads_out, PAD_WORDS * 4);
        fwrite(&rf, sizeof rf, 1, g_rec_out);
        if ((g_frame & 31) == 0) fflush(g_rec_out);
    }
}

// The game's save code (mod.c hooks): 0 _InitEeprom, 1 _ReadEeprom, 2 ReadEepromCommonBuf, 3 ReadEepromBox, (5 WriteEepromBox: a board / duel turn save)
// 4 WriteEeprom. Logged with the frame; ones before the first frame wait until the log is open.
static void save_events_say(void) {
    static const char* names[] = {"_InitEeprom", "_ReadEeprom", "ReadEepromCommonBuf", "ReadEepromBox", "WriteEeprom",
                                   "WriteEepromBox"};
    for (; g_save_ev_said < g_save_ev_n && g_save_ev_said < 32; g_save_ev_said++)
        say("save: %s at frame %u\n", names[g_save_ev[g_save_ev_said][0] % 6], g_save_ev[g_save_ev_said][1]);
}
EXPORT void NetSaveEvent(uint8_t* rdram, recomp_context* ctx) {
    (void)rdram;
    if (g_save_ev_n < 32) {
        g_save_ev[g_save_ev_n][0] = (uint32_t)ctx->r[4];
        g_save_ev[g_save_ev_n][1] = g_frame;
    }
    g_save_ev_n++;
    if (((uint32_t)ctx->r[4] == 4 || (uint32_t)ctx->r[4] == 5) && g_rm_playing) {  // a save in the match, on a board
        int ov = g_rec.omovl;
        if ((ov >= 0x48 && ov <= 0x4E) || (ov >= 0x5B && ov <= 0x61)) {
            SYSTEMTIME st;
            GetSystemTime(&st);
            SystemTimeToFileTime(&st, &g_turn_saved_ft);
            g_turn_saves++;
            say("frame %u: a turn save (%s)\n", g_frame, ctx->r[4] == 5 ? "WriteEepromBox" : "WriteEeprom");
        }
    }
    if (g_frame) save_events_say();
}

EXPORT void NetDigestFrame(uint8_t* rdram, recomp_context* ctx) {
    uint32_t local = (uint32_t)ctx->r[4], agreed = local;
    uint32_t* pads_in = (uint32_t*)(rdram + ((uint32_t)ctx->r[5] - 0x80000000u));
    uint32_t* pads_out = (uint32_t*)(rdram + ((uint32_t)ctx->r[6] - 0x80000000u));
    g_noise_mask = (uint32_t)ctx->r[7];  // which "when=N" noise ranges apply this frame (mod.c noise_mask)
    if (g_frame == 0) {
        setup();
        save_events_say();
        if (g_play && g_play_n && rd32(rdram, A_RND_SEED) != g_play[0].rnd_seed) {  // start from the recorded seed
            *(uint32_t*)(rdram + (A_RND_SEED - 0x80000000u)) = g_play[0].rnd_seed;
            if (g_play_report) fprintf(g_play_report, "frame 0: seed set from the recording\n");
        }
    }
    if (g_fake_pad) {
        uint32_t rd = g_fake_pad == 3 ? 0 : fake_read(g_frame);
        // Mode 2 (test runs with a person in seat 1): also taps Start on the minigame rules screen (overlay 0x70),
        // which waits for a person to press it. Mode 1 is unchanged (the netplay tests use it).
        if (g_fake_pad == 2 && rd32(rdram, A_OMOVL) == 0x70 && g_frame % 60 < 2) rd |= 0x1000u << 16;
        for (int k = 0; k < NP_READS; k++) pads_in[0 * NP_READS + k] = rd;
        pads_in[PAD_ERR(0)] = 0;
        if (g_fake_pad2) {
            uint32_t r2 = fake_read2(g_frame);
            for (int k = 0; k < NP_READS; k++) pads_in[1 * NP_READS + k] = r2;
            pads_in[PAD_ERR(1)] = 0;
        }
    }
    if (g_frame == g_break_at) *(uint32_t*)(rdram + (A_RND_SEED - 0x80000000u)) ^= 0x5A5A5A5Au;
    match_ui_tick();  // (room mode, in a match: F8, Leave match, the boxes)
    if (g_net || g_shared || g_play_seats) {  // the same controller count on every PC (see A_NUM_CONTROLLERS_WORD)
        static int said;
        uint32_t* w = (uint32_t*)(rdram + (A_NUM_CONTROLLERS_WORD - 0x80000000u));
        int count = g_net && g_nports ? g_nports : g_seats;  // (online: the ports with a controller)
        if ((*w & 0xFFFF) != (uint32_t)count && !said) {  // the count the game found at boot
            say("frame %u: the game found %u controller(s) on this PC; online every PC counts %d (one per port "
                "with a player)\n", g_frame, *w & 0xFFFF, count);
            said = 1;
        }
        *w = (*w & 0xFFFF0000u) | (uint32_t)(count & 0xFFFF);
    }
    DigestRecord* r = &g_rec;
    r->frame = g_frame++;
    r->vi = rd32(rdram, A_VI);
    r->rnd_seed = rd32(rdram, A_RND_SEED);
    r->omovl = (int32_t)rd32(rdram, A_OMOVL);
    r->ms = GetTickCount() - g_t0;
    r->named[0] = hash_region(rdram, A_GWPLAYER, 4 * 0x38);
    r->named[1] = hash_region(rdram, A_GWSYSTEM, 0xA4);
    r->named[2] = hash_region(rdram, A_GWCOMMON, 0xA4);
    r->named[3] = hash_region(rdram, A_GWSTORY, 0x74);
    build_active();
    for (uint32_t b = 0; b < BUCKETS; b++) {
        r->bucket[b] = hash_bucket(rdram, b);
    }
    if (g_log) {
        fwrite(r, sizeof *r, 1, g_log);
        if ((g_frame & 31) == 0) fflush(g_log);
    }
    if (r->frame == g_dump_at) save_rdram(rdram, "MP3NET_DUMP_AT");
    if (g_play && r->frame < g_play_n) {  // replay: the recorded packet
        const RecFrame* p = &g_play[r->frame];
        if (p->rnd_seed != r->rnd_seed && g_play_bad < 0) {
            g_play_bad = (int)r->frame;
            if (g_play_report) {
                fprintf(g_play_report, "frame %u: DIFFERENT random seed %08x (recorded %08x)\n", r->frame, r->rnd_seed,
                        p->rnd_seed);
                fflush(g_play_report);
            }
        }
        agreed = p->flags;
        memcpy(pads_out, p->pads, PAD_WORDS * 4);
        if (r->frame % 30 == 0) {  // on screen: how far along
            char t[96];
            snprintf(t, sizeof t, "Replay: %u%%  (frame %u of %u)", (unsigned)((uint64_t)r->frame * 100 / g_play_n),
                     r->frame, g_play_n);
            pop_say(t);
        }
        if (r->frame + 1 == g_play_n) {
            if (g_play_report) {
                fprintf(g_play_report, "frame %u: recording ended; seed %s\n", r->frame,
                        g_play_bad < 0 ? "matched on every frame" : "differed (see above)");
                fflush(g_play_report);
            }
            pop_say("The replay has ended. Your own controllers play from here.");
            g_play_end_t = GetTickCount();
        }
    } else if (g_play && g_play_end_t && GetTickCount() - g_play_end_t > 6000) {
        g_play_end_t = 0;
        pop_say("");
        memcpy(pads_out, pads_in, PAD_WORDS * 4);
    } else if (g_shared && !g_pair_dead) {
        agreed = pair_step(rdram, local, pads_in, pads_out);
    } else if (g_net && g_sock != INVALID_SOCKET && !g_net_dead) {
        g_rdram = rdram;
        agreed = net_step(local, pads_in, pads_out);
        if (g_pending) {  // the mod calls NetResume until it's here; that one records the frame
            ctx->r[2] = 0;
            return;
        }
    } else {
        memcpy(pads_out, pads_in, PAD_WORDS * 4);  // on its own: this PC's controllers as they are
    }
    finish_frame(agreed, pads_out);
    ctx->r[2] = agreed;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved) {
    (void)inst; (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        FILETIME ft;
        GetSystemTimeAsFileTime(&ft);
        g_attach_ft = ((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    }
    if (reason == DLL_PROCESS_DETACH && g_snap && g_frame > 0) {
        // The game is closing: save the newest kept frame's memory too, so a screen that got stuck (players closed
        // the game to get out) can be taken apart afterwards (2026-12-03: Mini-Game House play-again screen).
        uint32_t best = 0xFFFFFFFFu;
        for (uint32_t i = 0; i < g_snap_n; i++)
            if (g_snap_frame[i] != 0xFFFFFFFFu && (best == 0xFFFFFFFFu || g_snap_frame[i] > best)) best = g_snap_frame[i];
        if (best != 0xFFFFFFFFu) snap_save(best, "game closed");
    }
    if (reason == DLL_PROCESS_DETACH) {
        if (g_log) fclose(g_log);
        if (g_rec_out) fclose(g_rec_out);
        if (g_play_report) {
            fprintf(g_play_report, "end: %u frames played, recording had %u\n", g_frame, g_play_n);
            fclose(g_play_report);
        }
        g_rec_out = g_play_report = NULL;
        if (g_report) {
            fprintf(g_report, "end: %u frames, %u different\n", g_frame, g_mismatches);
            fclose(g_report);
        }
        g_log = g_report = NULL;
    }
    if (reason == DLL_PROCESS_DETACH && g_sock != INVALID_SOCKET) {
        closesocket(g_sock);
        WSACleanup();
    }
    return TRUE;
}
