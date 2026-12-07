// The "game set" (netplay Phase 3 step 1): everything that must be the same on every PC for lockstep, as short codes.
// Included by netplay.c (one file to compile); uses its say().
//
//   game program   SHA-256 of MarioParty3Recompiled.exe
//   ROM            SHA-256 of the game's stored ROM copy (<data>\*.z64); only the code ever leaves this PC
//   mod <id>       for each turned-on mod, in load order: SHA-256 of its .nrm + its .dll files + mod_config\<id>.json
//   option         "Board Movement" and "Map Scrolling" (general.json): they change how fast players walk;
//                  "Character Models" (general.json, game v0.2.59+): which model files load, so the memory differs;
//                  "Input Lag" (graphics.json, v0.2.59+): the game's frame loop waits; "Aspect Ratio" (graphics.json):
//                  the launcher sets Original (Expand lays out memory by each window's shape). Since v0.2.59 the game saves a
//                  setting only once it is changed, so a missing one counts as its default (Original / Reduced).
// <data> = the folder the game keeps settings, saves and mods in (portable copy: the game folder): the parent of the
// folder this DLL was loaded from (mods\). A mod's id, version and .dll names come from the mod.json inside its .nrm
// (a zip; inflate below), as the game reads them, so renamed .nrm files still match.
// The save is logged (its code) but not compared: step 2 has every PC play on the host's save.
// Lobby v2 group 2: gs_recheck makes it again (the host's Check again: no waiting for mods.json, the file list for
// mod downloads kept); gs_table lays every seat's set out as the game check table; gs_opt_lines lists the host's
// options that differ, for the launcher to put in the online copy before a restart.
// v0.2.59's settings were checked again (2026-12-07): its other new settings (texture filter, refresh rate, mouse,
// gyro, background input, ...) change the picture or this PC's own controller only, never the game's memory.
#include <bcrypt.h>

#define GS_MAX 20
enum { GS_PROGRAM = 1, GS_ROM = 2, GS_MOD = 3, GS_OPTION = 4 };
#pragma pack(push, 1)
typedef struct {
    uint8_t kind, pad[3];
    char id[28];    // mod id or option name
    char ver[12];   // mod version or option value
    uint8_t code[16];  // first 16 bytes of the SHA-256 (0 = not found)
} GsItem;
typedef struct {
    uint32_t n;
    GsItem it[GS_MAX];
} GameSet;
#pragma pack(pop)

// The game options that change play: file, key, name, the game's default (when the file doesn't have it).
static const char* GS_OPTS[5][4] = {
    {"general", "board_movement", "Board Movement", "Original"},
    {"general", "map_scrolling", "Map Scrolling", "Original"},
    {"general", "character_models", "Character Models", "Original"},
    {"graphics", "input_lag", "Input Lag", "Reduced"},
    {"graphics", "ar_option", "Aspect Ratio", "Expand"},
};

static GameSet g_set;             // this PC's
static int g_gs_quick;            // gs_build again (gs_recheck): no mods.json wait, no file list
static int g_set_ready;           // g_set was made
static wchar_t g_data_dir[MAX_PATH];
static ULONGLONG g_attach_ft;     // when the game loaded this DLL (file time; DllMain): the game had just started

// ---- SHA-256 (Windows' own) ----
typedef struct { BCRYPT_ALG_HANDLE alg; BCRYPT_HASH_HANDLE h; } Sha;
static int sha_begin(Sha* s) {
    memset(s, 0, sizeof *s);
    if (BCryptOpenAlgorithmProvider(&s->alg, BCRYPT_SHA256_ALGORITHM, NULL, 0) != 0) return 0;
    return BCryptCreateHash(s->alg, &s->h, NULL, 0, NULL, 0, 0) == 0;
}
static void sha_add(Sha* s, const void* p, size_t n) {
    if (s->h) BCryptHashData(s->h, (PUCHAR)p, (ULONG)n, 0);
}
static int sha_add_file(Sha* s, const wchar_t* path) {  // 0 = no such file
    FILE* f = _wfopen(path, L"rb");
    static uint8_t buf[1 << 16];
    size_t n;
    if (!f) return 0;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) sha_add(s, buf, n);
    fclose(f);
    return 1;
}
static void sha_end(Sha* s, uint8_t out16[16]) {
    uint8_t full[32];
    memset(full, 0, sizeof full);
    if (s->h) BCryptFinishHash(s->h, full, 32, 0);
    if (s->h) BCryptDestroyHash(s->h);
    if (s->alg) BCryptCloseAlgorithmProvider(s->alg, 0);
    memcpy(out16, full, 16);
}
static int code_zero(const uint8_t c[16]) {
    for (int i = 0; i < 16; i++) {
        if (c[i]) return 0;
    }
    return 1;
}

// ---- Inflate (raw deflate, RFC 1951), for the mod.json inside an .nrm ----
typedef struct {
    const uint8_t* in;
    size_t inlen, inpos;
    uint32_t bitbuf, bitcnt;
    uint8_t* out;
    size_t outlen, outpos;
    int err;
} Inf;
typedef struct { short count[16], symbol[288]; } Huff;

