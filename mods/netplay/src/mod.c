// Netplay (Phase 1): the game-side half. See docs/netplay-design.md.
//
// - Once per game frame (FlushController: the main loop, func_800354A0_main, calls it right before each frame runs)
//   the DLL records a fingerprint of game memory for the desync checker, and agrees with the other PCs on the
//   controllers and on facts that come from real time (is the sound still playing? has the song stopped?).
// - Five screens carry a private copy of one random-number helper that seeds itself from the CPU clock (osGetCount)
//   when called with 0, so two PCs would get different numbers. Here they take the game-frame count instead, which
//   is the same on every PC in lockstep. Everything else in them is the game's (worked out from the code:
//   Park-Miller "minimal standard", 16807 * (seed mod 127773) - 2836 * (seed / 127773)).

#include "modding.h"

typedef unsigned char u8;
typedef signed char s8;
typedef short s16;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int s32;

// Controller readings passed to and from the DLL. Each reading is one u32: button << 16 | (u8)stick_x << 8 |
// (u8)stick_y; err = the read's error byte (8 = no controller). 2 readings a frame per port, like the real game.
#define NP_READS 2
typedef struct {
    u32 read[4][NP_READS];
    u32 err[4];
} NetPads;

// a0 = this PC's flags, a1 = this PC's controllers (NetPads*), a2 = where to write the agreed controllers,
// a3 = noise mask: which conditional ranges of noise.txt ("when=N") apply this frame (testing only; see noise_mask).
// Returns the flags agreed by all PCs.
RECOMP_IMPORT(".", u32 NetDigestFrame(u32 local_flags, NetPads* local_pads, NetPads* agreed_pads, u32 noise_mask));
// Input delay D (frames): what this PC reports at frame N is used by every PC at frame N + D. 0 = no delay.
RECOMP_IMPORT(".", u32 NetGetDelay(void));
RECOMP_IMPORT(".", u32 NetAgreedFrom(void));
// The desync checker's dynamic noise for this frame: count (address, length) pairs (see pic_dyn_noise).
RECOMP_IMPORT(".", void NetSetDynNoise(u32* list, u32 count));
// Debug trace (MP3NET_DEBUG=1 in the DLL; otherwise it does nothing): one line "tag a b c" per call.
RECOMP_IMPORT(".", void NetDebug(u32 tag, u32 a, u32 b, u32 c));
// For the on-screen note: input delay | ping ms << 8 | mode << 24 (0 none, 1 host, 2 guest) | picked from ping << 26.
RECOMP_IMPORT(".", u32 NetGetInfo(void));
// Network play: is this frame's agreed packet still on its way? 0 = no. Else 1 | seats waited for << 8 | seconds
// << 16; bit 1 = the match ended (seat + 1 that left in bits 4-6). NetResume waits up to 100 ms more for it.
RECOMP_IMPORT(".", u32 NetPending(void));
RECOMP_IMPORT(".", u32 NetResume(NetPads* agreed_pads));
// Everyone plays on the host's save (Phase 3 step 2). The game first reads its save at frame 3 (_InitEeprom), after
// the connection is made at frame 0; when the DLL has the host's save (a guest), FlushController switches the game
// to it (saves\mp3_netplay\online.bin) right after frame 0. The game's first read and its writes are logged.
RECOMP_IMPORT(".", void NetSaveEvent(u32 kind));
RECOMP_IMPORT(".", u32 NetSaveSwitch(void));
RECOMP_IMPORT("*", void recomp_change_save_file(const char* name));
RECOMP_HOOK("_InitEeprom") void netplay_save_ev0(void) { NetSaveEvent(0); }
RECOMP_HOOK("WriteEeprom") void netplay_save_ev4(void) { NetSaveEvent(4); }
// A board / duel game saving its turn (Lobby v2 group 7b: restart from the last turn needs one)
RECOMP_HOOK("WriteEepromBox") void netplay_save_ev5(s8 file) { (void)file; NetSaveEvent(5); }
static int sSaveAsked;
static void note_frame(void);
static void note_status(u32 st);
static u32 pic_dyn_noise(u32* list);
static u32 gfx_dyn_noise(u32* list);
#define NP_SPRITE_RANGES 1024
static u32 sDyn[2 * (36 * 2 + 1) * 2 + 6 * 2 + NP_SPRITE_RANGES * 2];
#define NP_FLAG_SOUND_BUSY 1

extern u8 rand8(void);

static u32 sFrame;  // game frames since boot (FlushController calls)
static u32 sAgreed; // this frame's agreed flags
// The frame whose reports this frame's agreed flags carry (NetAgreedFrom, every frame; NP_NEVER = none yet). With a
// fixed input delay D it was sFrame - D; the buffer can change during a match (Lobby v2 group 3), so the DLL says.
static u32 sFrom = 0xFFFFFFFFu;

static u32 sound_busy_here(void);
static u32 song_flags_here(void);
static u32 voice_flags_here(void);
static u32 noise_mask(void);
static u32 pic_flags_here(void);
static void pic_take_agreed(void);

// ---- Controllers ----
// The controller thread puts one reading of all 4 ports (OSContPad x 4) into the ring D_800ABE40_main[8][4] every
// screen refresh (decomp src/pad.c _ReadController). Each game frame FlushController (asm only; worked out from its
// code below) runs UpdateController once per waiting reading - usually 2, but it varies with timing - and folds them
// together: "just pressed" bits (D_800D5558) and auto-repeat presses (D_800D1244) OR'd, stick values added up
// (D_800D056A / D_800D1382), each reading's stick in an 8-slot history (D_800CE2D0 / D_800D5418), the count in
// D_800D5542. UpdateController does the rest (raw buttons, connected flag, dead zone, auto-repeat timers).
// Netplay: take this PC's new readings out of the ring, agree on them with the other PCs through the DLL, put back
// exactly NP_READS agreed readings, and let the game's own UpdateController and folding run on them. The game then
// sees the same controllers on every PC, every frame.
typedef struct {
    u16 button;
    s8 stick_x;
    s8 stick_y;
    u8 errno;
} OSContPad;

extern OSContPad D_800ABE40_main[8 * 4];  // the ring: 8 readings x 4 ports
extern s16 D_800ABF80_main;               // readings waiting
extern s16 D_800ABF82_main;               // slot to read next
extern u8 D_800ABFA0_main[];              // OSMesgQueue used as the ring's lock
extern u16 D_800D5558_main[4];
extern u16 D_800D1244_main[4];
extern s16 D_800D056A_main[4];
extern s16 D_800D1382_main[4];
extern s8 D_800CBB6E_main[4];
extern s8 D_800D20A1_main[4];
extern u8 D_800CE2D0_main[4 * 8];
extern u8 D_800D5418_main[4 * 8];
extern s16 D_800D5542_main;
extern s16 UpdateController(void);
extern s32 osRecvMesg(void* mq, void* msg, s32 flag);
extern s32 osSendMesg(void* mq, void* msg, s32 flag);

