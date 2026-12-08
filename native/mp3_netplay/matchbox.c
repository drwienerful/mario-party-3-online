// In-match boxes (netplay UI milestone step 3). Included by netplay.c after pop_say / pop_waiting.
//
// While the game waits for the network its window can't redraw (the game thread is held), so these are small Win32
// windows of the DLL's own, on their own thread, centred over the game window, each with one sentence and two
// buttons. Only in room mode (the launcher's games: g_room); np_test and the .bat package keep the old click-through
// note and the mod's corner note.
//   ASK_WAIT   "Waiting for Luigi ... 12 s"            Keep waiting (another minute) / End match
//   ASK_LEAVE  F8 in the game: "Leave the online match?" Keep playing / Leave
//   ASK_ENDED  "Luigi left the match."                   Close the game / Keep playing offline
// Leaving: a player tells the host (PK_BYE), the host tells everyone (the frame packets' `ended`, 11 = the host
// ended it), so nobody waits a minute for someone who left on purpose. The launcher's room page has a Leave match
// button too (cmd_leave, asked there). Closing the game from a box puts the reason in the room block, so the
// launcher shows it.
// Tests: MP3NET_TEST_WAIT=1|2 / MP3NET_TEST_ENDED=1|2 press that button 2 s after the box shows.
#define ASK_NONE 0
#define ASK_WAIT 1
#define ASK_LEAVE 2
#define ASK_ENDED 3
#define WM_ASK_UPDATE (WM_APP + 21)

static HANDLE g_ask_thread;
static HWND g_ask, g_ask_label, g_ask_b1, g_ask_b2;
static CRITICAL_SECTION g_ask_lock;
static int g_ask_kind;                  // what the box shows (ASK_NONE = hidden)
static char g_ask_text[400], g_ask_t1[48], g_ask_t2[48];  // UTF-8
static volatile LONG g_ask_answer;      // 1 / 2 = that button was pressed (for g_ask_kind)
static DWORD g_ask_shown_at;
static char g_end_text[300];            // why the match ended (UTF-8), for the box and the launcher
static DWORD g_wait_extra;              // ms added to the give-up time by Keep waiting (this wait only)
static int g_f8_was;
static int g_test_wait, g_test_ended;   // tests: the button to press

static void ask_set_text(HWND w, const char* utf8) {
    wchar_t t[400];
    if (!MultiByteToWideChar(CP_UTF8, 0, utf8, -1, t, 400)) t[0] = 0;
    SetWindowTextW(w, t);
}