static int inf_bits(Inf* s, uint32_t need) {
    uint32_t val = s->bitbuf;
    while (s->bitcnt < need) {
        if (s->inpos >= s->inlen) {
            s->err = 1;
            return 0;
        }
        val |= (uint32_t)s->in[s->inpos++] << s->bitcnt;
        s->bitcnt += 8;
    }
    s->bitbuf = val >> need;
    s->bitcnt -= need;
    return (int)(val & ((1u << need) - 1));
}
static int inf_put(Inf* s, uint8_t b) {
    if (s->outpos >= s->outlen) {
        s->err = 1;
        return 0;
    }
    s->out[s->outpos++] = b;
    return 1;
}
static int huff_make(Huff* h, const short* len, int n) {
    short offs[16];
    int left = 1;
    memset(h->count, 0, sizeof h->count);
    for (int i = 0; i < n; i++) h->count[len[i]]++;
    if (h->count[0] == n) return 0;
    for (int l = 1; l < 16; l++) {
        left = (left << 1) - h->count[l];
        if (left < 0) return -1;
    }
    offs[1] = 0;
    for (int l = 1; l < 15; l++) offs[l + 1] = (short)(offs[l] + h->count[l]);
    for (int i = 0; i < n; i++) {
        if (len[i]) h->symbol[offs[len[i]]++] = (short)i;
    }
    return left;
}
static int huff_decode(Inf* s, const Huff* h) {
    int code = 0, first = 0, index = 0;
    for (int l = 1; l < 16; l++) {
        int count;
        code |= inf_bits(s, 1);
        if (s->err) return -1;
        count = h->count[l];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    s->err = 1;
    return -1;
}
static const short k_lbase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                                  35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
static const short k_lext[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const short k_dbase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769,
                                  1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const short k_dext[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

static void inf_codes(Inf* s, const Huff* lc, const Huff* dc) {
    for (;;) {
        int sym = huff_decode(s, lc);
        if (s->err) return;
        if (sym < 256) {
            if (!inf_put(s, (uint8_t)sym)) return;
        } else if (sym == 256) {
            return;
        } else {
            int len, dist;
            sym -= 257;
            if (sym >= 29) {
                s->err = 1;
                return;
            }
            len = k_lbase[sym] + inf_bits(s, (uint32_t)k_lext[sym]);
            sym = huff_decode(s, dc);
            if (s->err || sym < 0 || sym >= 30) {
                s->err = 1;
                return;
            }
            dist = k_dbase[sym] + inf_bits(s, (uint32_t)k_dext[sym]);
            if (s->err || (size_t)dist > s->outpos) {
                s->err = 1;
                return;
            }
            while (len--) {
                if (!inf_put(s, s->out[s->outpos - (size_t)dist])) return;
            }
        }
    }
}
static size_t inflate_raw(const uint8_t* in, size_t inlen, uint8_t* out, size_t outlen) {  // bytes out, 0 = failed
    static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    Inf s;
    int last;
    memset(&s, 0, sizeof s);
    s.in = in;
    s.inlen = inlen;
    s.out = out;
    s.outlen = outlen;
    do {
        int type;
        last = inf_bits(&s, 1);
        type = inf_bits(&s, 2);
        if (s.err) return 0;
        if (type == 0) {  // stored
            uint32_t len;
            s.bitbuf = s.bitcnt = 0;
            if (s.inpos + 4 > s.inlen) return 0;
            len = s.in[s.inpos] | (uint32_t)s.in[s.inpos + 1] << 8;
            s.inpos += 4;
            if (s.inpos + len > s.inlen) return 0;
            while (len--) {
                if (!inf_put(&s, s.in[s.inpos++])) return 0;
            }
        } else if (type == 1) {  // fixed codes
            static Huff lc, dc;
            static int made;
            if (!made) {
                short l[288];
                int i = 0;
                for (; i < 144; i++) l[i] = 8;
                for (; i < 256; i++) l[i] = 9;
                for (; i < 280; i++) l[i] = 7;
                for (; i < 288; i++) l[i] = 8;
                huff_make(&lc, l, 288);
                for (i = 0; i < 30; i++) l[i] = 5;
                huff_make(&dc, l, 30);
                made = 1;
            }
            inf_codes(&s, &lc, &dc);
        } else if (type == 2) {  // dynamic codes
            Huff lc, dc;
            short l[320];
            int nlen = inf_bits(&s, 5) + 257, ndist = inf_bits(&s, 5) + 1, ncode = inf_bits(&s, 4) + 4, i = 0;
            if (s.err || nlen > 286 || ndist > 30) return 0;
            for (; i < ncode; i++) l[order[i]] = (short)inf_bits(&s, 3);
            for (; i < 19; i++) l[order[i]] = 0;
            if (s.err || huff_make(&lc, l, 19) != 0) return 0;
            for (i = 0; i < nlen + ndist;) {
                int sym = huff_decode(&s, &lc), len = 0, rep;
                if (s.err) return 0;
                if (sym < 16) {
                    l[i++] = (short)sym;
                    continue;
                }
                if (sym == 16) {
                    if (i == 0) return 0;
                    len = l[i - 1];
                    rep = 3 + inf_bits(&s, 2);
                } else if (sym == 17) {
                    rep = 3 + inf_bits(&s, 3);
                } else {
                    rep = 11 + inf_bits(&s, 7);
                }
                if (s.err || i + rep > nlen + ndist) return 0;
                while (rep--) l[i++] = (short)len;
            }
            if (l[256] == 0) return 0;
            if (huff_make(&lc, l, nlen) < 0 || huff_make(&dc, l + nlen, ndist) < 0) return 0;
            inf_codes(&s, &lc, &dc);
        } else {
            return 0;
        }
        if (s.err) return 0;
    } while (!last);
    return s.outpos;
}

// ---- Small JSON helpers (the game's own files: flat, well formed) ----
static const char* json_key(const char* js, const char* key) {  // just after "key": (NULL = not there)
    char pat[64];
    const char* p;
    snprintf(pat, sizeof pat, "\"%s\"", key);
    p = strstr(js, pat);
    if (!p) return NULL;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    return *p == ':' ? p + 1 : NULL;
}
static const char* json_string_at(const char* p, char* out, size_t cap) {  // next "string" from p; NULL = none
    size_t k = 0;
    p = strchr(p, '"');
    if (!p) return NULL;
    for (p++; *p && *p != '"'; p++) {
        if (*p == '\\' && p[1]) p++;
        if (k + 1 < cap) out[k++] = *p;
    }
    out[k] = 0;
    return *p ? p + 1 : NULL;
}
static int json_str(const char* js, const char* key, char* out, size_t cap) {
    const char* p = json_key(js, key);
    out[0] = 0;
    return p && json_string_at(p, out, cap) != NULL;
}
static int json_list(const char* js, const char* key, char out[][64], int max) {  // ["a", "b"] -> out; count
    const char* p = json_key(js, key);
    int n = 0;
    if (!p || !(p = strchr(p, '['))) return 0;
    for (p++;;) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ',') p++;
        if (*p != '"' || n >= max) break;
        p = json_string_at(p, out[n++], 64);
        if (!p) break;
    }
    return n;
}
static int json_object_keys(const char* js, const char* key, char out[][64], int max) {  // {"a": [...], ...} keys
    const char* p = json_key(js, key);
    int n = 0, depth = 0;
    if (!p || !(p = strchr(p, '{'))) return 0;
    for (; *p; p++) {
        if (*p == '{' || *p == '[') depth++;
        else if (*p == '}' || *p == ']') {
            if (--depth == 0) break;
        } else if (*p == '"') {
            char s[64];
            const char* e = json_string_at(p, s, sizeof s);
            if (!e) break;
            p = e;
            while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
            if (depth == 1 && *p == ':' && n < max) snprintf(out[n++], 64, "%s", s);
            p--;
        }
    }
    return n;
}

static char* read_whole(const wchar_t* path, size_t* len_out) {  // malloc'd, 0-terminated; NULL = can't
    FILE* f = _wfopen(path, L"rb");
    long n;
    char* b;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0 || n > (64 << 20) || !(b = (char*)malloc((size_t)n + 1))) {
        fclose(f);
        return NULL;
    }
    if (fread(b, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        free(b);
        return NULL;
    }
    fclose(f);
    b[n] = 0;
    if (len_out) *len_out = (size_t)n;
    return b;
}

// mod.json from an .nrm (a zip). malloc'd text or NULL.
static char* nrm_manifest(const uint8_t* z, size_t n) {
    size_t eocd = 0, cd, cd_n;
    if (n < 22) return NULL;
    for (size_t i = n - 22 + 1; i-- > 0 && n - i < 22 + 65536;) {
        if (z[i] == 0x50 && z[i + 1] == 0x4B && z[i + 2] == 5 && z[i + 3] == 6) {
            eocd = i + 1;
            break;
        }
    }
    if (!eocd--) return NULL;
    cd_n = z[eocd + 10] | (size_t)z[eocd + 11] << 8;
    cd = z[eocd + 16] | (size_t)z[eocd + 17] << 8 | (size_t)z[eocd + 18] << 16 | (size_t)z[eocd + 19] << 24;
    for (size_t e = 0; e < cd_n && cd + 46 <= n; e++) {
        const uint8_t* c = z + cd;
        uint32_t method = c[10] | (uint32_t)c[11] << 8;
        uint32_t csize = c[20] | (uint32_t)c[21] << 8 | (uint32_t)c[22] << 16 | (uint32_t)c[23] << 24;
        uint32_t usize = c[24] | (uint32_t)c[25] << 8 | (uint32_t)c[26] << 16 | (uint32_t)c[27] << 24;
        uint32_t nl = c[28] | (uint32_t)c[29] << 8, xl = c[30] | (uint32_t)c[31] << 8, cl = c[32] | (uint32_t)c[33] << 8;
        uint32_t lh = c[42] | (uint32_t)c[43] << 8 | (uint32_t)c[44] << 16 | (uint32_t)c[45] << 24;
        if (cd + 46 + nl > n) return NULL;
        if (nl == 8 && memcmp(c + 46, "mod.json", 8) == 0 && lh + 30 <= n && usize < (1u << 20)) {
            const uint8_t* l = z + lh;
            size_t data = lh + 30 + (l[26] | (size_t)l[27] << 8) + (l[28] | (size_t)l[29] << 8);
            char* out = (char*)malloc(usize + 1);
            size_t got = 0;
            if (!out || data + csize > n) {
                free(out);
                return NULL;
            }
            if (method == 0 && csize == usize) {
                memcpy(out, z + data, usize);
                got = usize;
            } else if (method == 8) {
                got = inflate_raw(z + data, csize, (uint8_t*)out, usize);
            }
            if (got != usize) {
                free(out);
                return NULL;
            }
            out[usize] = 0;
            return out;
        }
        cd += 46 + nl + xl + cl;
    }
    return NULL;
}

static void gs_add(const char* id, const char* ver, int kind, const uint8_t code[16]) {
    GsItem* it;
    if (g_set.n >= GS_MAX) return;
    it = &g_set.it[g_set.n++];
    memset(it, 0, sizeof *it);
    it->kind = (uint8_t)kind;
    snprintf(it->id, sizeof it->id, "%s", id);
    snprintf(it->ver, sizeof it->ver, "%s", ver);
    if (code) memcpy(it->code, code, 16);
}

static void hex8(const uint8_t c[16], char out[17]) {
    for (int i = 0; i < 8; i++) snprintf(out + 2 * i, 3, "%02x", c[i]);
}

// This PC's mods (every .nrm in mods\, turned on or not), as the game reads them.
typedef struct {
    char id[64], ver[32], file[96];  // file: the .nrm's name (UTF-8)
    wchar_t path[MAX_PATH];
    char dll[4][64];
    int ndll;
} LocalMod;
static LocalMod* g_lm;
static int g_n_lm;

// The files of this PC's turned-on mods, as the host offers them (Phase 3 step 3): name = "mods/<file>" or
// "mod_config/<id>.json", the full SHA-256 and the size. Sent in PK_LIST packets.
#define GF_MAX 64
#pragma pack(push, 1)
typedef struct {
    char mod[28];    // the mod's id
    char name[64];   // "mods/x.nrm", "mods/x.dll", "mod_config/x.json"
    uint32_t size;
    uint8_t sha[32];
} GfEntry;
#pragma pack(pop)
static GfEntry g_files[GF_MAX];
static wchar_t g_file_path[GF_MAX][MAX_PATH];
static uint32_t g_nfiles;

static int sha_file(const wchar_t* path, uint8_t out[32], uint32_t* size) {  // 0 = no such file
    FILE* f = _wfopen(path, L"rb");
    static uint8_t buf[1 << 16];
    size_t n;
    uint32_t total = 0;
    Sha s;
    memset(out, 0, 32);
    if (!f) return 0;
    if (sha_begin(&s)) {
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
            sha_add(&s, buf, n);
            total += (uint32_t)n;
        }
        if (s.h) BCryptFinishHash(s.h, out, 32, 0);
        if (s.h) BCryptDestroyHash(s.h);
        if (s.alg) BCryptCloseAlgorithmProvider(s.alg, 0);
    }
    fclose(f);
    if (size) *size = total;
    return 1;
}
static void sha_mem(const void* p, size_t n, uint8_t out[32]) {
    Sha s;
    memset(out, 0, 32);
    if (!sha_begin(&s)) return;
    sha_add(&s, p, n);
    if (s.h) BCryptFinishHash(s.h, out, 32, 0);
    if (s.h) BCryptDestroyHash(s.h);
    if (s.alg) BCryptCloseAlgorithmProvider(s.alg, 0);
}
static void gf_add(const char* mod, const char* name, const wchar_t* path) {
    GfEntry* e;
    if (g_nfiles >= GF_MAX) return;
    e = &g_files[g_nfiles];
    memset(e, 0, sizeof *e);
    if (!sha_file(path, e->sha, &e->size)) return;
    snprintf(e->mod, sizeof e->mod, "%s", mod);
    snprintf(e->name, sizeof e->name, "%s", name);
    wcscpy(g_file_path[g_nfiles], path);
    g_nfiles++;
}

