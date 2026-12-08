// The in-match overlay (Lobby v2 group 3). Included by netplay.c after matchbox.c. Room mode only (the launcher's
// games), like the boxes in matchbox.c.
//
// Small Win32 windows of the DLL's own, on their own thread, over the game window (the game window can't redraw
// while the game waits for the network, so the game itself can't show these):
//   - the corner note, top right: "Buffer 3 · ping 48 ms" (click-through);
//   - the room's chat lines, bottom left: the last 5, each fading after 8 s, plus "Waiting for Sam ..." while
//     someone holds the game up (click-through);
//   - the F6 box: type a line (Enter sends), quick messages, the four on-screen switches, and for the host the
//     buffer - / +. Esc or F6 closes it. While it's open this PC reports "nothing pressed" for its controller, so
//     typing doesn't move your character (only this PC's own report changes: safe). A controller can use it too:
//     hold Back half a second to open it, D-pad moves, A presses, B closes.
// Each PC picks its own switches (bit 0 ping, 1 buffer, 2 messages, 3 who's lagging); the launcher keeps them in
// launcher.ini and shows them in Advanced. Nothing here touches the game.
// Tests: MP3NET_TEST_F6=N opens the box N seconds into the match; MP3NET_TEST_OV_SHOW=1 shows the overlay even when
// the game isn't the window in front (test games run unfocused).
#define OV_PING 1
#define OV_BUF 2
#define OV_MSG 4
#define OV_LAG 8
#define OV_ALL 15
#define OV_LINES 5
#define OV_SHOW_MS 8000
#define OV_FADE_MS 1000
#define WM_OV_TOGGLE (WM_APP + 31)
enum { OB_EDIT = 101, OB_SEND,  // (not 1 / 2: IDOK / IDCANCEL)
       OB_LIST, OB_CHK0, OB_CHK1, OB_CHK2, OB_CHK3, OB_MINUS, OB_PLUS, OB_CLOSE };

static HANDLE g_ov_thread;
static CRITICAL_SECTION g_ov_lock;
static HWND g_ov_corner, g_ov_win[OV_LINES + 1], g_ov_box;
static HWND g_ob_title, g_ob_edit, g_ob_send, g_ob_list, g_ob_chk[4], g_ob_minus, g_ob_plus, g_ob_buf, g_ob_close,
    g_ob_note;
static HFONT g_ov_font;
// shared with the game thread (g_ov_lock)
static struct { wchar_t text[300]; int kind; DWORD at; } g_ov_l[OV_LINES];
static uint32_t g_ov_n;                // lines so far (line i at g_ov_l[i % OV_LINES])
static wchar_t g_ov_corner_text[96];
static DWORD g_test_golf[8];
static int g_test_golf_n, g_test_golf_i;
static wchar_t g_ov_wait_text[200];
static wchar_t g_ov_buf_text[96];
static char g_ov_out[ROOM_CHAT_MAX * 6 + 1];  // a line typed in the box, for the game thread to send
static volatile LONG g_ov_out_ready;
static volatile LONG g_ov_open;        // the F6 box is up
static LONG g_ov_local = OV_ALL;       // the switches when there's no room block
static int g_f6_was;
static DWORD g_ov_match_t0;
static int g_test_f6, g_test_f6_done, g_test_ov_show;
// the overlay thread's own copies (only it paints)
static wchar_t g_ovw_text[OV_LINES + 1][300];
static int g_ovw_kind[OV_LINES + 1];

static const wchar_t* QUICK_OV[] = {L"Hi!", L"Ready!", L"One minute, please.", L"Let's go!", L"Nice!", L"Good game!",
                                    L"Sorry!", L"I have to go soon."};

static int ov_typing(void) { return g_ov_open != 0; }

static int ov_flags(void) {
    if (g_room) {
        long f = g_room->overlay;
        return (f & 0x80000000L) ? (int)(f & OV_ALL) : OV_ALL;
    }
    return (int)g_ov_local;
}
static void ov_set_flags(int f) {
    if (g_room) InterlockedExchange(&g_room->overlay, (long)(0x80000000UL | (unsigned)(f & OV_ALL)));
    else InterlockedExchange(&g_ov_local, f & OV_ALL);
}