static LRESULT CALLBACK ask_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    static HFONT font;
    static HBRUSH bg;
    if (msg == WM_CREATE) {
        HINSTANCE hi = GetModuleHandleA(NULL);
        font = CreateFontA(-18, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
        th_dll_init();
        bg = g_th_bg;
        g_ask_label = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX, 16, 14, 408, 80,
                                      w, NULL, hi, NULL);
        g_ask_b1 = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 16, 100, 196, 34, w,
                                   (HMENU)1, hi, NULL);
        g_ask_b2 = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 228, 100, 196, 34, w,
                                   (HMENU)2, hi, NULL);
        th_control(g_ask_b1, L"BUTTON", BS_DEFPUSHBUTTON);
        th_control(g_ask_b2, L"BUTTON", BS_PUSHBUTTON);
        SendMessageW(g_ask_label, WM_SETFONT, (WPARAM)font, 0);
        SendMessageW(g_ask_b1, WM_SETFONT, (WPARAM)font, 0);
        SendMessageW(g_ask_b2, WM_SETFONT, (WPARAM)font, 0);
        return 0;
    }
    if (msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLORBTN) return th_ctlcolor(msg, (HDC)wp, (HWND)lp);
    if (msg == WM_DRAWITEM) {
        th_draw_button((const DRAWITEMSTRUCT*)lp);
        return TRUE;
    }
    if (msg == WM_ERASEBKGND) {  // the page and a thin border
        RECT r;
        HBRUSH line = CreateSolidBrush(TH_FIELD_LINE);
        GetClientRect(w, &r);
        FillRect((HDC)wp, &r, bg);
        FrameRect((HDC)wp, &r, line);
        DeleteObject(line);
        return 1;
    }
    if (msg == WM_COMMAND && (LOWORD(wp) == 1 || LOWORD(wp) == 2)) {
        InterlockedExchange(&g_ask_answer, LOWORD(wp));
        return 0;
    }
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;  // (clicks work; the game keeps the keyboard)
    if (msg == WM_ASK_UPDATE || msg == WM_TIMER) {  // (the timer: keep with the game window)
        char text[400], t1[48], t2[48];
        int kind;
        EnterCriticalSection(&g_ask_lock);
        kind = g_ask_kind;
        memcpy(text, g_ask_text, sizeof text);
        memcpy(t1, g_ask_t1, sizeof t1);
        memcpy(t2, g_ask_t2, sizeof t2);
        LeaveCriticalSection(&g_ask_lock);
        if (kind == ASK_NONE) {
            if (IsWindowVisible(w)) ShowWindow(w, SW_HIDE);
            return 0;
        }
        if (msg == WM_ASK_UPDATE) {
            ask_set_text(g_ask_label, text);
            ask_set_text(g_ask_b1, t1);
            ask_set_text(g_ask_b2, t2);
        }
        {  // centred over the game window
            RECT gr = {0, 0, 640, 480};
            POINT p = {0, 0};
            if (!g_game_win || !IsWindow(g_game_win)) EnumWindows(find_game_window, 0);
            if (g_game_win) {
                GetClientRect(g_game_win, &gr);
                ClientToScreen(g_game_win, &p);
            }
            if (!win_follow(w, p.x + (gr.right - 440) / 2, p.y + (gr.bottom - 150) / 2, 440, 150)) return 0;
        }
        if (msg == WM_ASK_UPDATE) InvalidateRect(w, NULL, TRUE);
        return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

static DWORD WINAPI ask_thread(LPVOID arg) {
    WNDCLASSW wc;
    MSG m;
    (void)arg;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = ask_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = L"mp3net_matchbox";
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    RegisterClassW(&wc);
    g_ask = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName,
                            L"Mario Party 3 online", WS_POPUP, 0, 0, 440, 150, NULL, NULL, wc.hInstance,
                            NULL);
    if (!g_ask) return 0;
    SetTimer(g_ask, 1, 200, NULL);
    PostMessageW(g_ask, WM_ASK_UPDATE, 0, 0);
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    return 0;
}

static int g_ask_test_done;  // tests: this box's button was pressed already
// Show (or change) the box. A box of higher kind isn't replaced by a lower one (ended > leave > waiting).
static void ask_show(int kind, const char* text, const char* b1, const char* b2) {
    int changed;
    if (!g_ask_thread) {
        InitializeCriticalSection(&g_ask_lock);
        g_ask_thread = CreateThread(NULL, 0, ask_thread, NULL, 0, NULL);
    }
    EnterCriticalSection(&g_ask_lock);
    if (g_ask_kind > kind) {
        LeaveCriticalSection(&g_ask_lock);
        return;
    }
    changed = g_ask_kind != kind || strcmp(g_ask_text, text);
    if (g_ask_kind != kind) {
        InterlockedExchange(&g_ask_answer, 0);
        g_ask_shown_at = GetTickCount();
        g_ask_test_done = 0;
    }
    g_ask_kind = kind;
    snprintf(g_ask_text, sizeof g_ask_text, "%s", text);
    snprintf(g_ask_t1, sizeof g_ask_t1, "%s", b1);
    snprintf(g_ask_t2, sizeof g_ask_t2, "%s", b2);
    LeaveCriticalSection(&g_ask_lock);
    if (changed && g_ask) PostMessageW(g_ask, WM_ASK_UPDATE, 0, 0);
}
static void ask_hide(int kind) {  // hides the box if it shows this kind
    if (!g_ask_thread) return;
    EnterCriticalSection(&g_ask_lock);
    if (g_ask_kind != kind) {
        LeaveCriticalSection(&g_ask_lock);
        return;
    }
    g_ask_kind = ASK_NONE;
    InterlockedExchange(&g_ask_answer, 0);
    LeaveCriticalSection(&g_ask_lock);
    if (g_ask) PostMessageW(g_ask, WM_ASK_UPDATE, 0, 0);
}
// The button pressed in a box of this kind (0 = none yet). Tests press theirs 2 s after it shows.
static int ask_take(int kind, int test_button) {
    int a = 0;
    if (!g_ask_thread) return 0;
    EnterCriticalSection(&g_ask_lock);
    if (g_ask_kind == kind) {
        a = (int)InterlockedExchange(&g_ask_answer, 0);
        if (!a && test_button && !g_ask_test_done && GetTickCount() - g_ask_shown_at > 2000) {
            a = test_button;  // (once per box, as a person presses once)
            g_ask_test_done = 1;
        }
    }
    LeaveCriticalSection(&g_ask_lock);
    if (a) say("frame %u: box %d: button %d (%s)\n", g_rec.frame, kind, a, test_button && a == test_button ? "test" : "player");
    return a;
}