// Makes g_set (once). Logs it.
static void gs_build(void) {
    wchar_t path[MAX_PATH], mods_dir[MAX_PATH], *slash;
    HMODULE me = NULL;
    Sha s;
    uint8_t code[16];
    char* js;
    char enabled[GS_MAX][64], order[64][64], line[96];
    int n_en, n_ord, too_many = 0;
    LocalMod* mf;
    int n_mf = 0;
    if (g_set_ready) return;
    g_set_ready = 1;
    memset(&g_set, 0, sizeof g_set);
    free(g_lm);
    mf = g_lm = (LocalMod*)calloc(64, sizeof *mf);
    // folders
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCWSTR)(void*)&gs_build, &me);
    GetModuleFileNameW(me, mods_dir, MAX_PATH);
    if ((slash = wcsrchr(mods_dir, L'\\'))) *slash = 0;  // ...\mods
    wcscpy(g_data_dir, mods_dir);
    if ((slash = wcsrchr(g_data_dir, L'\\'))) *slash = 0;  // the data folder
    // game program
    GetModuleFileNameW(NULL, path, MAX_PATH);
    memset(code, 0, sizeof code);
    if (sha_begin(&s)) {
        sha_add_file(&s, path);
        sha_end(&s, code);
    }
    gs_add("game program", "", GS_PROGRAM, code);
    // ROM: the stored copy in the data folder
    {
        WIN32_FIND_DATAW fd;
        HANDLE h;
        swprintf(path, MAX_PATH, L"%ls\\*.z64", g_data_dir);
        memset(code, 0, sizeof code);
        h = FindFirstFileW(path, &fd);
        if (h != INVALID_HANDLE_VALUE) {
            swprintf(path, MAX_PATH, L"%ls\\%ls", g_data_dir, fd.cFileName);
            FindClose(h);
            if (sha_begin(&s)) {
                sha_add_file(&s, path);
                sha_end(&s, code);
            }
        }
        gs_add("ROM", "", GS_ROM, code);
    }
    // every .nrm in mods\: its manifest
    {
        WIN32_FIND_DATAW fd;
        HANDLE h;
        swprintf(path, MAX_PATH, L"%ls\\*.nrm", mods_dir);
        h = FindFirstFileW(path, &fd);
        while (h != INVALID_HANDLE_VALUE && mf && n_mf < 64) {
            size_t zn = 0;
            char* z;
            LocalMod* m = &mf[n_mf];
            swprintf(m->path, MAX_PATH, L"%ls\\%ls", mods_dir, fd.cFileName);
            WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, m->file, sizeof m->file, NULL, NULL);
            if ((z = read_whole(m->path, &zn))) {
                char* man = nrm_manifest((const uint8_t*)z, zn);
                if (man && json_str(man, "id", m->id, sizeof m->id)) {
                    json_str(man, "version", m->ver, sizeof m->ver);
                    m->ndll = json_object_keys(man, "native_libraries", m->dll, 4);
                    n_mf++;
                }
                free(man);
                free(z);
            }
            if (!FindNextFileW(h, &fd)) break;
        }
        if (h != INVALID_HANDLE_VALUE) FindClose(h);
        g_n_lm = n_mf;
    }
    // turned-on mods, in load order (mods.json: mod_order, then any turned-on one not in it)
    swprintf(path, MAX_PATH, L"%ls\\mods.json", g_data_dir);
    // The game writes mods.json on a thread of its own, at least 1 s after the last change, and always once after
    // the game starts (librecomp mods.cpp: mod config thread, set_latest_game_mode_id). A mod turned on in the Mods
    // menu just before Start is running but not in the file yet (2026-12-03 internet test: the host's Unlock All ran
    // while its game set said off, so the minigame unlocks differed). So: wait for a write after this DLL was loaded
    // (that is, after the game started), up to 4 s; if it already happened before, the file is up to date anyway.
    if (!g_gs_quick) {
        DWORD t0 = GetTickCount();
        WIN32_FILE_ATTRIBUTE_DATA fa;
        int fresh = 0;
        for (;;) {
            if (GetFileAttributesExW(path, GetFileExInfoStandard, &fa)) {
                ULONGLONG mt = ((ULONGLONG)fa.ftLastWriteTime.dwHighDateTime << 32) | fa.ftLastWriteTime.dwLowDateTime;
                if (mt >= g_attach_ft) {
                    fresh = 1;
                    break;
                }
            }
            if (GetTickCount() - t0 >= 4000) break;
            Sleep(50);
        }
        if (fresh) Sleep(100);  // let the write finish
        say("mods.json: %s after %u ms\n", fresh ? "the game saved its mod list" : "no new save from the game; using the file",
            (unsigned)(GetTickCount() - t0));
    }
    js = read_whole(path, NULL);
    n_en = js ? json_list(js, "enabled_mods", enabled, GS_MAX) : 0;
    n_ord = js ? json_list(js, "mod_order", order, 64) : 0;
    for (int pass = 0; pass < 2; pass++) {
        int count = pass == 0 ? n_ord : n_en;
        for (int k = 0; k < count; k++) {
            const char* id = pass == 0 ? order[k] : enabled[k];
            int on = 0, listed = 0;
            for (int e = 0; e < n_en; e++) on |= strcmp(enabled[e], id) == 0;
            for (int o = 0; o < n_ord; o++) listed |= strcmp(order[o], id) == 0;
            if (!on || (pass == 1 && listed)) continue;
            for (int i = 0; i < n_mf; i++) {
                if (strcmp(mf[i].id, id) != 0) continue;
                memset(code, 0, sizeof code);
                if (sha_begin(&s)) {
                    wchar_t p2[MAX_PATH];
                    sha_add_file(&s, mf[i].path);
                    for (int d = 0; d < mf[i].ndll; d++) {
                        swprintf(p2, MAX_PATH, L"%ls\\%hs.dll", mods_dir, mf[i].dll[d]);
                        sha_add(&s, "dll", 3);
                        sha_add_file(&s, p2);
                    }
                    swprintf(p2, MAX_PATH, L"%ls\\mod_config\\%hs.json", g_data_dir, id);
                    sha_add(&s, "cfg", 3);
                    sha_add_file(&s, p2);
                    sha_end(&s, code);
                }
                if (g_set.n >= GS_MAX - 5) {  // room for the 5 options
                    too_many = 1;
                } else if (g_gs_quick) {
                    gs_add(id, mf[i].ver, GS_MOD, code);
                } else {
                    wchar_t p2[MAX_PATH];
                    char nm[160];
                    gs_add(id, mf[i].ver, GS_MOD, code);
                    snprintf(nm, sizeof nm, "mods/%s", mf[i].file);  // its files, for a guest that lacks them
                    gf_add(id, nm, mf[i].path);
                    for (int d = 0; d < mf[i].ndll; d++) {
                        swprintf(p2, MAX_PATH, L"%ls\\%hs.dll", mods_dir, mf[i].dll[d]);
                        snprintf(nm, sizeof nm, "mods/%s.dll", mf[i].dll[d]);
                        gf_add(id, nm, p2);
                    }
                    swprintf(p2, MAX_PATH, L"%ls\\mod_config\\%hs.json", g_data_dir, id);
                    snprintf(nm, sizeof nm, "mod_config/%s.json", id);
                    gf_add(id, nm, p2);  // only if it exists
                }
                break;
            }
        }
    }
    free(js);
    // the game options that change play: (file, key, name, default)
    {
        const char* (*opts)[4] = GS_OPTS;
        char* files[2] = {NULL, NULL};
        static const char* fnames[2] = {"general", "graphics"};
        for (int f = 0; f < 2; f++) {
            swprintf(path, MAX_PATH, L"%ls\\%hs.json", g_data_dir, fnames[f]);
            files[f] = read_whole(path, NULL);
        }
        for (int k = 0; k < 5; k++) {
            char v[32];
            const char* jf = files[strcmp(opts[k][0], "graphics") == 0];
            if (!jf || !json_str(jf, opts[k][1], v, sizeof v) || !v[0])
                snprintf(v, sizeof v, "%s", opts[k][3]);  // not saved: the game's default
            memset(code, 0, sizeof code);
            if (sha_begin(&s)) {
                sha_add(&s, v, strlen(v));
                sha_end(&s, code);
            }
            gs_add(opts[k][2], v, GS_OPTION, code);
        }
        free(files[0]);
        free(files[1]);

    }
    // log it
    say("game set%s (%u items%s):\n", g_gs_quick ? " (checked again)" : "", g_set.n,
        too_many ? "; TOO MANY MODS, some left out" : "");
    for (uint32_t i = 0; i < g_set.n; i++) {
        char hx[17];
        hex8(g_set.it[i].code, hx);
        snprintf(line, sizeof line, "%s%s%s", g_set.it[i].id, g_set.it[i].ver[0] ? " " : "", g_set.it[i].ver);
        say("    %-40s %s\n", line, code_zero(g_set.it[i].code) ? "(not found)" : hx);
    }
    swprintf(path, MAX_PATH, L"%ls\\saves\\marioparty3.n64.us.1.0.bin", g_data_dir);
    memset(code, 0, sizeof code);
    if (sha_begin(&s)) {
        int have = sha_add_file(&s, path);
        sha_end(&s, code);
        if (!have) memset(code, 0, sizeof code);
    }
    {
        char hx[17];
        hex8(code, hx);
        say("    (save, not compared)                     %s\n", code_zero(code) ? "(none yet)" : hx);
    }
}

