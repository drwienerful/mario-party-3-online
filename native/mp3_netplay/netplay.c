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
//   MP3NET_DUMP_AT  also save RDRAM at this frame (any mode).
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
#include <windows.h>

#define EXPORT __declspec(dllexport)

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
#define MAX_SEATS 4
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
static uint32_t g_delay;  // MP3NET_DELAY (pair mode only)
static int g_loose;       // MP3NET_LOOSE
static uint32_t g_dump_at = 0xFFFFFFFFu;
static int g_fake_pad;
static int g_dumped;
static uint32_t g_mismatches;

// ---- Record / replay: "MP3REC1\0", then one RecFrame per game frame ----
typedef struct {
    uint32_t frame, rnd_seed, flags;
    uint32_t pads[PAD_WORDS];
} RecFrame;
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

// One bucket, leaving out the noise ranges.
static uint64_t hash_bucket(const uint8_t* rdram, uint32_t b) {
    uint32_t lo = b * BUCKET_SIZE, hi = lo + BUCKET_SIZE, cur = lo;
    uint64_t h = 0x9E3779B97F4A7C15ull ^ b;
    for (int i = 0; i < g_noise_n; i++) {  // sorted, not overlapping
        uint32_t nlo = g_noise_lo[i], nhi = g_noise_hi[i];
        if (g_noise_when[i] >= 0 && !((g_noise_mask >> g_noise_when[i]) & 1u)) continue;  // its condition is off
        if (nhi <= cur || nlo >= hi) continue;
        if (nlo > cur) h = hash_words(rdram + cur, nlo - cur, h);
        cur = nhi < hi ? nhi : hi;
    }
    if (cur < hi) h = hash_words(rdram + cur, hi - cur, h);
    return h;
}

static void say(const char* fmt, ...) {
    va_list ap;
    if (!g_report) {
        char path[MAX_PATH];
        snprintf(path, sizeof path, "%s\\autopsy-seat%d.txt", g_dir, g_seat);
        g_report = fopen(path, "w");
        if (!g_report) return;
    }
    va_start(ap, fmt);
    vfprintf(g_report, fmt, ap);
    va_end(ap);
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
    if (GetEnvironmentVariableA("MP3NET_SEAT", buf, sizeof buf)) g_seat = atoi(buf) & 3;
    if (GetEnvironmentVariableA("MP3NET_SEATS", buf, sizeof buf)) g_seats = atoi(buf);
    if (g_seats < 2 || g_seats > MAX_SEATS) g_seats = 2;
    if (GetEnvironmentVariableA("MP3NET_DELAY", buf, sizeof buf)) g_delay = (uint32_t)atoi(buf);
    if (g_delay > 30) g_delay = 30;
    if (GetEnvironmentVariableA("MP3NET_LOOSE", buf, sizeof buf)) g_loose = atoi(buf) != 0;
    if (GetEnvironmentVariableA("MP3NET_RECORD", buf, sizeof buf)) {
        g_rec_out = fopen(buf, "wb");
        if (g_rec_out) fwrite("MP3REC1\0", 1, 8, g_rec_out);
    }
    if (GetEnvironmentVariableA("MP3NET_REPLAY", buf, sizeof buf)) {
        FILE* f = fopen(buf, "rb");
        char magic[8];
        snprintf(path, sizeof path, "%s\\replay.txt", g_dir);
        g_play_report = fopen(path, "w");
        if (f && fread(magic, 1, 8, f) == 8 && memcmp(magic, "MP3REC1\0", 8) == 0) {
            fseek(f, 0, SEEK_END);
            long len = ftell(f) - 8;
            fseek(f, 8, SEEK_SET);
            g_play_n = (uint32_t)(len / (long)sizeof(RecFrame));
            g_play = (RecFrame*)malloc(g_play_n * sizeof(RecFrame) + 1);
            if (g_play) g_play_n = (uint32_t)fread(g_play, sizeof(RecFrame), g_play_n, f);
        }
        if (f) fclose(f);
        if (g_play_report) {
            fprintf(g_play_report, "replay %s: %u frames\n", buf, g_play ? g_play_n : 0);
            fflush(g_play_report);
        }
        g_fake_pad = 0;  // the recording's controllers, nothing else
    }
    if (g_play || !GetEnvironmentVariableA("MP3NET_PAIR", buf, sizeof buf)) g_delay = 0;  // delay is a pair setting
    if (!g_play && GetEnvironmentVariableA("MP3NET_PAIR", buf, sizeof buf)) {
        char name[MAX_PATH];
        snprintf(name, sizeof name, "Local\\mp3net_%s", buf);
        HANDLE h = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(Shared), name);
        if (h) g_shared = (Shared*)MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared));
        say("pair '%s': seat %d of %d, %s; %d noise ranges; input delay %u%s\n", buf, g_seat, g_seats,
            g_shared ? "shared memory ok" : "NO shared memory", g_noise_n, g_delay,
            g_loose && g_delay ? ", loose" : "");
    }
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

EXPORT void NetDigestFrame(uint8_t* rdram, recomp_context* ctx) {
    uint32_t local = (uint32_t)ctx->r[4], agreed = local;
    uint32_t* pads_in = (uint32_t*)(rdram + ((uint32_t)ctx->r[5] - 0x80000000u));
    uint32_t* pads_out = (uint32_t*)(rdram + ((uint32_t)ctx->r[6] - 0x80000000u));
    g_noise_mask = (uint32_t)ctx->r[7];  // which "when=N" noise ranges apply this frame (mod.c noise_mask)
    if (g_frame == 0) {
        setup();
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
        if (r->frame + 1 == g_play_n && g_play_report) {
            fprintf(g_play_report, "frame %u: recording ended; seed %s\n", r->frame,
                    g_play_bad < 0 ? "matched on every frame" : "differed (see above)");
            fflush(g_play_report);
        }
    } else if (g_shared && !g_pair_dead) {
        agreed = pair_step(rdram, local, pads_in, pads_out);
    } else {
        memcpy(pads_out, pads_in, PAD_WORDS * 4);  // on its own: this PC's controllers as they are
    }
    if (g_rec_out) {  // what this frame ran with (agreed, so a netplay seat records the shared run)
        RecFrame rf;
        rf.frame = r->frame;
        rf.rnd_seed = r->rnd_seed;
        rf.flags = agreed;
        memcpy(rf.pads, pads_out, PAD_WORDS * 4);
        fwrite(&rf, sizeof rf, 1, g_rec_out);
        if ((g_frame & 31) == 0) fflush(g_rec_out);
    }
    ctx->r[2] = agreed;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved) {
    (void)inst; (void)reserved;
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
    return TRUE;
}