// A player's name, for the boxes (the room's names; "Player N" / "the host" if none).
static void seat_name(int s, char* out, size_t cap) {
    const char* n = g_net == 1 ? g_rm_name[s] : g_rm_wire.p[s].name;
    if (n[0]) snprintf(out, cap, "%s", n);
    else if (s == 0) snprintf(out, cap, "The host");
    else snprintf(out, cap, "Player %d", s + 1);
}

// While waiting in a match (room mode): after 3 s the box with the names; its buttons. 1 = we ended it (End match).
static int match_waiting(DWORD secs) {
    char text[300], nm[48];
    uint32_t m = waiting_for();
    int n = 0, first = 1, a;
    if (secs < 3) return 0;  // (until then the overlay says whom we wait for: overlay.c, "who's lagging")
    if (g_pop_text[0]) pop_say("");
    n = snprintf(text, sizeof text, "Waiting for ");
    for (int s = 0; s < MAX_SEATS && n < (int)sizeof text; s++) {
        if (m & (1u << s)) {
            seat_name(s, nm, sizeof nm);
            n += snprintf(text + n, sizeof text - n, "%s%s", first ? "" : ", ", nm);
            first = 0;
        }
    }
    if (n < (int)sizeof text)
        snprintf(text + n, sizeof text - n, " ...  %lu s\nThe match ends by itself at %lu s if nobody answers.",
                 (unsigned long)secs, (unsigned long)((g_give_up + g_wait_extra) / 1000));
    ask_show(ASK_WAIT, text, "Keep waiting", "End match");
    a = ask_take(ASK_WAIT, g_test_wait);
    if (a == 1) {
        g_wait_extra += g_give_up;  // another minute
        say("frame %u: Keep waiting: the match ends at %lu s now\n", g_rec.frame, (unsigned long)((g_give_up + g_wait_extra) / 1000));
    } else if (a == 2) {
        int s = 0;
        while (s < MAX_SEATS - 1 && !(m & (1u << s))) s++;
        g_end_kind = END_CHOSEN;
        g_ended = (uint32_t)s + 1;
        say("frame %u: End match pressed (waiting for seat %d)\n", g_rec.frame, s);
        if (g_net == 2) {  // (the host may still be there: tell it)
            NetHead h;
            head_init(&h, PK_BYE, (uint32_t)g_seat);
            for (int k = 0; k < 3; k++) net_send(0, &h, NULL, 0);
        }
        ask_hide(ASK_WAIT);
        return 1;
    }
    return 0;
}
static void match_wait_over(void) {  // the wait ended (the frame came)
    g_wait_extra = 0;
    ask_hide(ASK_WAIT);
}