static const GsItem* gs_find(const GameSet* g, int kind, const char* id) {
    for (uint32_t i = 0; i < g->n && i < GS_MAX; i++) {
        if (g->it[i].kind == kind && (kind != GS_MOD && kind != GS_OPTION ? 1 : strcmp(g->it[i].id, id) == 0))
            return &g->it[i];
    }
    return NULL;
}

// What differs between the host's set and a guest's, in plain words, one line each. `you`: written for the guest
// ("You have ...") rather than the host ("Player N has ..."). Returns the count; lines[] gets up to max of them.
static int gs_diff(const GameSet* host, const GameSet* guest, int you, int player, char lines[][160], int max) {
    char has[24], lacks[32], poss[24];
    int n = 0, mods_differ = 0;
#define GS_LINE(...)                                                              \
    do {                                                                          \
        if (n < max) snprintf(lines[n], 160, __VA_ARGS__);                       \
        n++;                                                                      \
    } while (0)
    if (you) {
        strcpy(has, "You have");
        strcpy(lacks, "You don't have");
        strcpy(poss, "Your");
    } else {
        snprintf(has, sizeof has, "Player %d has", player);
        snprintf(lacks, sizeof lacks, "Player %d doesn't have", player);
        snprintf(poss, sizeof poss, "Player %d's", player);
    }
    {
        const GsItem *a = gs_find(host, GS_PROGRAM, ""), *b = gs_find(guest, GS_PROGRAM, "");
        if (!a || !b || memcmp(a->code, b->code, 16) != 0)
            GS_LINE("%s a different version of the game program (MarioParty3Recompiled.exe) from the host's", has);
        a = gs_find(host, GS_ROM, "");
        b = gs_find(guest, GS_ROM, "");
        if (!a || !b || memcmp(a->code, b->code, 16) != 0) GS_LINE("%s a different ROM file from the host's", has);
    }
    for (uint32_t i = 0; i < host->n && i < GS_MAX; i++) {
        const GsItem *a = &host->it[i], *b;
        if (a->kind != GS_MOD) continue;
        b = gs_find(guest, GS_MOD, a->id);
        if (!b) {
            GS_LINE("%s mod %s %s turned on (the host has it)", lacks, a->id, a->ver);
            mods_differ = 1;
        } else if (strcmp(a->ver, b->ver) != 0) {
            GS_LINE("%s mod %s %s; the host has %s", has, a->id, b->ver, a->ver);
            mods_differ = 1;
        } else if (memcmp(a->code, b->code, 16) != 0) {
            GS_LINE("%s copy of mod %s %s is different from the host's (its files or its options)", poss, a->id, a->ver);
            mods_differ = 1;
        }
    }
    for (uint32_t i = 0; i < guest->n && i < GS_MAX; i++) {
        const GsItem* b = &guest->it[i];
        if (b->kind == GS_MOD && !gs_find(host, GS_MOD, b->id)) {
            GS_LINE("%s mod %s %s turned on; the host doesn't", has, b->id, b->ver);
            mods_differ = 1;
        }
    }
    if (!mods_differ) {  // same mods: same order?
        uint32_t i = 0, j = 0;
        for (;;) {
            while (i < host->n && host->it[i].kind != GS_MOD) i++;
            while (j < guest->n && guest->it[j].kind != GS_MOD) j++;
            if (i >= host->n || j >= guest->n) break;
            if (strcmp(host->it[i].id, guest->it[j].id) != 0) {
                GS_LINE("%s the same mods as the host, but in a different order", has);
                break;
            }
            i++;
            j++;
        }
    }
    for (uint32_t i = 0; i < host->n && i < GS_MAX; i++) {
        const GsItem *a = &host->it[i], *b;
        if (a->kind != GS_OPTION) continue;
        b = gs_find(guest, GS_OPTION, a->id);
        if (!b || strcmp(a->ver, b->ver) != 0)
            GS_LINE("%s %s set to %s; the host has %s", has, a->id, b ? b->ver : "(nothing)", a->ver);
    }
#undef GS_LINE
    return n;
}

