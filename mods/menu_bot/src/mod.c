// Menu Bot (testing aid) for Mario Party 3: Recompiled v0.2.18.
//
// Presses the players' buttons on a script, so tools/watch.py can record the real menus (title, mode select, setup,
// character select) without anyone at the controls. Real controllers are ignored while it is on.
//
// How: UpdateController (main, decomp src/pad.c) copies one frame of raw controller state from the ring buffer
// D_800ABE40_main[slot * 4 + port] (slot = D_800ABF82_main, only when D_800ABF80_main frames are waiting) into the
// game's button variables, working out "just pressed" and key repeat from the previous frame. This hook runs on entry
// and ORs the script's buttons into each port's entry (Step.port, 0 = player 1), so the game sees them exactly as a
// real controller press.

#include "modding.h"

typedef unsigned char u8;
typedef signed char s8;
typedef short s16;
typedef unsigned short u16;
typedef int s32;
typedef unsigned int u32;

typedef struct {
    u16 button;
    s8 stick_x;
    s8 stick_y;
    u8 errno;
} OSContPad;

extern OSContPad D_800ABE40_main[8 * 4];
extern s16 D_800ABF80_main;  // frames waiting
extern s16 D_800ABF82_main;  // ring slot to read next

#define BTN_A     0x8000
#define BTN_B     0x4000
#define BTN_Z     0x2000
#define BTN_START 0x1000
#define BTN_UP    0x0800
#define BTN_DOWN  0x0400
#define BTN_LEFT  0x0200
#define BTN_RIGHT 0x0100
// Control stick, pushed fully (not real button bits: the bot turns them into stick_x / stick_y).
#define STK_LEFT  0x0001
#define STK_RIGHT 0x0002
#define STK_UP    0x0004
#define STK_DOWN  0x0008
#define STK_MASK  0x000F

typedef struct {
    s16 ovl;     // the screen (overlay id, CLAUDE.md "Testing aids") this step belongs to; -1 = from boot;
                 // SEL_BEFORE = msetup before its character select opens; SEL_AFTER = since the select opened
    u16 button;
    u32 frame;   // controller frame, counted from when that screen started, the press starts on
    u16 hold;    // frames to hold it
    u8 port;     // controller 0-3 (0 when left out: player 1)
} Step;

typedef struct {
    s32 overlayID;
    s16 event;
    u16 stat;
} omOvlHisData;
extern omOvlHisData omovlhis[12];
extern s16 omovlhisidx;

#define SEL_BEFORE 0x101
#define SEL_AFTER  0x100
#include "script.h"  // static const Step SCRIPT[] = { ... };

// The character select's timing varies between runs and modes (part 5), so scripts can count from it.
static s32 selOpen;
static u32 selFrame;
RECOMP_HOOK("func_80111650_msetup") void menu_bot_select_open(void *arg) {
    selOpen = 1;
    selFrame = 0;
}

static u32 frame, ovlFrame;
static s32 lastOvl = -1;

RECOMP_HOOK("UpdateController") void menu_bot_update(void) {
    u32 i, p;
    u16 bp[4] = { 0, 0, 0, 0 };
    if (D_800ABF80_main == 0) {
        return;  // nothing new this time: the game doesn't read
    }
    s32 ovl = (omovlhisidx >= 0 && omovlhisidx < 12) ? omovlhis[omovlhisidx].overlayID : -1;
    if (ovl != lastOvl) {
        lastOvl = ovl;
        ovlFrame = 0;
    }
    for (i = 0; i < sizeof(SCRIPT) / sizeof(SCRIPT[0]); i++) {
        u32 f = SCRIPT[i].ovl < 0 ? frame : SCRIPT[i].ovl == ovl ? ovlFrame
              : SCRIPT[i].ovl == SEL_AFTER ? (selOpen ? selFrame : 0xFFFFFFFF)
              : SCRIPT[i].ovl == SEL_BEFORE ? (!selOpen && ovl == 0x78 ? ovlFrame : 0xFFFFFFFF) : 0xFFFFFFFF;
        if (f != 0xFFFFFFFF && f >= SCRIPT[i].frame && f < SCRIPT[i].frame + SCRIPT[i].hold) {
            bp[SCRIPT[i].port & 3] |= SCRIPT[i].button;
        }
    }
    for (p = 0; p < 4; p++) {
        u16 b = bp[p];
        OSContPad *pad = &D_800ABE40_main[D_800ABF82_main * 4 + p];
        // Only the script plays: real controllers are ignored (a drifting stick on the PC moved menus and paused
        // test games, 2026-12-01), so runs repeat exactly.
        pad->button = b & ~STK_MASK;
        pad->stick_x = 0;
        pad->stick_y = 0;
        if (b & STK_LEFT) {
            pad->stick_x = -80;
        } else if (b & STK_RIGHT) {
            pad->stick_x = 80;
        }
        if (b & STK_UP) {
            pad->stick_y = 80;
        } else if (b & STK_DOWN) {
            pad->stick_y = -80;
        }
    }
    frame++;
    ovlFrame++;
    selFrame++;
}