// A line of the room's chat (rm_append, any line, during the match): for the fading list.
static void ov_line(int kind, const char* name, const char* text) {
    char t[ROOM_CHAT_MAX * 6 + 64];
    wchar_t w[300];
    if (!g_room || !g_rm_playing || !g_ov_thread) return;
    if (kind == RL_CHAT) snprintf(t, sizeof t, "%s: %s", name, text);
    else snprintf(t, sizeof t, "%s", text);
    if (!MultiByteToWideChar(CP_UTF8, 0, t, -1, w, 300)) w[0] = 0;
    w[299] = 0;
    EnterCriticalSection(&g_ov_lock);
    wcscpy(g_ov_l[g_ov_n % OV_LINES].text, w);
    g_ov_l[g_ov_n % OV_LINES].kind = kind;
    g_ov_l[g_ov_n % OV_LINES].at = GetTickCount();
    g_ov_n++;
    LeaveCriticalSection(&g_ov_lock);
}

static uint32_t ov_ping_now(void) {  // host: the worst of the players' live pings; player: its own
    uint32_t p = 0;
    if (g_net == 1) {
        for (int s = 1; s < g_seats; s++) {
            uint32_t q = g_ping_live[s] ? g_ping_live[s] : g_ping[s];
            if (q > p) p = q;
        }
    } else {
        p = g_ping_live[g_seat] ? g_ping_live[g_seat] : g_ping[g_seat];
    }
    return p;
}

// Host, each frame before its report: buffer changes asked for (the test schedule, the F6 box, the launcher).
static void host_buffer_asks(uint32_t n) {
    uint32_t want = 0;
    const char* who = g_rm_name[0][0] ? g_rm_name[0] : "the host";
    LONG r;
    if (g_test_buf_n && n >= 300 && n % 300 == 0) {
        want = g_test_buf[(n / 300 - 1) % g_test_buf_n];
        who = "the test";
    }
    r = InterlockedExchange(&g_buf_req, 0);
    if (r >= 1 && r <= 20) want = (uint32_t)r;
    if (g_room) {
        long d = g_room->delay_set;
        if (g_room_dset < 0) {
            g_room_dset = d;
        } else if (d != g_room_dset) {
            g_room_dset = d;
            want = d >= 1 && d <= 20 ? (uint32_t)d : delay_for_ping(ov_ping_now());  // (0 = Auto: from the ping now)
        }
    }
    if (want) {
        g_dchg_want = want;
        snprintf(g_dchg_who, sizeof g_dchg_who, "%s", who);
    }
}

static int ov_game_in_front(void) {
    DWORD pid = 0;
    HWND f = GetForegroundWindow();
    if (!g_game_win || !IsWindow(g_game_win)) EnumWindows(find_game_window, 0);
    if (f) GetWindowThreadProcessId(f, &pid);
    if (pid != GetCurrentProcessId()) return 0;
    return g_game_win && !IsIconic(g_game_win);
}

static void ov_paint_line(HWND w, const wchar_t* text, int kind) {
    PAINTSTRUCT ps;
    RECT r;
    HDC dc = BeginPaint(w, &ps);
    HBRUSH bg = CreateSolidBrush(TH_HEAD);
    GetClientRect(w, &r);
    FillRect(dc, &r, bg);
    DeleteObject(bg);
    SetBkMode(dc, TRANSPARENT);
    SelectObject(dc, g_ov_font);
    SetTextColor(dc, kind == RL_CHAT ? TH_TEXT : kind == RL_WARN ? TH_WARN : kind == 9 ? TH_YOU : TH_TEXT2);
    r.left += 10;
    DrawTextW(dc, text, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    EndPaint(w, &ps);
}

static LRESULT CALLBACK ov_line_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_PAINT) {
        int i = (int)GetWindowLongPtrW(w, GWLP_USERDATA);
        ov_paint_line(w, g_ovw_text[i], g_ovw_kind[i]);
        return 0;
    }
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(w, m, wp, lp);
}