// Check again (Lobby v2 group 2): this PC's set made afresh from the files as they are now.
static void gs_recheck(void) {
    g_set_ready = 0;
    g_gs_quick = 1;
    gs_build();
    g_gs_quick = 0;
}

static int gs_same_code(const GameSet* a, const GameSet* b, int kind) {
    const GsItem *x = gs_find(a, kind, ""), *y = gs_find(b, kind, "");
    return x && y && memcmp(x->code, y->code, 16) == 0;
}

// Both have the same mods on (each with the same code)? 1 = same, in the same order; 2 = same, another order; 0 = no.
static int gs_mods_same(const GameSet* a, const GameSet* b) {
    uint32_t i = 0, j = 0;
    for (uint32_t k = 0; k < a->n; k++) {
        const GsItem* y = a->it[k].kind == GS_MOD ? gs_find(b, GS_MOD, a->it[k].id) : NULL;
        if (a->it[k].kind == GS_MOD && (!y || memcmp(y->code, a->it[k].code, 16) != 0)) return 0;
    }
    for (uint32_t k = 0; k < b->n; k++) {
        if (b->it[k].kind == GS_MOD && !gs_find(a, GS_MOD, b->it[k].id)) return 0;
    }
    for (;;) {
        while (i < a->n && a->it[i].kind != GS_MOD) i++;
        while (j < b->n && b->it[j].kind != GS_MOD) j++;
        if (i >= a->n || j >= b->n) return 1;
        if (strcmp(a->it[i].id, b->it[j].id) != 0) return 2;
        i++;
        j++;
    }
}