static NetPads sLocal, sAgreedPads;
static u32 sLastRead[4];  // this PC's latest reading per port (used again when none came in this frame)
static u32 sLastErr[4] = {8, 8, 8, 8};

static u32 pack(const OSContPad* p) {
    return ((u32)p->button << 16) | ((u32)(u8)p->stick_x << 8) | (u8)p->stick_y;
}

// Takes this PC's waiting readings out of the ring into sLocal: the last NP_READS of them (repeating the last one,
// or last frame's, when fewer came in). Buttons from older readings are OR'd into the first, so a quick tap isn't lost.
static void take_local_readings(void) {
    s32 n, k, p, start;
    u32 got[8][4];
    osRecvMesg(D_800ABFA0_main, 0, 1);
    n = D_800ABF80_main;
    if (n > 8) {
        n = 8;
    }
    for (k = 0; k < n; k++) {
        OSContPad* pads = &D_800ABE40_main[((D_800ABF82_main + k) & 7) * 4];
        for (p = 0; p < 4; p++) {
            got[k][p] = pack(&pads[p]);
            if (k == n - 1) {
                sLastErr[p] = pads[p].errno;
            }
        }
    }
    D_800ABF82_main = (D_800ABF82_main + n) & 7;
    D_800ABF80_main = 0;
    osSendMesg(D_800ABFA0_main, 0, 1);

    start = n - NP_READS;
    for (p = 0; p < 4; p++) {
        for (k = 0; k < NP_READS; k++) {
            s32 i = start + k;
            if (i >= 0) {
                sLastRead[p] = got[i][p];
            }
            sLocal.read[p][k] = sLastRead[p];
        }
        for (k = 0; k < start; k++) {
            sLocal.read[p][0] |= got[k][p] & 0xFFFF0000u;
        }
        sLocal.err[p] = sLastErr[p];
    }
}

// Puts the agreed readings in front of whatever is waiting in the ring, so the next UpdateController calls take them.
static void put_agreed_readings(void) {
    s32 k, p, slot;
    osRecvMesg(D_800ABFA0_main, 0, 1);
    if (D_800ABF80_main > 8 - NP_READS) {
        // Too many new readings came in while waiting for the other PCs: drop the oldest (they are only this PC's).
        s32 drop = D_800ABF80_main - (8 - NP_READS);
        D_800ABF82_main = (D_800ABF82_main + drop) & 7;
        D_800ABF80_main -= drop;
    }
    slot = (D_800ABF82_main - NP_READS) & 7;
    D_800ABF82_main = slot;
    D_800ABF80_main += NP_READS;
    for (k = 0; k < NP_READS; k++) {
        OSContPad* pads = &D_800ABE40_main[((slot + k) & 7) * 4];
        for (p = 0; p < 4; p++) {
            u32 r = sAgreedPads.read[p][k];
            pads[p].button = (u16)(r >> 16);
            pads[p].stick_x = (s8)(r >> 8);
            pads[p].stick_y = (s8)r;
            pads[p].errno = (u8)sAgreedPads.err[p];
        }
    }
    osSendMesg(D_800ABFA0_main, 0, 1);
}

RECOMP_PATCH s16 FlushController(void) {
    s16 n = 0;
    s32 p;
    u16 pressed[4], repeat[4];

    take_local_readings();
    {
        u32 n = pic_dyn_noise(sDyn);
        n += gfx_dyn_noise(sDyn + n * 2);
        NetSetDynNoise(sDyn, n);
    }
    sAgreed = NetDigestFrame((sound_busy_here() ? NP_FLAG_SOUND_BUSY : 0) | song_flags_here() | voice_flags_here() |
                             pic_flags_here(),
                           &sLocal, &sAgreedPads, noise_mask());
    // A slow or gone player: wait here a tenth of a second at a time, saying on screen whom for.
    // (The game window doesn't redraw while the game is held here, so the DLL says whom we wait for in a little
    // window of its own; the note below only takes "the match ended".)
    while (NetPending() & 1) {
        sAgreed = NetResume(&sAgreedPads);
    }
    if (!sSaveAsked) {  // first frame, connected: a guest switches to the host's save before the game reads one
        sSaveAsked = 1;
        if (NetSaveSwitch()) recomp_change_save_file("online");
    }
    note_status(NetPending());
    sFrom = NetAgreedFrom();
    note_frame();
    pic_take_agreed();
    sFrame++;
    put_agreed_readings();

    // The game's FlushController from here, except that it stops after NP_READS readings (any newer ones wait in
    // the ring for the next frame, where they become this PC's readings).
    if (UpdateController() > 0) {
        for (p = 0; p < 4; p++) {
            pressed[p] = D_800D5558_main[p];
            repeat[p] = D_800D1244_main[p];
            D_800D056A_main[p] = D_800CBB6E_main[p];
            D_800D1382_main[p] = D_800D20A1_main[p];
            D_800CE2D0_main[p * 8 + n] = (u8)D_800CBB6E_main[p];
            D_800D5418_main[p * 8 + n] = (u8)D_800D20A1_main[p];
        }
        n++;
        while (n < NP_READS && UpdateController() != 0) {
            for (p = 0; p < 4; p++) {
                pressed[p] |= D_800D5558_main[p];
                repeat[p] |= D_800D1244_main[p];
                D_800D056A_main[p] += D_800CBB6E_main[p];
                D_800D1382_main[p] += D_800D20A1_main[p];
                D_800CE2D0_main[p * 8 + n] = (u8)D_800CBB6E_main[p];
                D_800D5418_main[p * 8 + n] = (u8)D_800D20A1_main[p];
            }
            n++;
        }
        for (p = 0; p < 4; p++) {
            D_800D5558_main[p] = pressed[p];
            D_800D1244_main[p] = repeat[p];
        }
    }
    D_800D5542_main = n;
    return n;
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
    // A start shows in the flags sampled at the next frame's start (reported at DLL frame sSongStartFrame: the game's
    // frame count runs one ahead of the DLL's). Until the agreed flags come from there, it's still starting.
    if ((sSongStartFrame != 0xFFFFFFFFu && (sFrom == 0xFFFFFFFFu || sFrom < sSongStartFrame)) || (sAgreed & NP_FLAG_SONG(h))) {
        return local != 0 ? local : 1;  // still going on some PC (or just started): not stopped here either
    }
    return 0;  // stopped on every PC
}

// ---- Process stacks ----
// Each game process (decomp process.c) has its own stack, a block in its own small heap; Process+0x18 = that heap,
// +0x28 = base_sp (the stack's top - 8). The part below the live stack holds whatever deeper calls left there, and
// that depends on timing (osRecvMesg returns at once or waits, which leaves different words behind: a paired test
// differed at frame 1067 in the setup screen's process stack, in dmaRead's request). Nothing reads it before writing
// it, but it differs between PCs and so hides real differences. So whenever a process asks which process it is
// (HuPrcCurrentGet: HuPrcSleep and HuPrcChildWait ask first thing, right before it sleeps until the next frame), its
// stack below the current stack pointer is set to 0, the same on every PC. (Hooking HuPrcSleep itself crashes the
// game at boot: the recomp replaces it.)
typedef struct {
    u8 pad[0x18];
    u8* heap;
    u8 pad2[0x0C];
    u8* base_sp;
} ProcessHead;
extern ProcessHead* current_process;