// One click-through window: text, colour (kind), where (x, y = top left), alpha. Hidden when text is "".
static void ov_place(HWND w, int i, const wchar_t* text, int kind, int x, int y, int alpha) {
    SIZE sz = {0, 0};
    HDC dc;
    if (!text[0] || alpha <= 0) {
        if (IsWindowVisible(w)) ShowWindow(w, SW_HIDE);
        return;
    }
    dc = GetDC(w);
    SelectObject(dc, g_ov_font);
    GetTextExtentPoint32W(dc, text, (int)wcslen(text), &sz);
    ReleaseDC(w, dc);
    if (wcscmp(g_ovw_text[i], text) || g_ovw_kind[i] != kind) {
        wcscpy(g_ovw_text[i], text);
        g_ovw_kind[i] = kind;
        SetWindowTextW(w, text);  // (tests read it)
        InvalidateRect(w, NULL, TRUE);
    }
    SetLayeredWindowAttributes(w, 0, (BYTE)alpha, LWA_ALPHA);
    win_follow(w, x, y, sz.cx + 20, 30);
}

static void ov_box_refresh(void) {
    int f = ov_flags(), host = g_net == 1;
    wchar_t b[96];
    for (int k = 0; k < 4; k++) SendMessageW(g_ob_chk[k], BM_SETCHECK, (f >> k) & 1 ? BST_CHECKED : BST_UNCHECKED, 0);
    EnterCriticalSection(&g_ov_lock);
    wcscpy(b, g_ov_buf_text);
    LeaveCriticalSection(&g_ov_lock);
    SetWindowTextW(g_ob_buf, b);
    ShowWindow(g_ob_minus, host ? SW_SHOW : SW_HIDE);
    ShowWindow(g_ob_plus, host ? SW_SHOW : SW_HIDE);
}

// Every 100 ms on the overlay thread: the windows from the shared state.
static void ov_refresh(void) {
    RECT gr = {0, 0, 640, 480};
    POINT p = {0, 0};
    wchar_t corner[96], wait[200];
    struct { wchar_t text[300]; int kind; DWORD at; } l[OV_LINES];
    uint32_t n;
    int f = ov_flags(), front = g_rm_playing && (ov_game_in_front() || (g_test_ov_show && g_game_win)), k = 0, y;
    DWORD now = GetTickCount();
    EnterCriticalSection(&g_ov_lock);
    wcscpy(corner, g_ov_corner_text);
    wcscpy(wait, g_ov_wait_text);
    memcpy(l, g_ov_l, sizeof l);
    n = g_ov_n;
    LeaveCriticalSection(&g_ov_lock);
    if (g_game_win) {
        GetClientRect(g_game_win, &gr);
        ClientToScreen(g_game_win, &p);
    }
    if (front && corner[0]) {  // top right
        SIZE sz = {0, 0};
        HDC dc = GetDC(g_ov_corner);
        SelectObject(dc, g_ov_font);
        GetTextExtentPoint32W(dc, corner, (int)wcslen(corner), &sz);
        ReleaseDC(g_ov_corner, dc);
        ov_place(g_ov_corner, OV_LINES, corner, RL_SYSTEM, p.x + gr.right - sz.cx - 20 - 12, p.y + 12, 210);
    } else {
        ov_place(g_ov_corner, OV_LINES, L"", 0, 0, 0, 0);
    }
    // bottom left, newest lowest: "Waiting for ..." then the chat lines still showing
    y = p.y + gr.bottom - 12 - 30;
    if (front && (f & OV_LAG) && wait[0]) {
        ov_place(g_ov_win[k], k, wait, 9, p.x + 12, y, 225);
        k++, y -= 34;
    }
    for (uint32_t i = n; i > 0 && k < OV_LINES && (f & OV_MSG) && front; i--) {
        const wchar_t* t = l[(i - 1) % OV_LINES].text;
        DWORD age = now - l[(i - 1) % OV_LINES].at;
        int a;
        if (n - (i - 1) > OV_LINES || age >= OV_SHOW_MS) break;
        a = age < OV_SHOW_MS - OV_FADE_MS ? 225 : (int)(225 * (OV_SHOW_MS - age) / OV_FADE_MS);
        ov_place(g_ov_win[k], k, t, l[(i - 1) % OV_LINES].kind, p.x + 12, y, a);
        k++, y -= 34;
    }
    for (; k < OV_LINES; k++) ov_place(g_ov_win[k], k, L"", 0, 0, 0, 0);
    if (g_ov_open && IsWindowVisible(g_ov_box)) ov_box_refresh();
    if (g_ov_open) {  // the F6 box stays with the game window (hidden while it is minimised, back after)
        RECT br;
        GetWindowRect(g_ov_box, &br);
        win_follow(g_ov_box, p.x + (gr.right - 480) / 2, p.y + (gr.bottom - 360) / 2, br.right - br.left,
                   br.bottom - br.top);
    }
}