// The host's options that differ from mine, as lines for the launcher: "general.json board_movement Fast". Count.
static int gs_opt_lines(const GameSet* host, const GameSet* mine, char* out, size_t cap) {
    int n = 0;
    size_t k = 0;
    out[0] = 0;
    for (int o = 0; o < 5; o++) {
        const GsItem *a = gs_find(host, GS_OPTION, GS_OPTS[o][2]), *b = gs_find(mine, GS_OPTION, GS_OPTS[o][2]);
        if (!a || (b && strcmp(a->ver, b->ver) == 0)) continue;
        if (strchr(a->ver, ' ') || strchr(a->ver, '"') || strchr(a->ver, '\\')) continue;  // (never: the game's words)
        k += (size_t)snprintf(out + k, k < cap ? cap - k : 0, "%s.json %s %s\n", GS_OPTS[o][0], GS_OPTS[o][1], a->ver);
        n++;
    }
    if (k >= cap) out[cap - 1] = 0;
    return n;
}

// Same game program and ROM, same mods in the same order, different options: the launcher can fix it by itself.
static int gs_only_options_differ(const GameSet* host, const GameSet* mine) {
    char tmp[300];
    if (!gs_same_code(host, mine, GS_PROGRAM) || !gs_same_code(host, mine, GS_ROM)) return 0;
    if (gs_mods_same(host, mine) != 1) return 0;
    return gs_opt_lines(host, mine, tmp, sizeof tmp) > 0;
}

