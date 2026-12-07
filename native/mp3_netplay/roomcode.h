// Room codes (netplay UI milestone step 2): 12 characters in 3 groups of 4, e.g. K7PM-4XQ2-HT9C. Shared by the
// netplay DLL (punch.c) and the launcher (launcher.c), which checks a pasted code before starting the game.
//
// A code holds 56 random bits (the room's secret: the mailbox name, its key and the match key all come from it) and a
// 4-bit check, so most typos are caught at once. The letters leave out 0, O, 1 and I (easy to mix up when read aloud
// or in some fonts). 56 random bits can't be guessed: every guess is a request to the mailbox server.
// The older 20-character codes (launcher 0.3.0 / 0.4.0) are recognised only to say "another version".
#pragma once
#include <stdint.h>
#include <string.h>

#define RC_SECRET 7
#define RC_CHARS 12
static const char RC_ALPHA[] = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ";

static uint32_t rc_check(const uint8_t* secret) {  // 4 bits
    uint32_t h = 2166136261u;
    for (int i = 0; i < RC_SECRET; i++) h = (h ^ secret[i]) * 16777619u;
    h ^= h >> 16;
    h ^= h >> 8;
    return (h ^ (h >> 4)) & 15;
}

static void rc_make(const uint8_t* secret, char* out) {  // out: at least 15 bytes ("XXXX-XXXX-XXXX")
    uint64_t v = 0;
    int k = 0;
    for (int i = 0; i < RC_SECRET; i++) v = v << 8 | secret[i];
    v = v << 4 | rc_check(secret);
    for (int c = 0; c < RC_CHARS; c++) {
        if (c && c % 4 == 0) out[k++] = '-';
        out[k++] = RC_ALPHA[(v >> (5 * (RC_CHARS - 1 - c))) & 31];
    }
    out[k] = 0;
}

// What a typed or pasted code is:
#define RC_OK 1        // a room code (secret filled in)
#define RC_NOT 0       // not a room code (wrong length, other characters)
#define RC_TYPO -1     // 12 characters, but one is wrong (the check doesn't match, or 0/O/1/I)
#define RC_OLD -2      // a 20-character code from launcher 0.3.0 / 0.4.0
static int rc_read(const char* s, uint8_t* secret) {
    char c[64];
    int n = 0, odd = 0;
    uint64_t v = 0;
    for (; *s; s++) {
        int ch = (unsigned char)*s;
        if (ch == '-' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '"' || ch == '\'') continue;
        if (ch >= 'a' && ch <= 'z') ch -= 32;
        if (!((ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z'))) return RC_NOT;
        if (n >= (int)sizeof c - 1) return RC_NOT;
        c[n++] = (char)ch;
    }
    if (n == 20) {  // the old codes: Crockford base 32 (has 0 and 1; no I, L, O, U)
        for (int i = 0; i < n; i++) odd |= c[i] == 'I' || c[i] == 'L' || c[i] == 'O' || c[i] == 'U';
        return odd ? RC_NOT : RC_OLD;
    }
    if (n != RC_CHARS) return RC_NOT;
    for (int i = 0; i < n; i++) {
        const char* p = strchr(RC_ALPHA, c[i]);
        if (!p) return RC_TYPO;
        v = v << 5 | (uint64_t)(p - RC_ALPHA);
    }
    for (int i = RC_SECRET - 1; i >= 0; i--) secret[i] = (uint8_t)(v >> (4 + 8 * (RC_SECRET - 1 - i)));
    return rc_check(secret) == (v & 15) ? RC_OK : RC_TYPO;
}
