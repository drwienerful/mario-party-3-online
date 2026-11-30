// mp3_netplay.dll: the PC-side half of the netplay mod (mods/netplay). The runtime loads it from the mods folder,
// next to mp3_netplay.nrm, and the mod calls its functions through RECOMP_IMPORT(".", ...).
//
// Phase 1 step 1: the desync checker's recorder. NetDigestFrame is called once per game frame (at FlushController's
// start, on the game's main thread) and appends one record to <MP3NET_LOG or %TEMP%>\digest-<pid>.bin:
//   u32 frame, u32 vi (D_800D2094_main), u32 rnd_seed, s32 omovl,
//   u64 named[4] (GwPlayer x4, GwSystem, GwCommon, GwStory), u64 bucket[256] (RDRAM in 32 KB pieces).
// Only hashes are written, never game memory. tools/digest_cmp.py compares two files.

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
    uint64_t named[4];
    uint64_t bucket[BUCKETS];
} DigestRecord;
#pragma pack(pop)

static FILE* g_log;
static uint32_t g_frame;
static DigestRecord g_rec;

static uint32_t rd32(const uint8_t* rdram, uint32_t addr) {
    return *(const uint32_t*)(rdram + (addr - 0x80000000u));  // words are stored in host order
}

// Fast 64-bit hash of whole u64 words (len is a multiple of 8).
static uint64_t hash_words(const uint8_t* p, uint32_t len) {
    uint64_t h = 0x9E3779B97F4A7C15ull ^ len;
    const uint64_t* w = (const uint64_t*)p;
    for (uint32_t i = 0; i < len / 8; i++) {
        h ^= w[i];
        h *= 0xBF58476D1CE4E5B9ull;
        h ^= h >> 31;
    }
    return h;
}

static uint64_t hash_region(const uint8_t* rdram, uint32_t addr, uint32_t len) {
    return hash_words(rdram + (addr - 0x80000000u), (len + 7) & ~7u);
}

static void open_log(void) {
    char dir[MAX_PATH], path[MAX_PATH];
    DWORD n = GetEnvironmentVariableA("MP3NET_LOG", dir, sizeof dir);
    if (n == 0 || n >= sizeof dir) {
        n = GetTempPathA(sizeof dir, dir);
        if (n == 0 || n >= sizeof dir) return;
    }
    snprintf(path, sizeof path, "%s\\digest-%lu.bin", dir, (unsigned long)GetCurrentProcessId());
    g_log = fopen(path, "wb");
    if (g_log) {
        static char buf[1 << 20];
        setvbuf(g_log, buf, _IOFBF, sizeof buf);
        fwrite("MP3NDG1\0", 1, 8, g_log);
    }
}

EXPORT void NetDigestFrame(uint8_t* rdram, recomp_context* ctx) {
    (void)ctx;
    if (g_frame == 0) open_log();
    DigestRecord* r = &g_rec;
    r->frame = g_frame++;
    r->vi = rd32(rdram, A_VI);
    r->rnd_seed = rd32(rdram, A_RND_SEED);
    r->omovl = (int32_t)rd32(rdram, A_OMOVL);
    r->named[0] = hash_region(rdram, A_GWPLAYER, 4 * 0x38);
    r->named[1] = hash_region(rdram, A_GWSYSTEM, 0xA4);
    r->named[2] = hash_region(rdram, A_GWCOMMON, 0xA4);
    r->named[3] = hash_region(rdram, A_GWSTORY, 0x74);
    for (uint32_t b = 0; b < BUCKETS; b++) {
        r->bucket[b] = hash_words(rdram + b * BUCKET_SIZE, BUCKET_SIZE);
    }
    if (g_log) {
        fwrite(r, sizeof *r, 1, g_log);
        if ((g_frame & 31) == 0) fflush(g_log);
    }
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved) {
    (void)inst; (void)reserved;
    if (reason == DLL_PROCESS_DETACH && g_log) {
        fclose(g_log);
        g_log = NULL;
    }
    return TRUE;
}