RECOMP_HOOK("HuPrcCurrentGet") void netplay_wipe_dead_stack(void) {
    u8* sp;
    ProcessHead* p = current_process;
    u8* blk;
    s32 k;
    __asm__ volatile("move %0, $sp" : "=r"(sp));  // everything below this is unused right now
    if (p == 0 || p->heap == 0) {
        return;
    }
    // Find the heap block holding base_sp: node = { u32 size (with this 16-byte header), ..., next at +0x0C }.
    blk = p->heap;
    for (k = 0; k < 8 && blk != 0; k++) {
        u32 size = *(u32*)blk;
        if (p->base_sp >= blk + 16 && p->base_sp < blk + size) {
            u32* w = (u32*)(blk + 16);
            if (sp > (u8*)w && sp <= p->base_sp) {  // only when running on this process's own stack
                while ((u8*)w < sp) {
                    *w++ = 0;
                }
            }
            return;
        }
        blk = *(u8**)(blk + 0x0C);
        if (blk == p->heap) {
            break;
        }
    }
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

// ---- Sound-effect voices ----
// Starting a sound effect (func_80007080_main, through func_80007064_main or func_8004AC5C_main) returns the number
// of the voice it got, and the game keeps that number to change or stop the sound later. Which voice is free
// depends on which sounds already finished in real time, so two PCs could get different numbers (paired test,
// frame 4328: -1 vs 8 in Fridged Bridges). The game also indexes its own tables by that number (volume
// D_800CE218_main, fades in *D_800D6A40_main+0x5c, which func_8004D094_main updates every frame after asking
// func_800078F8_main whether the voice is still playing).
// Here the game gets a stand-in number instead, 0..D_800A1910_main-1 (14 voices), chosen the same way on every PC:
// the lowest one not in use, where "in use" = still playing on some PC (bits 5+ of the agreed flags, sampled at
// each frame's start like the song players) or started this or last frame. The real voice is remembered with it,
// and the functions that take a voice number (all asm; rewritten from their disassembly) translate it back. A
// stand-in whose real sound already ended (or never got a voice on this PC) is skipped. -1 still means "all".
// Mod memory sits at 0x81000000+, outside the compared game memory, so the per-PC real numbers don't count.
#define NP_VOICES 24  // flag bits 5..28 (29-31: picture loader)
#define NP_FLAG_VOICE(v) (1u << (5 + (v)))
#define NP_NEVER 0xFFFFFFFFu
extern s16 D_800A1910_main;
extern s32 func_80007080_main(s32 id, void* opts);
extern s32 func_8000793C_main(s32 id);
extern void func_80006CD4_main(s32 voice, s32 code, s32 value);

static s16 sReal[NP_VOICES] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
                               -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
static s16 sSeId[NP_VOICES];
static u32 sStart[NP_VOICES] = {NP_NEVER, NP_NEVER, NP_NEVER, NP_NEVER, NP_NEVER, NP_NEVER, NP_NEVER, NP_NEVER,
                                NP_NEVER, NP_NEVER, NP_NEVER, NP_NEVER, NP_NEVER, NP_NEVER, NP_NEVER, NP_NEVER,
                                NP_NEVER, NP_NEVER, NP_NEVER, NP_NEVER, NP_NEVER, NP_NEVER, NP_NEVER, NP_NEVER};
static s32 sSteal;

// The sound-effect manager (func_8000704C_main): +0x8 voices (0xFC bytes each: +0x4 state, 0 = free, 1 = ending,
// 2+ = playing; +0xE sound number; +0x18 pitch; +0x1A/1B/1C settings), +0x14 voice count, +0x34 "stopping" flag.
#define MGR() ((u8*)func_8000704C_main())
#define VOICE(m, i) (*(u8**)((m) + 0x8) + (i) * 0xFC)
#define VSTATE(m, i) (*(s32*)(VOICE(m, i) + 0x4))

static s32 voice_count(void) {
    s32 n = D_800A1910_main;
    return n < 0 ? 0 : n > NP_VOICES ? NP_VOICES : n;
}

#define NP_NONE (-2)
// Stand-in -> this PC's real voice; -1 stays -1 (all); NP_NONE = nothing to do here.
static s32 real_voice(s32 v) {
    u8* m = MGR();
    s32 r;
    if (v < 0) {
        return -1;
    }
    if (v >= NP_VOICES || m == 0 || (r = sReal[v]) < 0 || r >= *(s32*)(m + 0x14)) {
        return NP_NONE;
    }
    if (VSTATE(m, r) == 0 || *(s16*)(VOICE(m, r) + 0xE) != sSeId[v]) {
        return NP_NONE;  // ended, or the voice went to another sound
    }
    return r;
}

static u32 voice_flags_here(void) {
    u32 f = 0;
    s32 v, n = voice_count();
    for (v = 0; v < n; v++) {
        if (real_voice(v) >= 0) {
            f |= NP_FLAG_VOICE(v);
        }
    }
    return f;
}

static s32 voice_in_use(s32 v) {
    // A new voice shows in the flags reported from the frame after it starts (one frame more kept from before
    // delays existed).
    return (sAgreed & NP_FLAG_VOICE(v)) || (sStart[v] != NP_NEVER && (sFrom == NP_NEVER || sFrom <= sStart[v]));
}

static s32 voice_new(s32 real, s32 id) {
    s32 v, n = voice_count();
    if (n == 0) {
        return real;
    }
    for (v = 0; v < n && voice_in_use(v); v++) {
    }
    if (v == n) {
        v = sSteal;  // all in use: take them in turn, the same on every PC
        sSteal = (sSteal + 1) % n;
    }
    sReal[v] = (s16)real;
    sSeId[v] = (s16)id;
    sStart[v] = sFrame;
    return v;
}

RECOMP_PATCH s32 func_80007064_main(s32 id) {
    return voice_new(func_80007080_main(id, 0), id);
}

RECOMP_PATCH s32 func_8004AC5C_main(s16 id, s16 player) {
    struct { u32 flags; s32 unk4; s32 player; } opts;  // UnkAudStruct (decomp audio.c)
    opts.flags = 0x200;
    opts.player = player + 1;
    return voice_new(func_80007080_main(id, &opts), id);
}

// "Is it playing?": the agreed answer (playing on some PC, or just started), the same on every PC.
RECOMP_PATCH s32 func_800078F8_main(s32 v) {
    if (v < 0 || v >= voice_count()) {
        return 0;
    }
    return voice_in_use(v) ? 2 : 0;
}

// The four setters: one voice's byte/halfword + a message to the sound thread; -1 = every voice.
static void voice_set(s32 v, s32 value, s32 offset, s32 size, s32 code_one, s32 code_all) {
    u8* m = MGR();
    s32 r = real_voice(v), i;
    if (m == 0 || r == NP_NONE) {
        return;
    }
    if (r < 0) {
        for (i = 0; i < *(s32*)(m + 0x14); i++) {
            if (size == 2) {
                *(s16*)(VOICE(m, i) + offset) = (s16)value;
            } else {
                *(VOICE(m, i) + offset) = (u8)value;
            }
        }
        func_80006CD4_main(0, code_all, value);
        return;
    }
    if (size == 2) {
        *(s16*)(VOICE(m, r) + offset) = (s16)value;
    } else {
        *(VOICE(m, r) + offset) = (u8)value;
    }
    func_80006CD4_main(r, code_one, value);
}

RECOMP_PATCH void func_80007B28_main(s32 v, s32 value) { voice_set(v, value, 0x1A, 1, 2, 4); }  // volume
RECOMP_PATCH void func_80007BD4_main(s32 v, s32 value) { voice_set(v, value, 0x18, 2, 5, 6); }  // pitch
RECOMP_PATCH void func_80007C80_main(s32 v, s32 value) { voice_set(v, value, 0x1B, 1, 7, 8); }
RECOMP_PATCH void func_80007D2C_main(s32 v, s32 value) { voice_set(v, value, 0x1C, 1, 9, 10); }

static void voice_stop_real(u8* m, s32 r) {
    s32 i;
    *(s16*)(m + 0x34) = 1;
    if (r < 0) {
        func_80006CD4_main(0, 0xC, 0);
        for (i = 0; i < *(s32*)(m + 0x14); i++) {
            if (VSTATE(m, i) >= 2) {
                VSTATE(m, i) = 1;
            }
        }
    } else if (VSTATE(m, r) >= 2) {
        func_80006CD4_main(r, 0xB, 0);
        VSTATE(m, r) = 1;
    }
    *(s16*)(m + 0x34) = 0;
}

RECOMP_PATCH void func_80007DD8_main(s32 v) {
    u8* m = MGR();
    s32 r = real_voice(v);
    if (m == 0 || r == NP_NONE) {
        return;
    }
    if (v >= 0 && v < NP_VOICES) {
        sStart[v] = NP_NEVER;  // stopped by the game: no longer "just started"
    }
    voice_stop_real(m, r);
}

// Stop sound `id` wherever it plays (func_8000793C_main finds its real voice). The two callers ignore the result.
RECOMP_PATCH s32 func_8004AD8C_main(s16 id) {
    u8* m = MGR();
    s32 r = func_8000793C_main(id);
    if (r != -1 && m != 0) {
        voice_stop_real(m, r);
    }
    return r;
}

// ---- Picture loader: "which pictures are finished?" ----
// Board overlays (shared_board, and the same code in name_81) unpack background tiles on two threads of their own:
// requests go to one queue, a loader thread reads the packed data, a decoder thread unpacks it and posts the request
// to a "done" queue. Every frame the game drains that queue without waiting (func_800E7018_shared_board /
// func_800E59B0_name_81) and frees each finished tile's packed data (HuMemMemoryFreePerm(req+0x8), then 0). How far
// the decoder got by then depends on the PC's speed, so the free happened on different frames (4-seat test at 8x,
// frame 599). Worse, the recomp's wide-screen tile picker (mario-party-3-recomp patches/background.c tile_slot) only
// sends another tile while fewer than 12 still hold packed data, so a slow PC could reserve memory differently.
// Here each PC reports at the frame's start which of the next 3 finished tiles it does NOT have yet (bits 29-31;
// done messages come in request order, so "the k-th" is the same tile everywhere), and the drain takes only as many
// as every PC has. The recomp patches these drains itself (shared_board in v0.2.18, name_81 later) to skip freeing
// its own buffers for tiles past 4:3 (board_back_own_archive: its patch memory, 0x80801000-0x81000000), so this is
// a force patch that keeps that rule: only game-heap bytes (below 0x80800000) are freed.
#define NP_FLAG_PIC_MISSING(i) (1u << (29 + (i)))
#define NP_PIC_MAX 3
typedef struct { u32 mtqueue, fullqueue; s32 validCount, first, msgCount; void* msg; } NpMesgQueue;
extern void HuMemMemoryFreePerm(void* p);
static NpMesgQueue* sPicQueue;  // the done queue drained last (shared_board's or name_81's)
static s32 sPicAllow;           // finished tiles every PC has, not yet taken this frame
// With input delay the agreed bits describe the queue D frames ago, and tiles were taken since. So each frame's
// report is remembered with how many tiles had been taken by then (sPicTaken, the same on every PC) and which
// queue it was about (sPicEpoch: a new number whenever the drained queue changes or a loader starts). Allowed now
// = what every PC had then - what was taken since, and nothing if the queue changed in between.
#define NP_PIC_RING 64  // > the largest delay (the DLL caps D at 30)
static u32 sPicTaken, sPicEpoch;
static struct { u32 taken, epoch; } sPicAt[NP_PIC_RING];

// At the frame's start (FlushController): this PC's bits. A stale queue after its overlay is gone only changes an
// allowance nobody uses; a drain of another queue resets it (below).
static u32 pic_flags_here(void) {
    u32 f = 0;
    s32 i, have = sPicQueue != 0 ? sPicQueue->validCount : 0;
    sPicAt[sFrame % NP_PIC_RING].taken = sPicTaken;
    sPicAt[sFrame % NP_PIC_RING].epoch = sPicEpoch;
    NetDebug(3, sFrame, have, sPicTaken | (sPicEpoch << 16));
    for (i = 0; i < NP_PIC_MAX; i++) {
        if (have <= i) {
            f |= NP_FLAG_PIC_MISSING(i);
        }
    }
    return f;
}

static void pic_take_agreed(void) {
    s32 n = 0;
    u32 then;
    if (sFrom == NP_NEVER || sFrame - sFrom >= NP_PIC_RING) {  // no reports yet (the DLL says "missing" for all)
        sPicAllow = 0;
        return;
    }
    then = sFrom % NP_PIC_RING;
    while (n < NP_PIC_MAX && !(sAgreed & NP_FLAG_PIC_MISSING(n))) {
        n++;
    }
    if (sPicAt[then].epoch != sPicEpoch) {
        n = 0;  // about another queue (or an earlier run of this loader)
    } else {
        n -= (s32)(sPicTaken - sPicAt[then].taken);
    }
    sPicAllow = n > 0 ? n : 0;
    NetDebug(1, sFrame, (sAgreed >> 29) | (sPicTaken << 8), sPicAllow | (sPicEpoch << 8) | (sPicAt[then].taken << 16));
}

// The desync checker's noise mask (noise.txt "when=N"): bit 0 = shared_board's tile loader running, bit 1 =
// name_81's, i.e. its drain ran in the last 60 frames (it runs every frame the board background is drawn). Its two
// threads' stacks and queues are overlay memory that other overlays use for real data, so they are left out only
// then. Game code decides when the drain runs, so the mask is the same on every PC.
// Running = from its start (hook below) until the board closes it (MBBackClose / MBDBackClose), and 60 frames after
// its last drain or its close (the game can stop drawing the background for a while, e.g. an event scene over the
// board, while the decoder still finishes tiles: a mask from drains alone dropped then, 2026-12-02 chaos tests).
static u32 sPicSeen[2] = {NP_NEVER, NP_NEVER};
static u32 sPicAlive[2];
static u32 noise_mask(void) {
    u32 m = 0;
    s32 i;
    for (i = 0; i < 2; i++) {
        if (sPicAlive[i] || (sPicSeen[i] != NP_NEVER && sFrame - sPicSeen[i] <= 60)) {
            m |= 1u << i;
        }
    }
    return m;
}

// The desync checker's dynamic noise: a tile on its way fills its slot's packed bytes (loader thread, from the ROM)
// and then its pixels (decoder thread) at real-time moments, so for a while one PC has them and another not yet;
// they end the same everywhere, and the game only takes the tile at the agreed drain. So while a slot's tile is on
// its way (packed bytes still held, on the game's heap) both buffers are left out of the fingerprints. Slots: 36 of
// 0x14 bytes (+4 pixels, 0x1800 bytes; +8 packed bytes; +0x10 their size), shared_board's at 0x80102DD8 and
// name_81's at 0x80102D48, read only while that loader runs (noise mask), as other overlays use that memory.
// (The recomp's 88 extra slots hold theirs outside the compared memory, unless its buffer was too small.)
// Also the decoder's 0x300-byte work buffer, which the board's opening code takes from the heap (pointer at
// 0x80102DCC / name_81 0x80102D3C; func_800E6630_shared_board / func_800E4F50_name_81) and only the decoder thread
// uses until the board closes (MBBackClose / MBDBackClose free it).
static u32 pic_dyn_noise(u32* list) {
    u32 n = 0, mask = noise_mask();
    s32 l, i;
    for (l = 0; l < 2; l++) {
        u8* base = (u8*)(l == 0 ? 0x80102DD8 : 0x80102D48);
        u32 work = *(u32*)(l == 0 ? 0x80102DCC : 0x80102D3C);
        if (!(mask & (1u << l))) {
            continue;
        }
        if (work >= 0x80000000u && work < 0x80800000u) {
            list[n++] = work;
            list[n++] = 0x300;
        }
        for (i = 0; i < 36; i++) {
            u8* e = base + i * 0x14;
            u32 pix = *(u32*)(e + 4), data = *(u32*)(e + 8), size = *(u32*)(e + 0x10);
            if (data == 0 || data >= 0x80800000u) {
                continue;
            }
            list[n++] = data;
            list[n++] = size;
            if (pix != 0 && pix < 0x80800000u) {
                list[n++] = pix;
                list[n++] = 0x1800;
            }
        }
    }
    return n / 2;
}

// The desync checker's dynamic noise, drawing: the game's 3 drawing lists (pointers D_800D1F38_main) and 3 matrix
// blocks (D_800CD1B8_main), one of each per frame in flight, allocated on the perm heap at start. The recomp's
// widescreen patches fill them by the window's shape (mp_aspect_ratio), so PCs with different windows draw the same
// game with different commands (noise.txt "Drawing commands"); only the graphics card reads them. Each block's length
// is its heap header's size (the word 0x10 bytes before it) less the header.
static u32 gfx_dyn_noise(u32* list) {
    u32 n = 0;
    s32 t, i;
    for (t = 0; t < 2; t++) {
        u32* tab = (u32*)(t == 0 ? 0x800D1F38 : 0x800CD1B8);
        for (i = 0; i < 3; i++) {
            u32 p = tab[i], size;
            if (p < 0x80000010u || p >= 0x80800000u) {
                continue;
            }
            size = *(u32*)(p - 0x10);
            if (size <= 0x10 || size > 0x20000) {
                continue;
            }
            list[n++] = p;
            list[n++] = size - 0x10;
        }
    }
    // Every sprite's three per-frame matrices (HuSprite unk_140[3], 0x140..0x200 of the 0x210 bytes each sprite
    // HuSprGrpCreate allocates): graphics-card matrices the sprite drawing builds each frame, which the recomp's HUD
    // placement shifts by the window's shape (np_test 854x480 vs 640x480: the s16 x of a board sprite's matrix 84 vs
    // 138). Game logic keeps a sprite's place in its floats (unk_48..), which stay compared. Two ways, as a sprite may
    // outlive its group: a screen change can empty HuSprGrpData while the old sprites' heap blocks stay (np_test frame
    // 8214, boardcall: no groups, two sprite blocks with different matrices). 1) The perm heap's blocks (perm_heap_addr
    // 0x800B1A10; HeapNode: size, 0xA5, active, prev, next @0xC, data after 0x10) of a sprite's size (0x240) that carry
    // its unk_208/unk_20A = 320, 240 (sprman.c sets them when it makes a sprite). 2) The groups: HuSprGrpData[256]
    // (0x800CDD70), each with its member count at +0x0A and its members at +0x10. (A sprite in both is listed twice;
    // the DLL joins overlapping ranges.)
    // Also every FREE heap block's bytes (perm and temp heaps): leftovers of whatever was there before, e.g. those
    // sprites' matrices after the game let them go (np_test frame 15782: inside a free block of 0x89e90). A new owner
    // writes them before use; anything read from them uninitialised would show up once the block is in use again,
    // where it is compared.
    {
        u32* groups = (u32*)0x800CDD70;
        u32 sprites = 0, steps = 0, heap;
        for (heap = 0; heap < 2; heap++) {
            u32 node = *(u32*)(heap == 0 ? 0x800B1A10 : 0x800B1A20);
            while (node >= 0x80000000u && node < 0x807FFDC0u && steps < 8192 && sprites < NP_SPRITE_RANGES / 2) {
                u32 next = *(u32*)(node + 0x0C), size = *(u32*)node;
                if (*(u8*)(node + 4) != 0xA5) {
                    break;  // not a block header: stop walking this heap
                }
                if (*(u8*)(node + 5) == 0) {
                    if (size > 0x10 && node + size <= 0x80800000u) {
                        list[n++] = node + 0x10;
                        list[n++] = size - 0x10;
                        sprites++;
                    }
                } else if (size == 0x240 && *(u16*)(node + 0x10 + 0x208) == 0x140 &&
                           *(u16*)(node + 0x10 + 0x20A) == 0xF0) {
                    list[n++] = node + 0x10 + 0x140;
                    list[n++] = 0xC0;
                    sprites++;
                }
                if (next <= node) {
                    break;
                }
                node = next;
                steps++;
            }
        }
        for (i = 0; i < 256 && sprites < NP_SPRITE_RANGES; i++) {
            u32 g = groups[i], count, m;
            if (g < 0x80000000u || g >= 0x807FFF00u) {
                continue;
            }
            count = *(u16*)(g + 0x0A);
            for (m = 0; m < count && m < 64 && sprites < NP_SPRITE_RANGES; m++) {
                u32 s = *(u32*)(g + 0x10 + m * 4);
                if (s < 0x80000000u || s >= 0x807FFDF0u) {
                    continue;
                }
                list[n++] = s + 0x140;
                list[n++] = 0xC0;
                sprites++;
            }
        }
    }
    return n / 2;
}

// A sprite's matrices differ between PCs with different window shapes (gfx_dyn_noise), and when the game lets a
// sprite go, its bytes stay in the heap and can end up inside another block, unwritten by its new owner (np_test
// frame 6553: a 0x450 block holding an old sprite's matrices), where the checker compares them. So as the game kills a
// sprite group (HuSprGrpKill) or starts the sprite manager over (func_80052330_main, which forgets every group without
// killing it), its sprites' matrices are zeroed on every PC alike. Only the drawing code reads them, and a sprite the
// game makes again gets fresh ones (sprman.c sets them up).
static void spr_zero_mtx(u32 g) {
    u32 count, m, k;
    if (g < 0x80000010u || g >= 0x807FFF00u || *(u8*)(g - 0x10 + 4) != 0xA5) {  // a heap block's data, or nothing
        return;
    }
    count = *(u16*)(g + 0x0A);
    for (m = 0; m < count && m < 64; m++) {
        u32 s = *(u32*)(g + 0x10 + m * 4);
        // only a sprite's own heap block (HuMemAlloc(0x210): a 0x240 block)
        if (s < 0x80000010u || s >= 0x807FFDF0u || *(u32*)(s - 0x10) != 0x240 || *(u8*)(s - 0x10 + 4) != 0xA5) {
            continue;
        }
        for (k = 0; k < 0xC0; k += 4) {
            *(u32*)(s + 0x140 + k) = 0;
        }
    }
}
RECOMP_HOOK("HuSprGrpKill") void netplay_spr_kill(s16 group) {
    if (group >= 0 && group < 256) {
        spr_zero_mtx(((u32*)0x800CDD70)[group]);
    }
}
RECOMP_HOOK("func_80052330_main") void netplay_spr_reset(void) {
    s32 i;
    for (i = 0; i < 256; i++) {
        spr_zero_mtx(((u32*)0x800CDD70)[i]);
    }
}

static void pic_drain(NpMesgQueue* q) {
    u32* req;
    sPicSeen[q == (NpMesgQueue*)0x80104928 ? 0 : 1] = sFrame;
    if (q != sPicQueue) {  // a loader this frame's agreement wasn't about: from the next frame on
        sPicQueue = q;
        sPicAllow = 0;
        sPicEpoch++;
    }
    NetDebug(2, sFrame, q->validCount, sPicAllow | (sPicTaken << 8));
    while (sPicAllow > 0 && osRecvMesg(q, &req, 0) == 0) {
        sPicAllow--;
        sPicTaken++;
        NetDebug(4, sFrame, (u32)req, req != 0 ? req[2] : 0);
        if (req != 0) {
            if (req[2] < 0x80800000u) {  // not the recomp's own buffer (see above)
                HuMemMemoryFreePerm((void*)req[2]);
            }
            req[2] = 0;
        }
    }
}

RECOMP_FORCE_PATCH void func_800E7018_shared_board_000FAC38(void) { pic_drain((NpMesgQueue*)0x80104928); }

// Boards (shared_board) never reach the drain above: the recomp's widescreen background (its patches/background.c)
// draws them with its own func_800E86CC, which calls its own func_800E7018 directly, and that one takes every tile the
// decoder has finished by then, a real-time amount (2026-12-02 chaos tests: one PC had freed a tile's packed bytes,
// another still held them). So before that draw, this PC waits until the loader has finished every tile it was sent;
// then the draw takes all of them, on every PC alike. Only the game thread sends tiles (from that same draw), so
// "everything sent is done" holds still while we wait. Normally the loader finished long ago (it has had a whole
// frame) and nothing waits. The wait is short sleeps on a timer (so the loader threads get to run), and gives up after
// about 2 s (a loader that was stopped; then this frame is the old way).
static u32 np_queue_total(NpMesgQueue* q) {  // messages ever sent to q, counted round its length
    s32 valid = *(volatile s32*)&q->validCount;  // read before first: a receive moves first, then validCount,
    s32 first = *(volatile s32*)&q->first;       // so a receive in between can only make this one too many
    return (u32)(first + valid) % (u32)q->msgCount;
}
extern s32 osCreateMesgQueue(void* mq, void* msgs, s32 count);
extern s32 osSetTimer(void* t, unsigned long long countdown, unsigned long long interval, void* mq, void* msg);
static NpMesgQueue sNapQueue;
static void* sNapMsgs[1];
static unsigned long long sNapTimer[4];  // an OSTimer (32 bytes)
static void np_nap(void) {  // about 1 ms, letting lower-priority game threads run
    if (sNapQueue.msgCount == 0) {
        osCreateMesgQueue(&sNapQueue, sNapMsgs, 1);
    }
    osSetTimer(sNapTimer, 46875, 0, &sNapQueue, (void*)1);  // the N64's count runs at 46.875 MHz
    osRecvMesg(&sNapQueue, 0, 1);
}
static void np_tiles_settle(s32 loader, NpMesgQueue* sent, NpMesgQueue* done) {
    s32 naps = 0, same = 0;
    if (!sPicAlive[loader] || sent->msgCount <= 0 || sent->msgCount != done->msgCount) {
        return;
    }
    while (same < 2) {  // twice in a row, to be sure
        if (np_queue_total(sent) == np_queue_total(done)) {
            same++;
            continue;
        }
        same = 0;
        if (naps++ >= 2000) {
            NetDebug(5, sFrame, np_queue_total(sent), np_queue_total(done));
            return;
        }
        np_nap();
    }
    if (naps > 0) {
        NetDebug(6, sFrame, naps, 0);
    }
}
RECOMP_HOOK("func_800E86CC_shared_board_000FC2EC") void netplay_board_tiles_settle(void) {
    // the loader thread's queue (every tile sent), the decoder's (every tile finished)
    np_tiles_settle(0, (NpMesgQueue*)0x80103468, (NpMesgQueue*)0x80104928);
}
RECOMP_FORCE_PATCH void func_800E59B0_name_81_000CD780(void) { pic_drain((NpMesgQueue*)0x80104740); }
// Duel boards (name_81), since game v0.2.59: the recomp's widescreen duel background (its patches/duel_background.c)
// draws them with its own func_800E77D8, which calls its own func_800E59B0 directly, as boards' do above (so the
// patch just above only runs on older game versions). The same settle before that draw: queue 0x80103210 gets every
// tile sent, 0x80104740 every tile finished.
RECOMP_HOOK("func_800E77D8_name_81") void netplay_duel_tiles_settle(void) {
    np_tiles_settle(1, (NpMesgQueue*)0x80103210, (NpMesgQueue*)0x80104740);
}
// The loaders' threads start (and run) before the first drain: their memory counts as "loader running" from here.
// A (re)started loader has a fresh done queue: reports from before it are about the old one (new epoch).
RECOMP_HOOK("func_800E6EC8_shared_board_000FAAE8") void netplay_board_loader_start(void) {
    sPicSeen[0] = sFrame;
    sPicAlive[0] = 1;
    sPicEpoch++;
    sPicAllow = 0;
}
RECOMP_HOOK("func_800E5860_name_81_000CD630") void netplay_duel_loader_start(void) {
    sPicSeen[1] = sFrame;
    sPicAlive[1] = 1;
    sPicEpoch++;
    sPicAllow = 0;
}
// The board closing its background (the game's; the recomp leaves these alone): the loader stops.
RECOMP_HOOK("MBBackClose") void netplay_board_loader_close(void) {
    sPicAlive[0] = 0;
    sPicSeen[0] = sFrame;
}
RECOMP_HOOK("MBDBackClose") void netplay_duel_loader_close(void) {
    sPicAlive[1] = 0;
    sPicSeen[1] = sFrame;
}

// ---- On-screen note (network play) ----
// A small box in the top-left corner, drawn by the recomp's own UI (recompui, the game exports it to mods), over the
// game and without taking its controls:
// - "Online: input delay 3 frames (100 ms), ping 85 ms" for the first 10 seconds;
// - "Player 3 left: the online match has ended." for good, once the host gives up on them (this PC plays on alone).
// recompui_show_context on a context that is already shown never returns (2026-12-03 trace: the game hung), so it's
// called only when the box is hidden. Changes are also kept NOTE_GAP game frames apart (what the box should show is
// kept in sNoteWant and put up when it may), so a flickering wait doesn't flood the UI.
typedef unsigned long RuiId;
typedef struct { u8 r, g, b, a; } RuiColor;
RECOMP_IMPORT("*", RuiId recompui_create_context(void));
RECOMP_IMPORT("*", void recompui_open_context(RuiId c));
RECOMP_IMPORT("*", void recompui_close_context(RuiId c));
RECOMP_IMPORT("*", RuiId recompui_context_root(RuiId c));
RECOMP_IMPORT("*", void recompui_show_context(RuiId c));
RECOMP_IMPORT("*", void recompui_hide_context(RuiId c));
RECOMP_IMPORT("*", void recompui_set_context_captures_input(RuiId c, int on));
RECOMP_IMPORT("*", void recompui_set_context_captures_mouse(RuiId c, int on));
RECOMP_IMPORT("*", RuiId recompui_create_element(RuiId c, RuiId parent));
RECOMP_IMPORT("*", RuiId recompui_create_label(RuiId c, RuiId parent, const char* text, int style));
RECOMP_IMPORT("*", void recompui_set_position(RuiId id, int position));
RECOMP_IMPORT("*", void recompui_set_left(RuiId id, float v, int unit));
RECOMP_IMPORT("*", void recompui_set_top(RuiId id, float v, int unit));
RECOMP_IMPORT("*", void recompui_set_padding(RuiId id, float v, int unit));
RECOMP_IMPORT("*", void recompui_set_border_radius(RuiId id, float v, int unit));
RECOMP_IMPORT("*", void recompui_set_background_color(RuiId id, const RuiColor* c));
RECOMP_IMPORT("*", void recompui_set_color(RuiId id, const RuiColor* c));
RECOMP_IMPORT("*", void recompui_set_text(RuiId id, const char* text));
#define RUI_ABSOLUTE 0
#define RUI_DP 1
#define RUI_LABEL_NORMAL 2
#define NOTE_FRAMES 300  // the start note: 10 s at 30 frames a second
#define NOTE_GAP 2       // game frames between two changes to the box

// What the box shows: nothing, the start note, waiting for some players (bit per seat), or the match ended.
#define NOTE_NONE 0u
#define NOTE_START 1u
#define NOTE_WAIT 0x100u    // | seats << 4
#define NOTE_ENDED 0x200u   // | (seat + 1) << 4
static RuiId sNoteCtx, sNoteLabel;
static s32 sNoteOn;                         // online: the box exists
static s32 sNoteVisible;                    // it is shown (recompui_show_context, not hidden since)
static u32 sNoteHave = NOTE_NONE, sNoteWant = NOTE_NONE;
static u32 sNoteAt;                         // sFrame + 1 of the last change (0 = none yet)
static char sNoteStart[128], sNoteText[128];

static char* put_str(char* d, const char* s) {
    while (*s) *d++ = *s++;
    return d;
}
static char* put_u32(char* d, u32 v) {
    char tmp[10];
    s32 n = 0;
    do {
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    while (n) *d++ = tmp[--n];
    return d;
}

static void note_apply(void) {
    char* d;
    s32 p, first = 1;
    if (!sNoteOn || sNoteWant == sNoteHave || (sNoteAt != 0 && sFrame + 1 < sNoteAt + NOTE_GAP)) {
        return;
    }
    sNoteHave = sNoteWant;
    sNoteAt = sFrame + 1;
    if (sNoteHave == NOTE_NONE) {
        recompui_hide_context(sNoteCtx);
        sNoteVisible = 0;
        return;
    }
    if (sNoteHave == NOTE_START) {
        d = put_str(sNoteText, sNoteStart);
    } else if ((sNoteHave & NOTE_ENDED) && ((sNoteHave >> 4) & 0xF) == 10) {
        d = put_str(sNoteText, "Got the host's mods: playing offline. Close the game and start it again to play online.");
    } else if ((sNoteHave & NOTE_ENDED) && ((sNoteHave >> 4) & 0xF) == 9) {
        d = put_str(sNoteText, "This game's mods or settings differ from the host's: playing offline. Close the game, fix it, try again.");
    } else if ((sNoteHave & NOTE_ENDED) && ((sNoteHave >> 4) & 0xF) == 11) {
        d = put_str(sNoteText, "The host ended the online match.");
    } else if ((sNoteHave & NOTE_ENDED) && ((sNoteHave >> 4) & 0xF) == 8) {
        d = put_str(sNoteText, "Couldn't reach the other players: playing offline. Close the game and try again.");
    } else if (sNoteHave & NOTE_ENDED) {
        d = put_str(sNoteText, "Player ");
        d = put_u32(d, (sNoteHave >> 4) & 0xF);
        d = put_str(d, " left: the online match has ended.");
    } else {
        d = put_str(sNoteText, "Waiting for ");
        for (p = 0; p < 4; p++) {
            if (sNoteHave & (1u << (4 + p))) {
                d = put_str(d, first ? "Player " : ", Player ");
                d = put_u32(d, p + 1);
                first = 0;
            }
        }
        d = put_str(d, " ...");
    }
    *d = 0;
    recompui_open_context(sNoteCtx);
    recompui_set_text(sNoteLabel, sNoteText);
    recompui_close_context(sNoteCtx);
    if (!sNoteVisible) {  // (showing a context that is already up never returns: 2026-12-03 trace)
        recompui_show_context(sNoteCtx);
        sNoteVisible = 1;
    }
}

// Each frame (after the controllers are agreed): the start note's time, then any change that's due.
static void note_frame(void) {
    static const RuiColor back = {0, 0, 0, 170}, white = {255, 255, 255, 255};
    if (sFrame == 0) {
        u32 info = NetGetInfo(), delay = info & 0xFF, ping = (info >> 8) & 0xFFFF, mode = (info >> 24) & 3;
        RuiId box;
        char* d;
        if (mode == 0) {
            return;  // not playing online
        }
        d = put_str(sNoteStart, "Online: input delay ");
        d = put_u32(d, delay);
        d = put_str(d, delay == 1 ? " frame (" : " frames (");
        d = put_u32(d, delay * 100 / 3);
        d = put_str(d, mode == 1 ? " ms), worst ping " : " ms), ping ");
        d = put_u32(d, ping);
        d = put_str(d, " ms");
        *d = 0;
        sNoteCtx = recompui_create_context();
        recompui_open_context(sNoteCtx);
        recompui_set_context_captures_input(sNoteCtx, 0);
        recompui_set_context_captures_mouse(sNoteCtx, 0);
        box = recompui_create_element(sNoteCtx, recompui_context_root(sNoteCtx));
        recompui_set_position(box, RUI_ABSOLUTE);
        recompui_set_left(box, 24.0f, RUI_DP);
        recompui_set_top(box, 24.0f, RUI_DP);
        recompui_set_padding(box, 12.0f, RUI_DP);
        recompui_set_border_radius(box, 8.0f, RUI_DP);
        recompui_set_background_color(box, &back);
        sNoteLabel = recompui_create_label(sNoteCtx, box, sNoteStart, RUI_LABEL_NORMAL);
        recompui_set_color(sNoteLabel, &white);
        recompui_close_context(sNoteCtx);
        recompui_show_context(sNoteCtx);
        sNoteVisible = 1;
        sNoteOn = 1;
        sNoteHave = sNoteWant = NOTE_START;
        sNoteAt = 1;
        return;
    }
    if (sNoteWant == NOTE_START && sFrame >= NOTE_FRAMES) {
        sNoteWant = NOTE_NONE;
    }
    note_apply();
}

// From the network (NetPending's word): the match ended (stays up). Waiting is shown by the DLL's own window.
static void note_status(u32 st) {
    if (!sNoteOn || (sNoteWant & NOTE_ENDED)) {
        return;
    }
    if (st & 2) {
        sNoteWant = NOTE_ENDED | (((st >> 4) & 0xF) << 4);
    }
    note_apply();
}

// ---- The board camera at the map's edges: the same on every PC ----
// The game keeps a board's camera where its 320x240 picture stays on the map (MBBackPosClamp). The recomp's widescreen
// background lets it go nearer the edges by as much of the map as the WINDOW shows past 4:3 (its patches/background.c,
// by mp_aspect_ratio(): the window's shape), so two PCs with differently shaped windows would put the camera in
// different places. Here the camera is kept as for a 16:9 window on every PC, whatever its window: a 4:3 window sees a
// little less of the map near its edges, a window wider than 16:9 may see a black strip there. (Only boards use it.)
// Map size in pixels: D_80102DC6 x D_80102DC8; the board's zoom D_80101250; scale = the camera's own (arg1).
extern s16 D_80102DC6_shared_board;
extern s16 D_80102DC8_shared_board;
extern float D_80101250_shared_board;
typedef struct { float x, y; } NpVec2f;
#define NP_BOARD_ASPECT (16.0f / 9.0f)
RECOMP_FORCE_PATCH u16 MBBackPosClamp_000FA6E4(NpVec2f* pos, float scale) {
    float w = D_80102DC6_shared_board, h = D_80102DC8_shared_board, zoom = D_80101250_shared_board;
    float extra = 120.0f * NP_BOARD_ASPECT - 160.0f;  // screen pixels a 16:9 picture reaches past 4:3, each side
    float lo_x, hi_x, lo_y, hi_y;
    u16 hit = 0;
    if (extra > w * zoom - 160.0f) {
        extra = w * zoom - 160.0f;  // no further than the map reaches
    }
    if (extra < 0.0f) {
        extra = 0.0f;
    }
    extra = extra / zoom / scale;  // in the camera's units
    // The game's bounds (decomp FA250.c), the x ones moved in by `extra`.
    lo_x = ((-w + 160.0f) / scale) + 160.0f + extra;
    hi_x = ((w - 160.0f) / scale) + 160.0f + ((320.0f / scale) - (320.0f / (scale * zoom))) - extra;
    lo_y = ((-h + 120.0f) / scale) + 120.0f;
    hi_y = ((h - 120.0f) / scale) + 120.0f + ((240.0f / scale) - (240.0f / (scale * zoom)));
    if (pos->x <= lo_x) {
        pos->x = lo_x;
        hit = 1;
    }
    if (hi_x <= pos->x) {
        pos->x = hi_x;
        hit |= 2;
    }
    if (pos->y <= lo_y) {
        pos->y = lo_y;
        hit |= 4;
    }
    if (hi_y <= pos->y) {
        pos->y = hi_y;
        hit |= 8;
    }
    return hit;
}
// Duel boards the same (game v0.2.59+: its patches/duel_background.c lets the duel camera nearer the edges by the
// window's shape too): kept as for a 16:9 window on every PC. Map size D_80102D36 x D_80102D38_name_81, zoom
// D_80101000_name_81. On older game versions this replaces the game's own 4:3 limits (duels only).
extern s16 D_80102D36_name_81;
extern s16 D_80102D38_name_81;
extern float D_80101000_name_81;
RECOMP_FORCE_PATCH u16 MBDBackPosClamp_000CD22C(NpVec2f* pos, float scale) {
    float w = D_80102D36_name_81, h = D_80102D38_name_81, zoom = D_80101000_name_81;
    float extra = 120.0f * NP_BOARD_ASPECT - 160.0f;
    float lo_x, hi_x, lo_y, hi_y;
    u16 hit = 0;
    if (extra > w * zoom - 160.0f) {
        extra = w * zoom - 160.0f;
    }
    if (extra < 0.0f) {
        extra = 0.0f;
    }
    extra = extra / zoom / scale;
    lo_x = ((-w + 160.0f) / scale) + 160.0f + extra;
    hi_x = ((w - 160.0f) / scale) + 160.0f + ((320.0f / scale) - (320.0f / (scale * zoom))) - extra;
    lo_y = ((-h + 120.0f) / scale) + 120.0f;
    hi_y = ((h - 120.0f) / scale) + 120.0f + ((240.0f / scale) - (240.0f / (scale * zoom)));
    if (pos->x <= lo_x) {
        pos->x = lo_x;
        hit = 1;
    }
    if (hi_x <= pos->x) {
        pos->x = hi_x;
        hit |= 2;
    }
    if (pos->y <= lo_y) {
        pos->y = lo_y;
        hit |= 4;
    }
    if (hi_y <= pos->y) {
        pos->y = hi_y;
        hit |= 8;
    }
    return hit;
}
