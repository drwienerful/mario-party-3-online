// The room screen of the launcher (netplay UI milestone step 1). Included by launcher.c.
//
// While an online game runs, the launcher's window shows the room instead of the Host / Join page: the room code
// with Copy, the players (name, ping, mods, ready), one sentence on what's happening, and the buttons (host: Start
// match, Remove player, Close room, Manual codes; player: Ready, Leave room; the mods question: Yes / No). The game's
// netplay DLL fills the shared block (../mp3_netplay/room_shared.h) and reads the buttons from it; the launcher reads
// it 10 times a second.
#include "../mp3_netplay/room_shared.h"

enum { ID_ROOM_COPY = 40, ID_ROOM_MANUAL, ID_ROOM_START, ID_ROOM_KICK, ID_ROOM_LEAVE, ID_ROOM_READY, ID_ROOM_YES,
       ID_ROOM_NO };
#define ROOM_TIMER 7
#define GET_Y_LPARAM_(lp) ((int)(short)HIWORD(lp))

static HANDLE g_room_map;
static RoomShm* g_room;      // the shared block (lives as long as the launcher)
static RoomShm g_rs;         // the last good copy of it
static int g_rs_ok;          // g_rs holds something
static int g_room_shown;     // the room page is up
static int g_room_sel = -1;  // host: the selected player row (seat), for Remove player
static int g_room_front;     // the launcher was brought to the front once after the game opened
static DWORD g_room_t0;
static int g_auto_room;      // tests (--host N --start): Start match when N are in
static int g_auto_ready;     // tests (--ready): a player presses Ready at once
static wchar_t g_room_last_code[64];  // player: the code joined with (a restart after getting mods rejoins it)
static HWND g_rm_title, g_rm_code_lbl, g_rm_code, g_rm_copy, g_rm_manual, g_rm_list, g_rm_status, g_rm_start,
    g_rm_kick, g_rm_leave, g_rm_ready, g_rm_q, g_rm_yes, g_rm_no, g_rm_hint;
static HFONT g_font_mono, g_font_list, g_font_list_b;

static void room_make_block(void) {
    wchar_t name[64];
    swprintf(name, 64, L"Local\\mp3online-room-%lu", (unsigned long)GetCurrentProcessId());
    g_room_map = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(RoomShm), name);
    if (g_room_map) g_room = (RoomShm*)MapViewOfFile(g_room_map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(RoomShm));
}

// Before each online start: a clean block, and the game told where it is (MP3NET_ROOM) and the player's name.
static void room_reset(const wchar_t* player_name) {
    wchar_t name[64];
    if (!g_room) return;
    memset(g_room, 0, sizeof *g_room);
    g_room->magic = ROOM_MAGIC;
    g_room->version = ROOM_VERSION;
    g_rs_ok = 0;
    g_room_sel = -1;
    g_room_front = 0;
    g_room_t0 = GetTickCount();
    swprintf(name, 64, L"Local\\mp3online-room-%lu", (unsigned long)GetCurrentProcessId());
    SetEnvironmentVariableW(L"MP3NET_ROOM", name);
    SetEnvironmentVariableW(L"MP3NET_NAME", player_name);
}

static int room_read(void) {  // 1 = g_rs now holds the newest consistent copy
    static RoomShm tmp;
    if (!g_room) return 0;
    for (int tries = 0; tries < 20; tries++) {
        long a = g_room->seq;
        if (a & 1) {
            Sleep(0);
            continue;
        }
        MemoryBarrier();
        memcpy(&tmp, (const void*)g_room, sizeof tmp);
        MemoryBarrier();
        if (g_room->seq == a) {
            g_rs = tmp;
            g_rs_ok = 1;
            return 1;
        }
    }
    return 0;
}

static const wchar_t* mods_word(uint32_t m) {
    switch (m) {
    case RM_SAME: return L"same";
    case RM_DIFFER: return L"different";
    case RM_GETTING: return L"getting";
    case RM_RESTART: return L"restarting";
    case RM_SAID_NO: return L"said No";
    case RM_HOST: return L"host";
    default: return L"checking";
    }
}

// ---- the player list (drawn here: a dark panel like the game's menus) ----
#define LIST_ROW 34
#define LIST_HEAD 30
static const int LIST_COL[] = {14, 52, 290, 370, 466};  // # | Name | Ping | Mods | Ready (logical px)

