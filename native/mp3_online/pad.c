// Controllers in the launcher's room (Lobby v2 group 1). Included by room_ui.c.
//
// The launcher is a normal Windows window, which doesn't hear controllers by itself, so this reads them every 30 ms
// while the room is up and the launcher is the window in front (never in the background: the game reads the same
// controller):
//   - XInput (Windows' own, for Xbox-style controllers and most others through Steam or their drivers);
//   - else the older joystick interface (winmm joyGetPosEx) for other controllers: D-pad / stick, button 1 = A,
//     2 = B, 4 = Y, 10 = Start (the usual order on generic pads; labels differ by make).
// D-pad / stick: move between controls (as Tab / Shift+Tab), or within a list / drop-down. A: press. B: back (closes a
// panel). Y: quick messages. Start: I'm ready / Start match. LB / RB: jump between the player list, the chat box and
// the main button. Held directions repeat.
// Tests: MP3ONLINE_TEST_PAD="down,down,a,wait,y,a" presses those buttons, one every 400 ms, once the room is up
// (with the launcher in the background too), so the moves can be checked without a controller.
#include <mmsystem.h>

typedef struct { WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; } XPad;
typedef struct { DWORD packet; XPad pad; } XState;
typedef DWORD(WINAPI* XGetState)(DWORD, XState*);
typedef MMRESULT(WINAPI* JoyGetPosEx)(UINT, JOYINFOEX*);
#define XB_UP 0x0001
#define XB_DOWN 0x0002
#define XB_LEFT 0x0004
#define XB_RIGHT 0x0008
#define XB_START 0x0010
#define XB_LB 0x0100
#define XB_RB 0x0200
#define XB_A 0x1000
#define XB_B 0x2000
#define XB_Y 0x8000
#define PAD_TIMER 8

static XGetState g_xget;
static JoyGetPosEx g_joyget;
static int g_pad_loaded;
static WORD g_pad_prev;
static DWORD g_pad_held_at, g_pad_rep_at;
static HWND g_pad_focus;          // the focus last time (its frame is redrawn when it moves)
static wchar_t g_pad_script[512]; // tests
static int g_pad_script_at;
static DWORD g_pad_script_t;

static void pad_load(void) {
    HMODULE x, w;
    if (g_pad_loaded) return;
    g_pad_loaded = 1;
    x = LoadLibraryW(L"xinput1_4.dll");
    if (!x) x = LoadLibraryW(L"xinput9_1_0.dll");
    if (x) g_xget = (XGetState)(void*)GetProcAddress(x, "XInputGetState");
    w = LoadLibraryW(L"winmm.dll");
    if (w) g_joyget = (JoyGetPosEx)(void*)GetProcAddress(w, "joyGetPosEx");
    if (!GetEnvironmentVariableW(L"MP3ONLINE_TEST_PAD", g_pad_script, 512)) g_pad_script[0] = 0;
}

static WORD pad_read(void) {  // XB_* bits of every controller together
    WORD b = 0;
    if (g_auto_start) return 0;  // (test launchers: never a real controller; MP3ONLINE_TEST_PAD presses for them)
    if (g_xget) {
        for (DWORD i = 0; i < 4; i++) {
            XState st;
            if (g_xget(i, &st) != 0) continue;
            b |= st.pad.buttons;
            if (st.pad.ly > 16000) b |= XB_UP;
            if (st.pad.ly < -16000) b |= XB_DOWN;
            if (st.pad.lx < -16000) b |= XB_LEFT;
            if (st.pad.lx > 16000) b |= XB_RIGHT;
        }
    }
    if (!b && g_joyget) {
        for (UINT j = 0; j < 2; j++) {
            JOYINFOEX ji;
            memset(&ji, 0, sizeof ji);
            ji.dwSize = sizeof ji;
            ji.dwFlags = JOY_RETURNALL;
            if (g_joyget(j, &ji) != JOYERR_NOERROR) continue;
            if (ji.dwButtons & 1) b |= XB_A;
            if (ji.dwButtons & 2) b |= XB_B;
            if (ji.dwButtons & 8) b |= XB_Y;
            if (ji.dwButtons & 0x200) b |= XB_START;
            if (ji.dwButtons & 0x10) b |= XB_LB;
            if (ji.dwButtons & 0x20) b |= XB_RB;
            if (ji.dwPOV != JOY_POVCENTERED && ji.dwPOV < 36000) {
                DWORD p = ji.dwPOV;
                if (p > 31500 || p < 4500) b |= XB_UP;
                if (p > 4500 && p < 13500) b |= XB_RIGHT;
                if (p > 13500 && p < 22500) b |= XB_DOWN;
                if (p > 22500 && p < 31500) b |= XB_LEFT;
            }
            if (ji.dwYpos < 16384) b |= XB_UP;
            if (ji.dwYpos > 49152) b |= XB_DOWN;
            if (ji.dwXpos < 16384) b |= XB_LEFT;
            if (ji.dwXpos > 49152) b |= XB_RIGHT;
        }
    }
    return b;
}

static int pad_usable(HWND h) { return h && IsWindowVisible(h) && IsWindowEnabled(h); }

static void pad_focus(HWND h) {
    if (pad_usable(h)) SetFocus(h);
}

static int is_class(HWND h, const wchar_t* cls) {
    wchar_t b[32];
    return h && GetClassNameW(h, b, 32) && !_wcsicmp(b, cls);
}