// ---- the game check table (Lobby v2 group 2) ----
typedef struct {
    uint8_t state;  // RC_*
    char text[20];  // UTF-8
} GcCell;
typedef struct {
    char name[40];
    GcCell c[MAX_SEATS];
} GcRow;
typedef struct {
    uint32_t n;
    GcRow r[ROOM_CHECK_ROWS];
} GcTable;

static GcRow* gc_row(GcTable* t, const char* fmt, const char* a) {
    GcRow* r;
    if (t->n >= ROOM_CHECK_ROWS) return NULL;
    r = &t->r[t->n++];
    memset(r, 0, sizeof *r);
    snprintf(r->name, sizeof r->name, fmt, a);
    return r;
}
static void gc_cell(GcRow* r, int s, int state, const char* text) {
    if (!r) return;
    r->c[s].state = (uint8_t)state;
    snprintf(r->c[s].text, sizeof r->c[s].text, "%s", text);
}

// sets[0] = the host's; sets[s] = seat s's (NULL: not here yet). present[s]: in the room. checking[s]: being checked
// again. save_ok[s]: has the host's save.
static void gs_table(GcTable* t, const GameSet* const sets[MAX_SEATS], const int present[MAX_SEATS],
                     const int checking[MAX_SEATS], const int save_ok[MAX_SEATS]) {
    const GameSet* h = sets[0];
    GcRow* r;
    memset(t, 0, sizeof *t);
    if (!h) return;
#define GC_EACH(body)                                                                                                 \
    for (int s = 1; s < MAX_SEATS; s++) {                                                                             \
        const GameSet* g = sets[s];                                                                                   \
        if (!present[s]) continue;                                                                                    \
        if (!g || checking[s]) {                                                                                      \
            gc_cell(r, s, CK_WAIT, "Checking");                                                                       \
            continue;                                                                                                 \
        }                                                                                                             \
        body                                                                                                          \
    }
    r = gc_row(t, "%s", "Game program");
    gc_cell(r, 0, CK_INFO, "Host's");
    GC_EACH(gc_cell(r, s, gs_same_code(h, g, GS_PROGRAM) ? CK_OK : CK_DIFF,
                    gs_same_code(h, g, GS_PROGRAM) ? "Same" : "Different");)
    r = gc_row(t, "%s", "ROM");
    gc_cell(r, 0, CK_INFO, "Host's");
    GC_EACH(gc_cell(r, s, gs_same_code(h, g, GS_ROM) ? CK_OK : CK_DIFF, gs_same_code(h, g, GS_ROM) ? "Same" : "Different");)
    for (uint32_t i = 0; i < h->n; i++) {  // the host's mods
        const GsItem* a = &h->it[i];
        if (a->kind != GS_MOD) continue;
        r = gc_row(t, "Mod: %s", a->id);
        gc_cell(r, 0, CK_INFO, a->ver[0] ? a->ver : "On");
        GC_EACH({
            const GsItem* b = gs_find(g, GS_MOD, a->id);
            if (!b) gc_cell(r, s, CK_DIFF, "Off");
            else if (strcmp(a->ver, b->ver) != 0) gc_cell(r, s, CK_DIFF, b->ver[0] ? b->ver : "Other version");
            else if (memcmp(a->code, b->code, 16) != 0) gc_cell(r, s, CK_DIFF, "Changed");
            else gc_cell(r, s, CK_OK, b->ver[0] ? b->ver : "Same");
        })
    }
    for (int s0 = 1; s0 < MAX_SEATS; s0++) {  // mods only a player has on
        const GameSet* g0 = sets[s0];
        if (!present[s0] || !g0) continue;
        for (uint32_t i = 0; i < g0->n; i++) {
            const GsItem* b0 = &g0->it[i];
            int seen = 0;
            if (b0->kind != GS_MOD || gs_find(h, GS_MOD, b0->id)) continue;
            for (uint32_t k = 0; k < t->n; k++) {
                char nm[40];
                snprintf(nm, sizeof nm, "Mod: %s", b0->id);
                seen |= strcmp(t->r[k].name, nm) == 0;
            }
            if (seen) continue;
            r = gc_row(t, "Mod: %s", b0->id);
            gc_cell(r, 0, CK_INFO, "Off");
            GC_EACH(gc_cell(r, s, gs_find(g, GS_MOD, b0->id) ? CK_DIFF : CK_OK, gs_find(g, GS_MOD, b0->id) ? "On" : "Off");)
        }
    }
    {  // the same mods in another order: a row only then
        int any = 0;
        for (int s = 1; s < MAX_SEATS; s++) any |= present[s] && sets[s] && !checking[s] && gs_mods_same(h, sets[s]) == 2;
        if (any) {
            r = gc_row(t, "%s", "Mod order");
            gc_cell(r, 0, CK_INFO, "Host's");
            GC_EACH(gc_cell(r, s, gs_mods_same(h, g) == 2 ? CK_DIFF : CK_OK, gs_mods_same(h, g) == 2 ? "Different" : "Same");)
        }
    }
    for (int o = 0; o < 5; o++) {  // the options
        const GsItem* a = gs_find(h, GS_OPTION, GS_OPTS[o][2]);
        if (!a) continue;
        r = gc_row(t, "%s", GS_OPTS[o][2]);
        gc_cell(r, 0, CK_INFO, a->ver);
        GC_EACH({
            const GsItem* b = gs_find(g, GS_OPTION, GS_OPTS[o][2]);
            gc_cell(r, s, b && strcmp(a->ver, b->ver) == 0 ? CK_OK : CK_DIFF, b ? b->ver : "(none)");
        })
    }
    r = gc_row(t, "%s", "Save (the host's, for everyone)");
    gc_cell(r, 0, CK_INFO, "Sent");
    for (int s = 1; s < MAX_SEATS; s++) {
        if (present[s]) gc_cell(r, s, save_ok[s] ? CK_OK : CK_WAIT, save_ok[s] ? "Got it" : "Not yet");
    }
#undef GC_EACH
}