static LRESULT CALLBACK list_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        RECT r, rr;
        HDC dc = BeginPaint(w, &ps);
        HBRUSH bg = CreateSolidBrush(RGB(22, 26, 44)), row = CreateSolidBrush(RGB(32, 38, 62)),
               sel = CreateSolidBrush(RGB(70, 62, 20));
        GetClientRect(w, &r);
        FillRect(dc, &r, bg);
        SetBkMode(dc, TRANSPARENT);
        SelectObject(dc, g_font_list_b);
        SetTextColor(dc, RGB(150, 160, 200));
        {
            static const wchar_t* head[] = {L"#", L"Name", L"Ping", L"Mods", L"Ready"};
            for (int c = 0; c < 5; c++) {
                rr.left = S(LIST_COL[c]);
                rr.top = S(6);
                rr.right = r.right;
                rr.bottom = S(LIST_HEAD);
                DrawTextW(dc, head[c], -1, &rr, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
            }
        }
        for (int s = 0; s < ROOM_SEATS; s++) {
            const RoomPlayer* p = &g_rs.p[s];
            wchar_t t[96];
            int y = S(LIST_HEAD + s * LIST_ROW);
            rr.left = S(6);
            rr.right = r.right - S(6);
            rr.top = y + S(2);
            rr.bottom = y + S(LIST_ROW) - S(2);
            FillRect(dc, &rr, (s == g_room_sel && p->here) ? sel : row);
            rr.top = y + S(8);
            rr.bottom = y + S(LIST_ROW);
            SelectObject(dc, g_font_list_b);
            SetTextColor(dc, RGB(255, 214, 90));
            swprintf(t, 96, L"%d", s + 1);
            rr.left = S(LIST_COL[0]);
            DrawTextW(dc, t, -1, &rr, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
            SelectObject(dc, g_font_list);
            if (!g_rs_ok || !p->here) {
                SetTextColor(dc, RGB(110, 116, 140));
                rr.left = S(LIST_COL[1]);
                DrawTextW(dc, L"(free)", -1, &rr, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
                continue;
            }
            SetTextColor(dc, RGB(255, 255, 255));
            swprintf(t, 96, L"%ls%ls%ls", p->name[0] ? p->name : L"joining ...", s == 0 ? L"  (host)" : L"",
                     p->you ? L"  (you)" : L"");
            rr.left = S(LIST_COL[1]);
            DrawTextW(dc, t, -1, &rr, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
            SetTextColor(dc, RGB(200, 206, 230));
            if (p->ping) swprintf(t, 96, L"%u ms", p->ping);
            else wcscpy(t, L"-");
            rr.left = S(LIST_COL[2]);
            DrawTextW(dc, t, -1, &rr, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
            SetTextColor(dc, p->mods == RM_DIFFER || p->mods == RM_SAID_NO ? RGB(255, 120, 110) : RGB(200, 206, 230));
            rr.left = S(LIST_COL[3]);
            DrawTextW(dc, mods_word(p->mods), -1, &rr, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
            SelectObject(dc, g_font_list_b);
            SetTextColor(dc, p->ready ? RGB(110, 230, 120) : RGB(110, 116, 140));
            rr.left = S(LIST_COL[4]);
            DrawTextW(dc, p->ready ? L"READY" : L"-", -1, &rr, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
        }
        DeleteObject(bg);
        DeleteObject(row);
        DeleteObject(sel);
        EndPaint(w, &ps);
        return 0;
    }
    if (m == WM_LBUTTONDOWN && g_rs.host) {  // host: pick a player (for Remove player)
        int s = (GET_Y_LPARAM_(lp) - S(LIST_HEAD)) / S(LIST_ROW);
        g_room_sel = s >= 1 && s < ROOM_SEATS && g_rs.p[s].here ? s : -1;
        InvalidateRect(w, NULL, FALSE);
        PostMessageW(GetParent(w), WM_TIMER, ROOM_TIMER, 1);
        return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

static void room_build(HINSTANCE inst) {
    WNDCLASSW wc;
    LOGFONTW lf;
    memset(&lf, 0, sizeof lf);
    lf.lfHeight = -MulDiv(13, g_dpi, 72);
    lf.lfWeight = FW_SEMIBOLD;
    wcscpy(lf.lfFaceName, L"Consolas");
    g_font_mono = CreateFontIndirectW(&lf);
    lf.lfHeight = -MulDiv(11, g_dpi, 72);
    lf.lfWeight = FW_NORMAL;
    wcscpy(lf.lfFaceName, L"Segoe UI");
    g_font_list = CreateFontIndirectW(&lf);
    lf.lfWeight = FW_BOLD;
    g_font_list_b = CreateFontIndirectW(&lf);
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = list_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.lpszClassName = L"mp3online_players";
    RegisterClassW(&wc);

    g_rm_title = mk(L"STATIC", L"", 0, 16, 12, 548, 30, 0);
    SendMessageW(g_rm_title, WM_SETFONT, (WPARAM)g_font_big, 0);
    g_rm_code_lbl = mk(L"STATIC", L"Room code:", 0, 16, 56, 90, 22, 0);
    g_rm_code = mk(L"EDIT", L"", ES_READONLY | ES_AUTOHSCROLL, 100, 53, 296, 26, 0);
    SendMessageW(g_rm_code, WM_SETFONT, (WPARAM)g_font_mono, 0);
    g_rm_copy = mk(L"BUTTON", L"Copy", WS_TABSTOP, 402, 52, 64, 28, ID_ROOM_COPY);
    g_rm_manual = mk(L"BUTTON", L"Manual codes", WS_TABSTOP, 472, 52, 92, 28, ID_ROOM_MANUAL);
    g_rm_list = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD | WS_VISIBLE, S(16), S(92), S(548),
                                S(LIST_HEAD + ROOM_SEATS * LIST_ROW + 6), g_win, NULL, inst, NULL);
    g_rm_status = mk(L"STATIC", L"", SS_LEFT, 16, 270, 548, 52, 0);
    SendMessageW(g_rm_status, WM_SETFONT, (WPARAM)g_font_list_b, 0);
    g_rm_start = mk(L"BUTTON", L"Start match", BS_DEFPUSHBUTTON | WS_TABSTOP, 16, 330, 150, 36, ID_ROOM_START);
    SendMessageW(g_rm_start, WM_SETFONT, (WPARAM)g_font_big, 0);
    g_rm_ready = mk(L"BUTTON", L"I'm ready", BS_DEFPUSHBUTTON | WS_TABSTOP, 16, 330, 150, 36, ID_ROOM_READY);
    SendMessageW(g_rm_ready, WM_SETFONT, (WPARAM)g_font_big, 0);
    g_rm_kick = mk(L"BUTTON", L"Remove player", WS_TABSTOP, 180, 336, 130, 28, ID_ROOM_KICK);
    g_rm_leave = mk(L"BUTTON", L"Leave room", WS_TABSTOP, 434, 336, 130, 28, ID_ROOM_LEAVE);
    g_rm_hint = mk(L"STATIC", L"", SS_LEFT, 16, 376, 548, 64, 0);
    g_rm_q = mk(L"STATIC", L"", SS_LEFT, 16, 92, 548, 228, 0);
    g_rm_yes = mk(L"BUTTON", L"Yes, get them", BS_DEFPUSHBUTTON | WS_TABSTOP, 16, 330, 150, 36, ID_ROOM_YES);
    g_rm_no = mk(L"BUTTON", L"No, leave the room", WS_TABSTOP, 180, 336, 160, 28, ID_ROOM_NO);
}

static HWND g_door[32];  // the Host / Join page's controls (hidden while the room is up)
static int g_ndoor;

static void room_show(int on) {
    HWND all[] = {g_rm_title, g_rm_code_lbl, g_rm_code, g_rm_copy, g_rm_manual, g_rm_list, g_rm_status, g_rm_start,
                  g_rm_kick, g_rm_leave, g_rm_ready, g_rm_q, g_rm_yes, g_rm_no, g_rm_hint};
    g_room_shown = on;
    for (size_t i = 0; i < sizeof all / sizeof *all; i++) ShowWindow(all[i], SW_HIDE);
    for (int i = 0; i < g_ndoor; i++) ShowWindow(g_door[i], on ? SW_HIDE : SW_SHOW);
    {  // the update row: hidden while the room is up, back afterwards if an update was offered
        static int upd_was;
        if (on) {
            upd_was = IsWindowVisible(g_update);
            ShowWindow(g_update, SW_HIDE);
            ShowWindow(g_update_lbl, SW_HIDE);
            ShowWindow(g_player, SW_HIDE);
            ShowWindow(g_lbl_player, SW_HIDE);
            SetWindowTextW(g_rm_copy, L"Copy");
        } else if (upd_was) {
            ShowWindow(g_update, SW_SHOW);
            ShowWindow(g_update_lbl, SW_SHOW);
        }
    }
    if (on) SetTimer(g_win, ROOM_TIMER, 100, NULL);
    else KillTimer(g_win, ROOM_TIMER);
    if (!on) show_player_row();
}

static void set_text_if(HWND h, const wchar_t* t) {  // (no flicker: only when it changed)
    wchar_t now[1300];
    GetWindowTextW(h, now, 1300);
    if (wcscmp(now, t)) SetWindowTextW(h, t);
}
static void show_if(HWND h, int on) {
    if (!!IsWindowVisible(h) != !!on) ShowWindow(h, on ? SW_SHOW : SW_HIDE);
}

static BOOL CALLBACK game_win_cb(HWND w, LPARAM lp) {
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid == (DWORD)lp && IsWindowVisible(w) && GetWindow(w, GW_OWNER) == NULL) {
        SetForegroundWindow(w);
        return FALSE;
    }
    return TRUE;
}

// Every 100 ms while the room is up: the block -> the page.
static void room_tick(void) {
    static RoomShm last;
    static int last_ok, last_sel = -2, was_playing;
    int asking, host, playing;
    wchar_t t[600];
    if (!room_read()) return;
    host = (int)g_rs.host;
    asking = g_rs.phase == RP_MODS_ASK;
    playing = g_rs.phase == RP_PLAYING;
    // once, soon after the game window opened: the launcher in front again (the room is here, not in the game)
    if (!g_room_front && !g_auto_start && GetTickCount() - g_room_t0 > 1500 && g_rs.phase < RP_PLAYING) {
        g_room_front = 1;
        SetForegroundWindow(g_win);
    }
    if (playing && !was_playing && !g_auto_start && g_game) {  // the match is on: the game window in front
        EnumWindows(game_win_cb, (LPARAM)GetProcessId(g_game));
    }
    was_playing = playing;
    // tests: --start answers by itself
    if (g_auto_start && g_auto_room && host && g_rs.can_start && !g_room->cmd_start) {
        int n = 0;
        for (int s = 0; s < ROOM_SEATS; s++) n += g_rs.p[s].here != 0;
        if (n >= g_auto_room) InterlockedExchange(&g_room->cmd_start, 1);
    }
    if (g_auto_ready && !host && g_rs.phase == RP_ROOM && !g_room->ready) InterlockedExchange(&g_room->ready, 1);
    {  // (tests: Yes to the mods question after 4 s, so it can be seen)
        static DWORD ask_seen;
        if (!asking) ask_seen = 0;
        else if (!ask_seen) ask_seen = GetTickCount();
        if (g_auto_start && g_auto_yes && asking && !g_room->mods_answer && GetTickCount() - ask_seen > 4000)
            InterlockedExchange(&g_room->mods_answer, 1);
    }
    if (last_ok && !memcmp(&last, &g_rs, sizeof last) && last_sel == g_room_sel) return;
    last = g_rs;
    last_ok = 1;
    last_sel = g_room_sel;
    if (host) {
        set_text_if(g_rm_title, L"Your room");
    } else {
        swprintf(t, 600, L"%ls's room", g_rs.p[0].here && g_rs.p[0].name[0] ? g_rs.p[0].name : L"The host");
        set_text_if(g_rm_title, g_rs.phase == RP_CONNECTING ? L"Joining a room" : t);
    }
    set_text_if(g_rm_status, g_rs.status);
    show_if(g_rm_title, 1);
    show_if(g_rm_status, 1);
    show_if(g_rm_code_lbl, host);
    show_if(g_rm_code, host);
    show_if(g_rm_copy, host);
    show_if(g_rm_manual, host && g_rs.phase == RP_ROOM);
    set_text_if(g_rm_code, g_rs.code[0] ? g_rs.code : L"(making it ...)");
    EnableWindow(g_rm_copy, g_rs.code[0] != 0);
    show_if(g_rm_list, !asking);
    show_if(g_rm_q, asking);
    show_if(g_rm_yes, asking);
    show_if(g_rm_no, asking);
    if (asking) {
        set_text_if(g_rm_q, g_rs.question);
        set_text_if(g_rm_status, L"Get the host's mods? (Yours are kept as a backup.)");
    }
    show_if(g_rm_start, host && !playing);
    EnableWindow(g_rm_start, g_rs.can_start);
    show_if(g_rm_kick, host && !playing);
    EnableWindow(g_rm_kick, g_room_sel >= 1 && g_rs.p[g_room_sel].here);
    show_if(g_rm_ready, !host && !asking && !playing && g_rs.phase == RP_ROOM);
    set_text_if(g_rm_ready, g_room->ready ? L"Not ready" : L"I'm ready");
    show_if(g_rm_leave, !asking);
    set_text_if(g_rm_leave, playing ? L"Leave match" : host ? L"Close room" : L"Leave room");
    show_if(g_rm_hint, !asking);
    if (playing) {
        swprintf(t, 600, L"%u players. The match is on: play in the game window. To leave the match, press F8 in "
                         L"the game (or Leave match here): it ends for everyone.", g_rs.players);
        set_text_if(g_rm_hint, t);
    } else if (host) {
        set_text_if(g_rm_hint, L"Players join with the room code (Join a game, paste it, Join room). The match "
                               L"starts when you press Start match: everyone in the room plays (2 to 4). To remove "
                               L"someone, click their row, then Remove player.");
    } else {
        set_text_if(g_rm_hint, L"The host starts the match once everyone is ready. The game window stays dark until "
                               L"then.");
    }
    InvalidateRect(g_rm_list, NULL, FALSE);
}

static void room_copy_code(void) {
    HGLOBAL g;
    size_t n = (wcslen(g_rs.code) + 1) * sizeof(wchar_t);
    if (!g_rs.code[0] || !OpenClipboard(g_win)) return;
    EmptyClipboard();
    if ((g = GlobalAlloc(GMEM_MOVEABLE, n))) {
        memcpy(GlobalLock(g), g_rs.code, n);
        GlobalUnlock(g);
        SetClipboardData(CF_UNICODETEXT, g);
    }
    CloseClipboard();
    SetWindowTextW(g_rm_copy, L"Copied");
}

// The room page's buttons. 1 = it was one of them.
static int room_command(int id) {
    wchar_t t[200];
    if (!g_room) return 0;
    switch (id) {
    case ID_ROOM_COPY:
        room_copy_code();
        return 1;
    case ID_ROOM_MANUAL:
        InterlockedExchange(&g_room->cmd_manual, 1);
        return 1;
    case ID_ROOM_START:
        if (g_rs.can_start) InterlockedExchange(&g_room->cmd_start, 1);
        return 1;
    case ID_ROOM_KICK:
        if (g_room_sel < 1 || !g_rs.p[g_room_sel].here) return 1;
        swprintf(t, 200, L"Remove %ls from the room? They can't join this room again.",
                 g_rs.p[g_room_sel].name[0] ? g_rs.p[g_room_sel].name : L"this player");
        if (ask_yes(t)) InterlockedExchange(&g_room->cmd_kick, g_room_sel + 1);
        g_room_sel = -1;
        return 1;
    case ID_ROOM_LEAVE:
        if (g_rs.phase == RP_PLAYING) {
            if (ask_yes(L"Leave the online match? The others can't go on without you.")) InterlockedExchange(&g_room->cmd_leave, 1);
            return 1;
        }
        if (g_rs.host && !ask_yes(L"Close the room? Everyone in it is sent back to the start.")) return 1;
        InterlockedExchange(&g_room->cmd_leave, 1);
        return 1;
    case ID_ROOM_READY:
        InterlockedExchange(&g_room->ready, !g_room->ready);
        return 1;
    case ID_ROOM_YES:
        InterlockedExchange(&g_room->mods_answer, 1);
        return 1;
    case ID_ROOM_NO:
        InterlockedExchange(&g_room->mods_answer, 2);
        return 1;
    }
    return 0;
}