static void ov_box_show(int on) {
    if (on && !IsWindowVisible(g_ov_box)) {
        RECT gr = {0, 0, 640, 480};
        POINT p = {0, 0};
        if (!g_game_win || !IsWindow(g_game_win)) EnumWindows(find_game_window, 0);
        if (g_game_win) {
            GetClientRect(g_game_win, &gr);
            ClientToScreen(g_game_win, &p);
        }
        say("frame %u: F6 box: opening\n", g_rec.frame);
        InterlockedExchange(&g_ov_open, 1);
        ov_box_refresh();
        win_follow(g_ov_box, p.x + (gr.right - 480) / 2, p.y + (gr.bottom - 360) / 2, 480, 360);
        say("frame %u: F6 box: shown\n", g_rec.frame);
        if (!g_test_f6) SetForegroundWindow(g_ov_box);  // (tests: never take the focus from the person at the PC)
        SetFocus(g_ob_edit);
        say("frame %u: the F6 box opened\n", g_rec.frame);
    } else if (!on && IsWindowVisible(g_ov_box)) {
        ShowWindow(g_ov_box, SW_HIDE);
        InterlockedExchange(&g_ov_open, 0);
        if (!g_test_f6 && g_game_win && IsWindow(g_game_win)) SetForegroundWindow(g_game_win);
        say("frame %u: the F6 box closed\n", g_rec.frame);
    }
}

static void ov_send_text(const wchar_t* w) {  // a line from the box: the game thread sends it
    char t[ROOM_CHAT_MAX * 6 + 1];
    if (!w[0]) return;
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, t, sizeof t - 1, NULL, NULL)) return;
    t[sizeof t - 1] = 0;
    if (g_ov_out_ready) return;  // (one at a time: the game thread takes it within a frame)
    memcpy(g_ov_out, t, sizeof t);
    MemoryBarrier();
    InterlockedExchange(&g_ov_out_ready, 1);
}

static void ov_buffer_step(int dir) {  // host: - / +
    uint32_t base = g_dchg_want ? g_dchg_want : (g_dchg_at && g_rec.frame < g_dchg_at) ? g_dchg_d : g_delay;
    long d = (long)base + dir;
    if (g_room && g_room->delay_set >= 1) base = (uint32_t)g_room->delay_set, d = (long)base + dir;
    if (d < 1) d = 1;
    if (d > 20) d = 20;
    if (g_room) InterlockedExchange(&g_room->delay_set, d);
    else InterlockedExchange(&g_buf_req, d);
}

static void ov_box_press(HWND f) {  // Enter (or A) on the control that has the focus
    if (f == g_ob_edit) {
        wchar_t t[ROOM_CHAT_MAX + 1];
        GetWindowTextW(g_ob_edit, t, ROOM_CHAT_MAX + 1);
        ov_send_text(t);
        SetWindowTextW(g_ob_edit, L"");
    } else if (f == g_ob_list) {
        int i = (int)SendMessageW(g_ob_list, LB_GETCURSEL, 0, 0);
        if (i >= 0 && i < (int)(sizeof QUICK_OV / sizeof *QUICK_OV)) ov_send_text(QUICK_OV[i]);
    } else if (f) {
        SendMessageW(f, BM_CLICK, 0, 0);
    }
}