// One controller press (or a test's).
static void pad_press(WORD k) {
    HWND f = GetFocus();
    if (!g_room_shown) return;
    if (!f || GetParent(f) != g_win) f = NULL;
    if (k & (XB_UP | XB_DOWN | XB_LEFT | XB_RIGHT)) {
        int vert = (k & (XB_UP | XB_DOWN)) != 0, back = (k & (XB_UP | XB_LEFT)) != 0;
        if (vert && f == g_rm_list) {
            room_list_keys(back ? -1 : 1);
            return;
        }
        if (vert && (f == g_rm_qlist || f == g_rm_kwhy)) {  // within the list / the drop-down
            UINT get = f == g_rm_qlist ? LB_GETCURSEL : CB_GETCURSEL, set = f == g_rm_qlist ? LB_SETCURSEL : CB_SETCURSEL;
            UINT cnt = f == g_rm_qlist ? LB_GETCOUNT : CB_GETCOUNT;
            int i = (int)SendMessageW(f, get, 0, 0), n = (int)SendMessageW(f, cnt, 0, 0);
            i = i < 0 ? 0 : i + (back ? -1 : 1);
            if (i < 0) i = n - 1;
            if (i >= n) i = 0;
            SendMessageW(f, set, (WPARAM)i, 0);
            return;
        }
        {
            HWND nx = GetNextDlgTabItem(g_win, f, back);
            if (nx) SetFocus(nx);
        }
        return;
    }
    if (k & XB_A) {
        if (!f) {
            pad_focus(g_rm_start);
            pad_focus(g_rm_ready);
            return;
        }
        if (f == g_rm_qlist) {
            room_command(ID_ROOM_QLIST, 0x7FFF);
        } else if (is_class(f, L"BUTTON")) {
            SendMessageW(f, BM_CLICK, 0, 0);
        } else if (f == g_rm_edit) {  // can't type with a controller: quick messages instead
            room_command(ID_ROOM_QUICK, 0);
        } else if (f == g_rm_kwhy) {
            pad_focus(g_rm_kgo);
        } else if (f == g_rm_list) {
            pad_focus(g_rm_kick);
        }
        return;
    }
    if (k & XB_B) {
        if (g_panel != PANEL_CHAT) room_command(ID_ROOM_BACK, 0);
        return;
    }
    if (k & XB_Y) {
        if (g_rs.phase == RP_ROOM || g_rs.phase == RP_PLAYING) room_command(ID_ROOM_QUICK, 0);
        return;
    }
    if (k & XB_START) {
        if (pad_usable(g_rm_start)) SendMessageW(g_rm_start, BM_CLICK, 0, 0);
        else if (pad_usable(g_rm_ready)) SendMessageW(g_rm_ready, BM_CLICK, 0, 0);
        return;
    }
    if (k & (XB_LB | XB_RB)) {  // the main places: player list, chat box, main button
        HWND spots[3] = {g_rm_list, g_rm_edit, pad_usable(g_rm_start) ? g_rm_start : g_rm_ready};
        int at = -1;
        for (int i = 0; i < 3; i++) at = spots[i] == f ? i : at;
        for (int t = 0; t < 3; t++) {
            at = (at + ((k & XB_RB) ? 1 : 2)) % 3;
            if (at < 0) at += 3;
            if (pad_usable(spots[at])) {
                SetFocus(spots[at]);
                break;
            }
        }
    }
}

static WORD pad_token(const wchar_t* t) {
    static const struct { const wchar_t* n; WORD b; } names[] = {
        {L"up", XB_UP}, {L"down", XB_DOWN}, {L"left", XB_LEFT}, {L"right", XB_RIGHT}, {L"a", XB_A}, {L"b", XB_B},
        {L"y", XB_Y}, {L"start", XB_START}, {L"lb", XB_LB}, {L"rb", XB_RB}};
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        if (!_wcsicmp(t, names[i].n)) return names[i].b;
    }
    return 0;
}

// Every 30 ms while the launcher runs.
static void pad_tick(void) {
    WORD now_b, edge;
    DWORD now = GetTickCount();
    HWND f = GetFocus();
    pad_load();
    if (f != g_pad_focus) {  // the yellow frame follows the focus
        g_pad_focus = f;
        InvalidateRect(g_win, NULL, TRUE);
    }
    if (!g_room_shown) return;
    if (g_pad_script[0] && g_rs.phase >= RP_ROOM && now - g_room_t0 > 6000 && now - g_pad_script_t >= 400) {
        wchar_t tok[16];
        int k = 0;
        g_pad_script_t = now;
        while (g_pad_script[g_pad_script_at] && g_pad_script[g_pad_script_at] != L',' && k < 15)
            tok[k++] = g_pad_script[g_pad_script_at++];
        tok[k] = 0;
        if (g_pad_script[g_pad_script_at] == L',') g_pad_script_at++;
        if (!g_pad_script[g_pad_script_at] && !k) g_pad_script[0] = 0;  // done
        else if (pad_token(tok)) pad_press(pad_token(tok));
        return;
    }
    if (GetForegroundWindow() != g_win) {  // in the background: the controller is the game's
        g_pad_prev = 0;
        return;
    }
    now_b = pad_read();
    edge = now_b & ~g_pad_prev;
    if (edge) {
        pad_press(edge);
        g_pad_held_at = now;
        g_pad_rep_at = now + 400;
    } else if ((now_b & (XB_UP | XB_DOWN | XB_LEFT | XB_RIGHT)) && now >= g_pad_rep_at && g_pad_held_at) {
        pad_press(now_b & (XB_UP | XB_DOWN | XB_LEFT | XB_RIGHT));
        g_pad_rep_at = now + 150;
    }
    g_pad_prev = now_b;
}