// The match ended (net_end): why, in one sentence; the box (room mode) and the launcher's room page.
static void match_ended_say(void) {
    char nm[48];
    int s = g_ended >= 1 && g_ended <= MAX_SEATS ? (int)g_ended - 1 : -1;
    if (s >= 0) seat_name(s, nm, sizeof nm);
    if (g_ended == ENDED_HOST) snprintf(g_end_text, sizeof g_end_text, "The host ended the match.");
    else if (s < 0) snprintf(g_end_text, sizeof g_end_text, "The online match has ended.");
    else if (g_end_kind == END_CHOSEN) snprintf(g_end_text, sizeof g_end_text, "You ended the match: %s wasn't answering.", nm);
    else if (g_end_kind == END_BYE) snprintf(g_end_text, sizeof g_end_text, "%s left the match.", nm);
    else if (s == 0) snprintf(g_end_text, sizeof g_end_text, "The host stopped answering, so the match ended.");
    else if (g_net == 1) snprintf(g_end_text, sizeof g_end_text, "%s stopped answering, so the match ended.", nm);
    else snprintf(g_end_text, sizeof g_end_text, "%s left the match.", nm);
    say("frame %u: %s\n", g_rec.frame, g_end_text);
    if (!g_room) return;
    {
        char t[400];
        snprintf(t, sizeof t, "%s\nYou can keep playing on this PC (offline), or close the game.", g_end_text);
        ask_show(ASK_ENDED, t, "Close the game", "Keep playing offline");
        snprintf(t, sizeof t, "%s You're playing offline now: close the game when you're done.", g_end_text);
        rm_begin();
        rm_w(g_room->status, 400, t);
        rm_end();
    }
}

// Leave the match now (F8 -> Leave, or the launcher's Leave match): tell the others, close the game.
static void match_leave(void) {
    say("frame %u: leaving the online match\n", g_rec.frame);
    if (!g_net_dead) {
        if (g_net == 1) {
            g_ended = ENDED_HOST;
            for (int k = 0; k < 5; k++) {
                net_send_all();
                Sleep(10);
            }
        } else {
            NetHead h;
            head_init(&h, PK_BYE, (uint32_t)g_seat);
            for (int k = 0; k < 5; k++) {
                net_send(0, &h, NULL, 0);
                Sleep(10);
            }
        }
    }
    room_end_say(g_net_dead && g_end_text[0] ? g_end_text : "You left the match.");
    room_quit("left the match");
}

static int our_window_in_front(void) {
    DWORD pid = 0;
    HWND f = GetForegroundWindow();
    if (f) GetWindowThreadProcessId(f, &pid);
    return pid == GetCurrentProcessId();
}

// Every frame and every turn of a wait (room mode, in a match): F8, the launcher's Leave match, the boxes' buttons.
static void ov_game_tick(void);  // (overlay.c: F6, the in-match overlay)
static void match_ui_tick(void) {
    int f8, a;
    if (!g_room || !g_rm_playing) return;
    ov_game_tick();
    f8 = (GetAsyncKeyState(VK_F8) & 0x8000) != 0 && our_window_in_front();
    if (f8 && !g_f8_was) {
        if (!g_net_dead) ask_show(ASK_LEAVE, "Leave the online match?\nThe others can't go on without you.", "Keep playing", "Leave");
        else ask_show(ASK_ENDED, g_end_text, "Close the game", "Keep playing offline");
    }
    g_f8_was = f8;
    if (InterlockedExchange(&g_room->cmd_leave, 0)) match_leave();  // (the launcher asked already)
    a = ask_take(ASK_LEAVE, 0);
    if (a == 1) ask_hide(ASK_LEAVE);
    if (a == 2) match_leave();
    a = ask_take(ASK_ENDED, g_test_ended);
    if (a == 1) {
        room_end_say(g_end_text);
        room_quit("closed after the match ended");
    }
    if (a == 2) ask_hide(ASK_ENDED);
}

static void match_ui_setup(void) {
    char t[8];
    if (GetEnvironmentVariableA("MP3NET_TEST_WAIT", t, sizeof t)) g_test_wait = atoi(t);
    if (GetEnvironmentVariableA("MP3NET_TEST_ENDED", t, sizeof t)) g_test_ended = atoi(t);
}
