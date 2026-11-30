// Test log (testing aid): tells mp3_test_log.dll what the game does, one event at a time, so tools/testrun.py and
// tools/testcheck.py can check a run without anyone watching it. The DLL writes the events to a file (and does
// nothing when the test tools didn't start the game). Each hook below only reads; none changes the game.
//
// Logged: screen changes (omOvlCallEx / GotoEx / ReturnEx) and the overlay actually running (each minigame), the
// players (character, computer, team, costume from costume_swap) whenever the running overlay changes, every file
// unpacked (DecodeData; the DLL names it folder:file), every CharFXPlay(sound, chr) and every sound started (with
// the sample its header plays), and the text put in each message window (read one frame later, once loaded).
// TlogFrame counts game frames (FlushController runs once per game frame).

#include "modding.h"

typedef unsigned char u8;
typedef signed char s8;
typedef short s16;
typedef unsigned short u16;
typedef int s32;
typedef unsigned int u32;

RECOMP_IMPORT(".", void TlogFrame(void));
RECOMP_IMPORT(".", void TlogEvent(u32 kind, u32 a, u32 b, u32 c));
RECOMP_IMPORT(".", void TlogText(s32 win, s32 slot, u32 addr));
RECOMP_IMPORT(".", void TlogPlayers(u32 *players, u32 *names));
RECOMP_IMPORT(".", s32 TlogConfig(s32 *cfg));
RECOMP_IMPORT("*", u32 recomp_is_dependency_met(const char *mod_id));
RECOMP_IMPORT("mp3_costume_swap", s32 costume_of_chr(s32 chr));
RECOMP_IMPORT("mp3_costume_swap", u32 costume_name(s32 costume));

enum { EV_OVL_CALL = 1, EV_OVL_GOTO, EV_OVL_RETURN, EV_RUNNING, EV_FILE, EV_CHARFX, EV_SOUND, EV_NOTE, EV_DONE };

extern u8 GwPlayer[5 * 0x38];  // +0 group, +3 chr, +4 stat (bit 0 = computer)
extern u8 GwSystem[0xA4];      // +0x10 minigame index
extern s32 omovl;              // the overlay running now
extern u8 *D_800CC69C_main;    // the 16 message windows, 0x27C bytes each: +0xB8 inserted strings[4], +0xCC message

// ---- Costumes (optional: costume_swap 0.15.0+) ----
static s32 haveCostumes = -1;
static s32 costumes_on(void) {
    if (haveCostumes < 0) {
        haveCostumes = recomp_is_dependency_met("mp3_costume_swap") == 0;
    }
    return haveCostumes;
}

static void log_players(void) {
    static u32 p[16], names[4];
    s32 i;
    for (i = 0; i < 4; i++) {
        u8 *g = &GwPlayer[i * 0x38];
        s32 cos = -1;
        if (costumes_on() && g[3] < 8) {
            cos = costume_of_chr(g[3]);
        }
        p[4 * i] = g[3];
        p[4 * i + 1] = g[4] & 1;
        p[4 * i + 2] = (u32)cos;
        p[4 * i + 3] = g[0];
        names[i] = cos >= 0 ? costume_name(cos) : 0;
    }
    TlogPlayers(p, names);
}

// ---- Text: read the window's text one frame after the game set it ----
#define PENDING 16
static s16 pendWin[PENDING];
static s8 pendSlot[PENDING];
static s32 npend;

static void pend(s32 win, s32 slot) {
    if (npend < PENDING && win >= 0 && win < 16) {
        pendWin[npend] = (s16)win;
        pendSlot[npend] = (s8)slot;
        npend++;
    }
}
static void flush_text(void) {
    s32 i;
    u8 *w = D_800CC69C_main;
    if (w == 0) {
        npend = 0;
        return;
    }
    for (i = 0; i < npend; i++) {
        u8 *win = w + pendWin[i] * 0x27C;
        u32 a = *(u32 *)(win + (pendSlot[i] < 0 ? 0xCC : 0xB8 + 4 * pendSlot[i]));
        TlogText(pendWin[i], pendSlot[i], a);
    }
    npend = 0;
}

// func_8005B43C_main(win, message, ...): a window's message (a message number, or a pointer to text).
RECOMP_HOOK("func_8005B43C_main") void tlog_win_message(s16 win, s32 msg, s32 a2, s32 a3) {
    pend(win, -1);
}
// func_8005B6BC_main(win, text, slot): a string inserted into the window's message (a name, a number...).
RECOMP_HOOK("func_8005B6BC_main") void tlog_win_insert(s16 win, u32 msg, s8 slot) {
    pend(win, slot);
}

// ---- Every frame ----
static s32 lastRunning = -12345;
RECOMP_HOOK("FlushController") void tlog_frame(void) {
    TlogFrame();
    flush_text();
    if (omovl != lastRunning) {
        lastRunning = omovl;
        TlogEvent(EV_RUNNING, (u32)omovl, GwSystem[0x10], 0);
        log_players();
    }
}

// ---- Screens ----
RECOMP_HOOK("omOvlCallEx") void tlog_ovl_call(s32 ovl, s16 event, u16 stat) {
    TlogEvent(EV_OVL_CALL, (u32)ovl, (u32)(s32)event, stat);
}
RECOMP_HOOK("omOvlGotoEx") void tlog_ovl_goto(s32 ovl, s16 event, u16 stat) {
    TlogEvent(EV_OVL_GOTO, (u32)ovl, (u32)(s32)event, stat);
}
RECOMP_HOOK("omOvlReturnEx") void tlog_ovl_return(s16 level) {
    TlogEvent(EV_OVL_RETURN, (u32)(s32)level, 0, 0);
}

// ---- Files and sounds ----
RECOMP_HOOK("DecodeData") void tlog_decode(u32 src, void *dest, s32 len, s32 type) {
    TlogEvent(EV_FILE, src, (u32)len, 0);
}
RECOMP_HOOK("CharFXPlay") void tlog_charfx(s16 se, u8 chr) {
    TlogEvent(EV_CHARFX, (u16)se, chr, 0);
}
RECOMP_HOOK("func_80007080_main") void tlog_sound(s32 se, void *arg) {
    TlogEvent(EV_SOUND, (u32)se & 0xFFFF, 0, 0);
}

// ---- For quick_start's test build ----
// The test settings (config.txt, read by the DLL); returns 1 if there are any. Layout: test_log.c TlogConfig.
RECOMP_EXPORT s32 tlog_config(s32 *cfg) {
    return TlogConfig(cfg);
}
// A note in the log (code + two numbers), e.g. "minigame list finished".
RECOMP_EXPORT void tlog_note(u32 code, u32 a, u32 b) {
    TlogEvent(EV_NOTE, code, a, b);
}
// The run is over: the DLL writes the last line and closes the game.
RECOMP_EXPORT void tlog_done(void) {
    flush_text();
    TlogEvent(EV_DONE, 0, 0, 0);
}