static LRESULT CALLBACK ov_box_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    static HBRUSH bg;
    if (m == WM_CREATE) {
        HINSTANCE hi = GetModuleHandleA(NULL);
        static const wchar_t* sw[4] = {L"Ping", L"Buffer", L"Messages", L"Who we wait for"};
        th_dll_init();
        bg = g_th_bg;
#define OB_MK(cls, txt, st, x, y, cw, ch, id) \
    CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | (st), x, y, cw, ch, w, (HMENU)(INT_PTR)(id), hi, NULL)
        g_ob_title = OB_MK(L"STATIC", L"Chat: type, Enter sends. Esc or F6 closes.", SS_LEFT | SS_NOPREFIX, 14, 10, 450, 22, 0);
        g_ob_edit = OB_MK(L"EDIT", L"", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, 14, 38, 362, 28, OB_EDIT);
        SendMessageW(g_ob_edit, EM_LIMITTEXT, ROOM_CHAT_MAX, 0);
        g_ob_send = OB_MK(L"BUTTON", L"Send", WS_TABSTOP | BS_PUSHBUTTON, 384, 38, 80, 28, OB_SEND);
        g_ob_list = OB_MK(L"LISTBOX", L"", WS_BORDER | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, 14, 76,
                          450, 124, OB_LIST);
        for (size_t i = 0; i < sizeof QUICK_OV / sizeof *QUICK_OV; i++)
            SendMessageW(g_ob_list, LB_ADDSTRING, 0, (LPARAM)QUICK_OV[i]);
        SendMessageW(g_ob_list, LB_SETCURSEL, 0, 0);
        g_ob_note = OB_MK(L"STATIC", L"On screen:", SS_LEFTNOWORDWRAP | SS_NOPREFIX, 14, 212, 90, 22, 0);
        for (int k = 0; k < 4; k++)
            g_ob_chk[k] = OB_MK(L"BUTTON", sw[k], WS_TABSTOP | BS_AUTOCHECKBOX, k < 2 ? 112 + k * 92 : 14 + (k - 2) * 130,
                                k < 2 ? 210 : 240, k < 2 ? 86 : (k == 3 ? 180 : 120), 24, OB_CHK0 + k);
        g_ob_buf = OB_MK(L"STATIC", L"", SS_LEFT | SS_NOPREFIX, 14, 280, 300, 24, 0);
        g_ob_minus = OB_MK(L"BUTTON", L"-", WS_TABSTOP | BS_PUSHBUTTON, 320, 276, 40, 28, OB_MINUS);
        g_ob_plus = OB_MK(L"BUTTON", L"+", WS_TABSTOP | BS_PUSHBUTTON, 366, 276, 40, 28, OB_PLUS);
        g_ob_close = OB_MK(L"BUTTON", L"Close", WS_TABSTOP | BS_PUSHBUTTON, 364, 316, 100, 30, OB_CLOSE);
