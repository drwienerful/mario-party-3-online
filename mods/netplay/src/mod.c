// Netplay (Phase 1): the game-side half. See docs/netplay-design.md.
//
// - Once per game frame (FlushController's start: the main loop, func_800354A0_main, calls it right before each
//   frame runs) the DLL records a fingerprint of game memory for the desync checker, and agrees with the other PCs
//   on facts that come from real time (for now: is the sound still playing?).
// - Five screens carry a private copy of one random-number helper that seeds itself from the CPU clock (osGetCount)
//   when called with 0, so two PCs would get different numbers. Here they take the game-frame count instead, which
//   is the same on every PC in lockstep. Everything else in them is the game's (worked out from the code:
//   Park-Miller "minimal standard", 16807 * (seed mod 127773) - 2836 * (seed / 127773)).

#include "modding.h"

typedef unsigned char u8;
typedef unsigned int u32;
typedef int s32;

RECOMP_IMPORT(".", u32 NetDigestFrame(u32 local_flags));  // returns the flags agreed by all PCs
#define NP_FLAG_SOUND_BUSY 1

extern u8 rand8(void);

static u32 sFrame;  // game frames since boot (FlushController calls)
static u32 sAgreed; // this frame's agreed flags

static u32 sound_busy_here(void);

static u32 song_flags_here(void);

RECOMP_HOOK("FlushController") void netplay_on_flush(void) {
    sAgreed = NetDigestFrame((sound_busy_here() ? NP_FLAG_SOUND_BUSY : 0) | song_flags_here());
    sFrame++;
}

static u32 det_random(u32 seed) {
    u32 hi, lo;
    if (seed == 0) {
        u32 r = rand8() & 0xFF;
        seed = r ^ (sFrame * 0x9E3779B9u) ^ 0xD826BC89u;  // was r ^ osGetCount() ^ 0xD826BC89
    }
    hi = seed / 127773u;
    lo = seed - hi * 127773u;
    return lo * 16807u - hi * 2836u;
}

// ---- Screen changes wait for the sound to stop ----
// omMain (the only caller) asks func_80000DF0_main once a frame during a screen change and waits while it returns 1:
// 1 while a sound player is still busy (its byte at +0x19, or the other one's word at +0x18), else it shuts both down
// and returns 0. Sound runs on its own thread in real time, so how many frames that wait takes differs between runs
// and PCs (2026-11-30: 11 vs 16 frames entering the board; a paired test split at frame 1430 on it), and everything
// after shifts. Here "busy" is this PC's answer sampled at the frame's start and OR'd with every other PC's by the
// DLL: all PCs wait until the sound is done on all of them. The rest is the game's code, from its disassembly.
typedef struct { u8 pad[0x19]; signed char busy; } SndA;     // func_800025B4_main's (a 3-instruction getter)
typedef struct { u8 pad[0x18]; s32 busy; } SndB;             // func_8000704C_main's (same)
extern SndA* func_800025B4_main(void);
extern SndB* func_8000704C_main(void);
extern void func_80006FC4_main(void);
extern void func_80002528_main(void);
extern s32 func_80000E9C_main(void);
extern void func_8000870C_main(s32);
extern void func_800025C0_main(void);
extern void func_80007058_main(void);

static u32 sound_busy_here(void) {
    SndA* a = func_800025B4_main();
    SndB* b = func_8000704C_main();
    return (a != 0 && a->busy != 0) || (b != 0 && b->busy != 0);
}

RECOMP_PATCH s32 func_80000DF0_main(void) {
    SndA* a;
    SndB* b;
    if (sAgreed & NP_FLAG_SOUND_BUSY) {
        return 1;
    }
    a = func_800025B4_main();
    b = func_8000704C_main();
    if (b != 0) {
        func_80006FC4_main();
    }
    if (a != 0) {
        func_80002528_main();
    }
    func_8000870C_main(func_80000E9C_main());
    if (a != 0) {
        func_800025C0_main();
    }
    if (b != 0) {
        func_80007058_main();
    }
    return 0;
}

// ---- Song players: "has this song stopped?" ----
// func_800034D8_main(h) returns song player h's state word (0 = stopped, 4 = paused, ...), which the sound thread
// updates in real time. omMain's per-frame func_8004AE28_main marks the music stopped (D_800A1906_main bit 0, which
// minigames read) when it reads 0, so two PCs could see the song end a frame apart (paired test, frame 3468).
// Here each PC reports at the frame's start which of players 0-3 are not stopped (bits 1-4); a player counts as
// stopped only once it is stopped on every PC. A song started during this frame (func_8000332C_main, which every
// start goes through) counts as playing until the next frame. Otherwise the local state is returned as before.
#define NP_SONG_PLAYERS 4
#define NP_FLAG_SONG(h) (2u << (h))
static u32 sSongStartFrame = 0xFFFFFFFFu;

static u32 song_state_here(s32 h) {
    u8* a = (u8*)func_800025B4_main();
    if (a == 0) {
        return 0;
    }
    return *(u32*)(*(u8**)a + h * 0x34 + 0x20);
}

static u32 song_flags_here(void) {
    u32 f = 0;
    s32 h;
    for (h = 0; h < NP_SONG_PLAYERS; h++) {
        if (song_state_here(h) != 0) {
            f |= NP_FLAG_SONG(h);
        }
    }
    return f;
}

RECOMP_HOOK("func_8000332C_main") void netplay_on_song_start(void) {
    sSongStartFrame = sFrame;
}

RECOMP_PATCH u32 func_800034D8_main(s32 h) {
    u32 local = song_state_here(h);
    if (h < 0 || h >= NP_SONG_PLAYERS) {
        return local;
    }
    if (sSongStartFrame == sFrame || (sAgreed & NP_FLAG_SONG(h))) {
        return local != 0 ? local : 1;  // still going on some PC (or just started): not stopped here either
    }
    return 0;  // stopped on every PC
}

// ---- Cursor blip ----
// Three copies of one tiny function (main board, Koopa's, one menu) play cursor sound 0x104 unless they played it in
// the last 4 screen refreshes, keeping the refresh counter D_800D2094_main (real time) in their own word. Two PCs
// could then disagree on playing it (seen at frame 3077 of a paired test). Here the clock is game frames x 2
// (a game frame is 2 refreshes), the same on every PC; the rest is the game's code, from its disassembly.
extern s32 HuAudFXPlay(s32 id);

static void cursor_blip(volatile u32* last) {
    u32 now = sFrame * 2;
    if (now < *last + 4) {
        return;
    }
    HuAudFXPlay(0x104);
    *last = now;
}

RECOMP_PATCH void MBMgCallCursorFXPlay_000F2910(void) { cursor_blip((volatile u32*)0x80100EE8); }  // D_80100EE8_shared_board
RECOMP_PATCH void func_800DD9A0_name_81(void) { cursor_blip((volatile u32*)0x80100F38); }
RECOMP_PATCH void func_80105A8C_koopa(void) { cursor_blip((volatile u32*)0x80109414); }

RECOMP_PATCH u32 func_800E5D40_minigame(u32 seed) { return det_random(seed); }
RECOMP_PATCH u32 func_8010610C_msetup(u32 seed) { return det_random(seed); }
RECOMP_PATCH u32 func_80111B34_opening(u32 seed) { return det_random(seed); }
RECOMP_PATCH u32 func_80105F48_staff(u32 seed) { return det_random(seed); }
RECOMP_PATCH u32 func_80105F7C_storyresult(u32 seed) { return det_random(seed); }
