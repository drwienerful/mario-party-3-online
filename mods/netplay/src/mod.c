// Netplay (Phase 1): the game-side half. See docs/netplay-design.md.
//
// - Once per game frame (FlushController's start: the main loop, func_800354A0_main, calls it right before each
//   frame runs) the DLL records a fingerprint of game memory for the desync checker.
// - Five screens carry a private copy of one random-number helper that seeds itself from the CPU clock (osGetCount)
//   when called with 0, so two PCs would get different numbers. Here they take the game-frame count instead, which
//   is the same on every PC in lockstep. Everything else in them is the game's (worked out from the code:
//   Park-Miller "minimal standard", 16807 * (seed mod 127773) - 2836 * (seed / 127773)).

#include "modding.h"

typedef unsigned char u8;
typedef unsigned int u32;
typedef int s32;

RECOMP_IMPORT(".", void NetDigestFrame(void));

extern u8 rand8(void);

static u32 sFrame;  // game frames since boot (FlushController calls)

RECOMP_HOOK("FlushController") void netplay_on_flush(void) {
    NetDigestFrame();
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
// and returns 0. Sound runs on its own thread in real time, so the number of frames that wait takes differs between
// runs and PCs (baseline 2026-11-30: 11 vs 16 frames entering the board), and everything after shifts.
// Here the game always waits at least NP_SOUND_WAIT frames, then as before until the sound is idle. With that, the
// wait is the same everywhere unless a sound outlasts it. (In netplay the "still busy" answer will come from all PCs
// together, through the DLL.) The rest is the game's code, worked out from its disassembly.
#define NP_SOUND_WAIT 30  // frames (1 second)

typedef struct { u8 pad[0x19]; signed char busy; } SndA;     // func_800025B4_main's
typedef struct { u8 pad[0x18]; s32 busy; } SndB;             // func_8000704C_main's
extern SndA* func_800025B4_main(void);
extern SndB* func_8000704C_main(void);
extern void func_80006FC4_main(void);
extern void func_80002528_main(void);
extern s32 func_80000E9C_main(void);
extern void func_8000870C_main(s32);
extern void func_800025C0_main(void);
extern void func_80007058_main(void);

static u32 sWaitStart, sWaitLast = 0xFFFFFFFFu;

RECOMP_PATCH s32 func_80000DF0_main(void) {
    SndA* a;
    SndB* b;
    if (sWaitLast + 1 != sFrame && sWaitLast != sFrame) {
        sWaitStart = sFrame;  // a new wait
    }
    sWaitLast = sFrame;
    if (sFrame - sWaitStart < NP_SOUND_WAIT) {
        return 1;
    }
    a = func_800025B4_main();
    if (a != 0 && a->busy != 0) {
        return 1;
    }
    b = func_8000704C_main();
    if (b != 0) {
        if (b->busy != 0) {
            return 1;
        }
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

RECOMP_PATCH u32 func_800E5D40_minigame(u32 seed) { return det_random(seed); }
RECOMP_PATCH u32 func_8010610C_msetup(u32 seed) { return det_random(seed); }
RECOMP_PATCH u32 func_80111B34_opening(u32 seed) { return det_random(seed); }
RECOMP_PATCH u32 func_80105F48_staff(u32 seed) { return det_random(seed); }
RECOMP_PATCH u32 func_80105F7C_storyresult(u32 seed) { return det_random(seed); }