#undef OB_MK
        {
            HWND all[] = {g_ob_title, g_ob_edit, g_ob_send, g_ob_list, g_ob_note, g_ob_chk[0], g_ob_chk[1], g_ob_chk[2],
                          g_ob_chk[3], g_ob_buf, g_ob_minus, g_ob_plus, g_ob_close};
            for (size_t i = 0; i < sizeof all / sizeof *all; i++) {
                wchar_t cls[16];
                GetClassNameW(all[i], cls, 16);
                th_control(all[i], cls, all[i] == g_ob_send ? BS_DEFPUSHBUTTON : (DWORD)GetWindowLongW(all[i], GWL_STYLE));
                SendMessageW(all[i], WM_SETFONT, (WPARAM)g_ov_font, 0);
            }
            th_muted(g_ob_note);
            th_muted(g_ob_buf);
        }
        return 0;
    }
    if (m == WM_CTLCOLORSTATIC || m == WM_CTLCOLORBTN || m == WM_CTLCOLOREDIT || m == WM_CTLCOLORLISTBOX)
        return th_ctlcolor(m, (HDC)wp, (HWND)lp);
    if (m == WM_DRAWITEM) {
        th_draw_button((const DRAWITEMSTRUCT*)lp);
        return TRUE;
    }
    if (m == WM_ERASEBKGND) {
        RECT r;
        GetClientRect(w, &r);
        FillRect((HDC)wp, &r, bg);
        return 1;
    }
    if (m == WM_COMMAND) {
        int id = LOWORD(wp), code = HIWORD(wp);
        if (id == IDOK) ov_box_press(GetFocus());
        else if (id == IDCANCEL || id == OB_CLOSE) ov_box_show(0);
        else if (id == OB_SEND) ov_box_press(g_ob_edit);
        else if (id == OB_LIST && code == LBN_DBLCLK) ov_box_press(g_ob_list);
        else if (id >= OB_CHK0 && id <= OB_CHK3) {
            int f = ov_flags() ^ (1 << (id - OB_CHK0));
            ov_set_flags(f);
            say("frame %u: on-screen switches now %d\n", g_rec.frame, f);
        } else if (id == OB_MINUS || id == OB_PLUS) {
            ov_buffer_step(id == OB_PLUS ? 1 : -1);
        }
        return 0;
    }
    if (m == WM_CLOSE) {
        ov_box_show(0);
        return 0;
    }
    if (m == WM_OV_TOGGLE) {
        ov_box_show(wp == 2 ? !IsWindowVisible(w) : (int)wp);
        return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

// A controller (XInput, any of the 4): hold Back to open the box; in the box D-pad moves, A presses, B closes.
typedef struct { DWORD packet; WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; } OvXState;
static DWORD(WINAPI* g_xget)(DWORD, OvXState*);
static void ov_pad_tick(void) {
    static WORD was;
    static DWORD back_since;
    WORD b = 0, now_down;
    OvXState st;
    if (!g_xget) return;
    for (DWORD i = 0; i < 4; i++) {
        if (g_xget(i, &st) == 0) b |= st.buttons;
    }
    now_down = (WORD)(b & ~was);
    was = b;
    if (b & 0x0020) {  // Back
        if (!back_since) back_since = GetTickCount();
        else if (back_since != 1 && GetTickCount() - back_since >= 500 && (ov_game_in_front() || g_ov_open)) {
            ov_box_show(!IsWindowVisible(g_ov_box));
            back_since = 1;  // (once per hold)
        }
    } else {
        back_since = 0;
    }
    if (!IsWindowVisible(g_ov_box)) return;
    if (now_down & 0x0002) SetFocus(GetNextDlgTabItem(g_ov_box, GetFocus(), FALSE));  // down
    if (now_down & 0x0001) SetFocus(GetNextDlgTabItem(g_ov_box, GetFocus(), TRUE));   // up
    if ((now_down & 0x000C) && GetFocus() == g_ob_list) {  // left / right: move in the list
        int i = (int)SendMessageW(g_ob_list, LB_GETCURSEL, 0, 0) + ((now_down & 0x0008) ? 1 : -1);
        if (i >= 0 && i < (int)(sizeof QUICK_OV / sizeof *QUICK_OV)) SendMessageW(g_ob_list, LB_SETCURSEL, i, 0);
    }
    if (now_down & 0x1000) ov_box_press(GetFocus() == g_ob_edit ? g_ob_list : GetFocus());  // A
    if (now_down & 0x2000) ov_box_show(0);                                                  // B
}

static DWORD WINAPI ov_thread(LPVOID arg) {
    WNDCLASSW wc;
    MSG m;
    HINSTANCE hi = GetModuleHandleA(NULL);
    HMODULE x = LoadLibraryA("xinput1_4.dll");
    (void)arg;
    if (!x) x = LoadLibraryA("xinput9_1_0.dll");
    if (x) g_xget = (DWORD(WINAPI*)(DWORD, OvXState*))GetProcAddress(x, "XInputGetState");
    g_ov_font = CreateFontA(-17, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
    memset(&wc, 0, sizeof wc);
    wc.hInstance = hi;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpfnWndProc = ov_line_proc;
    wc.lpszClassName = L"mp3net_ovline";
    RegisterClassW(&wc);
    wc.lpfnWndProc = ov_box_proc;
    wc.lpszClassName = L"mp3net_ovbox";
    RegisterClassW(&wc);
    for (int i = 0; i <= OV_LINES; i++) {
        HWND w = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                 L"mp3net_ovline", L"", WS_POPUP, 0, 0, 10, 30, NULL, NULL, hi, NULL);
        SetWindowLongPtrW(w, GWLP_USERDATA, i);
        if (i < OV_LINES) g_ov_win[i] = w;
        else g_ov_corner = w;
    }
    g_ov_box = CreateWindowExW(WS_EX_TOOLWINDOW, L"mp3net_ovbox", L"Mario Party 3 online: chat",
                               WS_POPUP | WS_BORDER, 0, 0, 480, 360, NULL, NULL, hi, NULL);
    SetTimer(g_ov_corner, 1, 100, NULL);
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        if (m.message == WM_TIMER && m.hwnd == g_ov_corner) {
            ov_refresh();
            ov_pad_tick();
            continue;
        }
        if (g_ov_box && IsDialogMessageW(g_ov_box, &m)) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    return 0;
}

// The game thread, every frame and every turn of a wait (from match_ui_tick): F6, a typed line to send, the texts.
static void ov_game_tick(void) {
    static DWORD last;
    DWORD now = GetTickCount();
    int f6;
    if (!g_room || !g_rm_playing) return;
    if (!g_ov_thread) {
        char t[16];
        InitializeCriticalSection(&g_ov_lock);
        if (GetEnvironmentVariableA("MP3NET_TEST_F6", t, sizeof t)) g_test_f6 = atoi(t);
        if (GetEnvironmentVariableA("MP3NET_TEST_OV_SHOW", t, sizeof t)) g_test_ov_show = atoi(t);
        if (GetEnvironmentVariableA("MP3NET_TEST_GOLF", t, sizeof t)) {
            for (char* c = t; *c && g_test_golf_n < 8;) {
                g_test_golf[g_test_golf_n++] = (DWORD)strtoul(c, &c, 10);
                while (*c && (*c < '0' || *c > '9')) c++;
            }
        }
        g_ov_match_t0 = now;
        g_ov_thread = CreateThread(NULL, 0, ov_thread, NULL, 0, NULL);
    }
    {  // golf (Lobby v2 group 6): F7 in the game or the launcher's button takes control
        static int f7_was;
        int f7 = (GetAsyncKeyState(VK_F7) & 0x8000) != 0 && our_window_in_front();
        if (g_mode == MODE_GOLF && ((f7 && !f7_was) || InterlockedExchange(&g_room->golf_take, 0))) {
            say("frame %u: golf: this PC asks for control\n", g_rec.frame);
            InterlockedExchange(&g_golf_req, 1);
        }
        f7_was = f7;
        if (g_mode == MODE_GOLF && g_test_golf_i < g_test_golf_n &&
            now - g_ov_match_t0 >= g_test_golf[g_test_golf_i] * 1000) {
            g_test_golf_i++;  // (tests, MP3NET_TEST_GOLF=secs,secs: take control then)
            say("frame %u: golf: this PC asks for control (test)\n", g_rec.frame);
            InterlockedExchange(&g_golf_req, 1);
        }
    }
    f6 = (GetAsyncKeyState(VK_F6) & 0x8000) != 0 && our_window_in_front();
    if (f6 && !g_f6_was && g_ov_box) PostMessageW(g_ov_box, WM_OV_TOGGLE, 2, 0);
    g_f6_was = f6;
    if (g_test_f6 && !g_test_f6_done && now - g_ov_match_t0 >= (DWORD)g_test_f6 * 1000 && g_ov_box) {
        g_test_f6_done = 1;
        PostMessageW(g_ov_box, WM_OV_TOGGLE, 1, 0);
    }
    if (g_ov_out_ready) {  // a line typed in the box
        char t[ROOM_CHAT_MAX * 6 + 1];
        MemoryBarrier();
        memcpy(t, g_ov_out, sizeof t);
        InterlockedExchange(&g_ov_out_ready, 0);
        rm_clean(t);
        if (t[0]) {
            say("frame %u: a chat line from the F6 box (%u bytes)\n", g_rec.frame, (unsigned)strlen(t));
            if (g_net == 1) room_line(RL_CHAT, 0, g_rm_name[0], "%s", t);
            else msg_send(0, MS_CHAT, t, strlen(t));
        }
    }
    if (now - last < 200) return;
    last = now;
    {
        wchar_t corner[96] = L"", wait[200] = L"", buf[96];
        int fl = ov_flags();
        uint32_t ping = ov_ping_now(), next = g_dchg_at && g_rec.frame < g_dchg_at ? g_dchg_d : 0;
        if (fl & OV_BUF) swprintf(corner, 96, L"Buffer %u", g_delay);
        if (fl & OV_PING)
            swprintf(corner + wcslen(corner), 96 - wcslen(corner), L"%lsping %u ms", corner[0] ? L"  \x00B7  " : L"", ping);
        if (g_mode != MODE_FAIR) {  // who makes the frames now (Lobby v2 group 6)
            int mk = maker_of(g_rec.frame, NULL);
            if (mk >= 0) {
                char nm[48];
                wchar_t wn[48];
                seat_name(mk, nm, sizeof nm);
                if (!MultiByteToWideChar(CP_UTF8, 0, nm, -1, wn, 48)) wn[0] = 0;
                swprintf(corner + wcslen(corner), 96 - wcslen(corner), L"%ls%ls: %ls", corner[0] ? L"  \x00B7  " : L"",
                         g_mode == MODE_HOST ? L"Host" : L"Control", wn);
            }
        }
        if (g_pending && !g_net_dead && now - g_pend_start >= 300) {
            uint32_t m = waiting_for();
            char nm[48];
            int first = 1;
            size_t k = 0;
            k += (size_t)swprintf(wait, 200, L"Waiting for ");
            for (int s = 0; s < MAX_SEATS && k < 180; s++) {
                if (m & (1u << s)) {
                    wchar_t wn[48];
                    seat_name(s, nm, sizeof nm);
                    if (!MultiByteToWideChar(CP_UTF8, 0, nm, -1, wn, 48)) wn[0] = 0;
                    k += (size_t)swprintf(wait + k, 200 - k, L"%ls%ls", first ? L"" : L", ", wn);
                    first = 0;
                }
            }
            swprintf(wait + k, 200 - k, L" ...");
        }
        if (g_net == 1) {
            long ds = g_room->delay_set;
            if (next) swprintf(buf, 96, L"Buffer: %u (changing to %u)", g_delay, next);
            else swprintf(buf, 96, L"Buffer: %u%ls", g_delay, ds >= 1 ? L"" : L" (Auto)");
        } else {
            swprintf(buf, 96, L"Buffer: %u (the host sets it)", g_delay);
        }
        EnterCriticalSection(&g_ov_lock);
        wcscpy(g_ov_corner_text, corner);
        wcscpy(g_ov_wait_text, wait);
        wcscpy(g_ov_buf_text, buf);
        LeaveCriticalSection(&g_ov_lock);
        rm_begin();
        g_room->delay_now = g_delay;
        g_room->ping_now = ping;
        g_room->port_map = g_pmap;  // (the ports can change in the match: Lobby v2 group 5)
        g_room->mode_host = (uint32_t)g_mode;
        {
            int mk = maker_of(g_rec.frame, NULL);
            g_room->control = mk >= 0 ? (uint32_t)mk + 1 : 0;
        }
        for (int s = 0; s < ROOM_SEATS; s++) {
            if (g_room->p[s].here) pm_text(g_pmap, s, g_room->p[s].ports, 16);
        }
        rm_end();
    }
}
