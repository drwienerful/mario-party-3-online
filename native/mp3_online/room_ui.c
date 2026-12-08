// The room screen of the launcher (netplay UI milestone step 1; Lobby v2 group 1). Included by launcher.c.
//
// While an online game runs, the launcher's window grows and shows the room instead of the Host / Join page:
//   - the room code with Copy (host), Advanced (host: this PC's addresses, the network port, the router forward,
//     manual codes);
//   - the players: #, name, ports, ping, game (same / different / getting mods ...), version, Ready;
//   - one sentence on what's happening;
//   - the room's chat (typed lines, quick messages, and the room's own lines: joined, left, removed, differs);
//   - the buttons: host Start match / Remove player (with a reason) / Check games / Close room; player I'm ready /
//     Game check / Leave room; the mods question Yes / No;
//   - the buffer (Lobby v2 group 3): host Auto (with the pick from the worst ping) or a number, - / +, changeable
//     during the match too (every game switches on the same frame); players see the host's;
//   - Advanced: the on-screen switches for the match (ping, buffer, messages, who's lagging), for everyone;
//   - Check games (Lobby v2 group 2): a table in place of the list and the chat: rows = what must match (game program,
//     ROM, each mod, each game option, the save), columns = the players; green = the same as the host's, red =
//     different (how), grey = being checked. The host's Check again has every PC look at its files again.
// The game's netplay DLL fills the shared block (../mp3_netplay/room_shared.h) and reads the buttons from it; the
// launcher reads it 10 times a second. Everything works with the mouse, the keyboard (Tab, Enter) or a controller
// (pad.c): the control that has the focus gets a yellow frame.
#include "../mp3_netplay/room_shared.h"

enum { ID_ROOM_COPY = 40, ID_ROOM_MANUAL, ID_ROOM_START, ID_ROOM_KICK, ID_ROOM_LEAVE, ID_ROOM_READY, ID_ROOM_YES,
       ID_ROOM_NO, ID_ROOM_ADV, ID_ROOM_CHATEDIT, ID_ROOM_SEND, ID_ROOM_QUICK, ID_ROOM_QLIST, ID_ROOM_BACK,
       ID_ROOM_KICK_GO, ID_ROOM_KICK_WHY, ID_ROOM_COPY_LOCAL, ID_ROOM_COPY_EXT, ID_ROOM_PORT, ID_ROOM_UPNP,
       ID_ROOM_CHECK, ID_ROOM_RECHECK, ID_ROOM_BAUTO, ID_ROOM_BMINUS, ID_ROOM_BPLUS, ID_ROOM_OV0, ID_ROOM_OV1,
       ID_ROOM_OV2, ID_ROOM_OV3, ID_ROOM_SAVE, ID_ROOM_REPLAY, ID_ROOM_PORT0, ID_ROOM_PORT1, ID_ROOM_PORT2,
       ID_ROOM_PORT3, ID_ROOM_PAUTO, ID_ROOM_PORTS, ID_ROOM_MODE, ID_ROOM_GTAKE, ID_ROOM_GGIVE,
       ID_ROOM_RESTART };
#define ROOM_TIMER 7
#define GET_Y_LPARAM_(lp) ((int)(short)HIWORD(lp))
#define DOOR_W 580  // the window's size: Host / Join page
#define DOOR_H 470
#define ROOM_W 780  // ... room page
#define ROOM_H (668 + LIST_DY)
#define LIST_DY 72  // the player list has 8 rows (Lobby v2 group 5): it's this much taller than with 4, and what is
                    // below it moved down (room_build: g_mk_dy)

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
static HWND g_rm_title, g_rm_code_lbl, g_rm_code, g_rm_copy, g_rm_list, g_rm_status, g_rm_start, g_rm_kick,
    g_rm_leave, g_rm_ready, g_rm_q, g_rm_yes, g_rm_no, g_rm_hint, g_rm_adv;
static HWND g_rm_chat, g_rm_edit, g_rm_send, g_rm_quick, g_rm_qlist;  // chat
static HWND g_rm_back, g_rm_panel_t;                                  // any panel: Back, its title
static HWND g_rm_kwhy, g_rm_kgo;                                      // Remove player: reason, Remove
static HWND g_rm_check, g_rm_ctable, g_rm_recheck, g_rm_cback;         // Check games: button, table, Check again, Back
static DWORD g_recheck_at;                                            // when Check again was pressed
static HWND g_adv_l1, g_adv_local, g_adv_cl, g_adv_l2, g_adv_ext, g_adv_ce, g_adv_l3, g_adv_port, g_adv_upnp,
    g_adv_router, g_adv_manual, g_adv_note;                           // Advanced
static HFONT g_font_mono, g_font_list, g_font_list_b;
static HWND g_rm_blbl, g_rm_bauto, g_rm_bminus, g_rm_bval, g_rm_bplus, g_rm_bnote, g_rm_binfo;  // the buffer row
static HWND g_ov_lbl, g_ov_chk[4];                                                            // Advanced: on screen
static int g_buf_set;     // host: 0 = Auto, 1-20 frames (launcher.ini "buffer")
static int g_ov_flags = 15;  // on-screen switches (launcher.ini "overlay"): bit 0 ping, 1 buffer, 2 messages, 3 lagging
// Lobby v2 group 4: the save everyone plays on (host; launcher.ini "save" = SAVE_*) and keeping a replay (everyone;
// launcher.ini "replay", on by default)
static HWND g_rm_slbl, g_rm_save, g_rm_replay;  // (g_save_set, g_keep_replay: launcher.c)
static const wchar_t* SAVE_CHOICES[3] = {L"Host's (not kept)", L"None (new save)", L"Host's (kept)"};
// The network mode (Lobby v2 group 6; RoomShm.mode_set / mode_host)
#define MODE_COUNT 5
static const wchar_t* MODE_CHOICES[MODE_COUNT] = {L"Fair", L"Host", L"Golf", L"Auto golf (Fair)", L"Auto golf (Host)"};
static HWND g_rm_mlbl, g_rm_mode, g_rm_gtake, g_rm_gctl, g_rm_ggive, g_rm_restart;
static int g_mode_set;            // host: launcher.ini "mode"
static DWORD g_gg_pick_at;        // host: when control was last given from the list
enum { PANEL_CHAT, PANEL_ADV, PANEL_KICK, PANEL_QUICK, PANEL_CHECK, PANEL_PORTS };
// Ports (Lobby v2 group 5, host): which PC and controller plays each of the game's 4 ports
static HWND g_rm_ports, g_pt_lbl[4], g_pt_cb[4], g_pt_auto, g_pt_note;
static uint32_t g_pt_shown = 0xFFFFFFFFu;  // the map the lists show
static DWORD g_pt_pick_at;                 // when the host last picked one (a refused pick goes back after a while)
static wchar_t g_pt_sig[600];              // who is here (names) + playing: the lists' contents
static int g_panel;          // what the middle of the page shows
static int g_kick_seat = -1; // PANEL_KICK: who
static uint32_t g_chat_seen; // chat lines drawn so far (scroll to the newest when it changes)

static const wchar_t* QUICK[] = {L"Hi!", L"Ready!", L"One minute, please.", L"Let's go!", L"Nice!", L"Good game!",
                                 L"Sorry!", L"I have to go soon."};
static const wchar_t* KICK_WHY[] = {L"(no reason)", L"The room is full.", L"Your game version or mods are different.",
                                    L"Your connection is too slow.", L"Sorry, this room is for friends only."};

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
    g_chat_seen = 0;
    g_panel = PANEL_CHAT;
    g_buf_set = GetPrivateProfileIntW(L"launcher", L"buffer", 0, g_ini);
    if (g_buf_set < 0 || g_buf_set > 20) g_buf_set = 0;
    g_ov_flags = GetPrivateProfileIntW(L"launcher", L"overlay", 15, g_ini) & 15;
    g_room->delay_set = g_buf_set;
    g_save_set = GetPrivateProfileIntW(L"launcher", L"save", SAVE_HOST, g_ini);
    if (g_save_set < SAVE_HOST || g_save_set > SAVE_KEEP) g_save_set = SAVE_HOST;
    g_room->save_mode = g_save_set;
    g_mode_set = GetPrivateProfileIntW(L"launcher", L"mode", 0, g_ini);
    if (g_mode_set < 0 || g_mode_set >= MODE_COUNT) g_mode_set = 0;
    g_room->mode_set = g_mode_set;
    g_keep_replay = GetPrivateProfileIntW(L"launcher", L"replay", 1, g_ini) != 0;
    g_match_played = 0;
    g_match_names[0] = 0;
    g_room->overlay = (long)(0x80000000UL | (unsigned)g_ov_flags);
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
    case RM_SAME: return L"OK";
    case RM_DIFFER: return L"Different";
    case RM_GETTING: return L"Getting mods";
    case RM_RESTART: return L"Restarting";
    case RM_SAID_NO: return L"Said No";
    case RM_HOST: return L"Host";
    default: return L"Checking";
    }
}

// ---- the player list (drawn here: a dark panel like the game's menus) ----
#define LIST_ROW 26
#define LIST_HEAD 30
static const int LIST_COL[] = {14, 44, 260, 326, 404, 556, 650};  // # | Name | Ports | Ping | Game | Version | Ready
static void room_list_keys(int dir);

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
            static const wchar_t* head[] = {L"#", L"Name", L"Ports", L"Ping", L"Game", L"Version", L"Ready"};
            for (int c = 0; c < 7; c++) {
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
            rr.top = y + S(4);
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
            rr.right = S(LIST_COL[2] - 8);
            DrawTextW(dc, t, -1, &rr, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
            rr.right = r.right - S(6);
            SetTextColor(dc, RGB(200, 206, 230));
            rr.left = S(LIST_COL[2]);
            DrawTextW(dc, p->ports[0] ? p->ports : L"-", -1, &rr, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
            if (s == 0) wcscpy(t, L"-");  // (pings are to the host)
            else swprintf(t, 96, L"%u ms", p->ping);
            rr.left = S(LIST_COL[3]);
            DrawTextW(dc, t, -1, &rr, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
            SetTextColor(dc, p->mods == RM_DIFFER || p->mods == RM_SAID_NO ? RGB(255, 120, 110)
                             : p->mods == RM_SAME || p->mods == RM_HOST    ? RGB(110, 230, 120)
                                                                           : RGB(200, 206, 230));
            rr.left = S(LIST_COL[4]);
            DrawTextW(dc, mods_word(p->mods), -1, &rr, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
            SetTextColor(dc, RGB(200, 206, 230));
            rr.left = S(LIST_COL[5]);
            DrawTextW(dc, p->ver[0] ? p->ver : L"-", -1, &rr, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
            SelectObject(dc, g_font_list_b);
            SetTextColor(dc, p->ready ? RGB(110, 230, 120) : RGB(110, 116, 140));
            rr.left = S(LIST_COL[6]);
            DrawTextW(dc, s == 0 ? L"host" : p->ready ? L"READY" : L"-", -1, &rr,
                      DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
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
        SetFocus(w);
        InvalidateRect(w, NULL, FALSE);
        PostMessageW(GetParent(w), WM_TIMER, ROOM_TIMER, 1);
        return 0;
    }
    if (m == WM_GETDLGCODE) return DLGC_WANTARROWS;
    if (m == WM_KEYDOWN && (wp == VK_UP || wp == VK_DOWN)) {
        room_list_keys(wp == VK_UP ? -1 : 1);
        return 0;
    }
    if (m == WM_SETFOCUS || m == WM_KILLFOCUS) InvalidateRect(GetParent(w), NULL, FALSE);
    return DefWindowProcW(w, m, wp, lp);
}

// Up / Down in the player list (keyboard or controller): the host picks another player.
static void room_list_keys(int dir) {
    int s = g_room_sel;
    if (!g_rs.host) return;
    for (int k = 0; k < ROOM_SEATS; k++) {
        s = s < 1 ? (dir > 0 ? 1 : ROOM_SEATS - 1) : s + dir;
        if (s < 1) s = ROOM_SEATS - 1;
        if (s >= ROOM_SEATS) s = 1;
        if (g_rs.p[s].here) {
            g_room_sel = s;
            break;
        }
    }
    InvalidateRect(g_rm_list, NULL, FALSE);
    PostMessageW(g_win, WM_TIMER, ROOM_TIMER, 1);
}

// ---- the chat (drawn here; newest line at the bottom) ----
static LRESULT CALLBACK chat_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        RECT r;
        HDC dc = BeginPaint(w, &ps);
        HBRUSH bg = CreateSolidBrush(RGB(22, 26, 44));
        uint32_t n = g_rs_ok ? g_rs.chat_n : 0, first = n > ROOM_CHAT_LINES ? n - ROOM_CHAT_LINES : 0;
        int y;
        GetClientRect(w, &r);
        FillRect(dc, &r, bg);
        DeleteObject(bg);
        SetBkMode(dc, TRANSPARENT);
        y = r.bottom - S(6);
        if (n == 0) {
            RECT rr = {S(10), S(8), r.right - S(10), r.bottom};
            SelectObject(dc, g_font_list);
            SetTextColor(dc, RGB(110, 116, 140));
            DrawTextW(dc, L"Chat: type below and press Enter (or Send). Quick messages: the Quick button, or Y on "
                          L"a controller.", -1, &rr, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
        }
        for (uint32_t i = n; i > first && y > 0; i--) {  // from the newest up
            const RoomLine* l = &g_rs.chat[(i - 1) % ROOM_CHAT_LINES];
            wchar_t t[ROOM_NAME_MAX + ROOM_CHAT_MAX * 2 + 8];
            RECT rr = {S(10), 0, r.right - S(10), 0};
            int h;
            if (l->kind == RL_CHAT) swprintf(t, sizeof t / sizeof *t, L"%ls:  %ls", l->name, l->text);
            else swprintf(t, sizeof t / sizeof *t, L"%ls", l->text);
            SelectObject(dc, l->kind == RL_CHAT ? g_font_list : g_font_list_b);
            DrawTextW(dc, t, -1, &rr, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
            h = rr.bottom - rr.top;
            rr.right = r.right - S(10);
            rr.top = y - h;
            rr.bottom = y;
            SetTextColor(dc, l->kind == RL_SYSTEM ? RGB(150, 160, 200)
                             : l->kind == RL_WARN ? RGB(255, 170, 90)
                             : l->seat == (int32_t)g_rs.my_seat ? RGB(255, 214, 90)
                                                                 : RGB(255, 255, 255));
            DrawTextW(dc, t, -1, &rr, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
            y -= h + S(3);
        }
        EndPaint(w, &ps);
        return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

// ---- the game check table (drawn here) ----
static LRESULT CALLBACK check_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        RECT r;
        HDC dc = BeginPaint(w, &ps);
        HBRUSH bg = CreateSolidBrush(RGB(22, 26, 44));
        uint32_t n = g_rs_ok ? g_rs.check_n : 0;
        int ncol = 4, col0 = S(270), colw, y, rowh, differ = 0, waiting = 0;
        const wchar_t* top;
        GetClientRect(w, &r);
        FillRect(dc, &r, bg);
        DeleteObject(bg);
        SetBkMode(dc, TRANSPARENT);
        for (int s = 4; s < ROOM_SEATS; s++)  // (a column for each PC up to the last one here; at least 4)
            if (g_rs.p[s].here) ncol = s + 1;
        colw = (S(748) - col0 - S(10)) / ncol;
        if (n > ROOM_CHECK_ROWS) n = ROOM_CHECK_ROWS;
        for (uint32_t i = 0; i < n; i++) {
            for (int s = 1; s < ROOM_SEATS; s++) {
                differ |= g_rs.check[i].c[s].state == CK_DIFF;
                waiting |= g_rs.check[i].c[s].state == CK_WAIT;
            }
        }
        top = !n          ? L"The table comes once the host's game is in the room ..."
              : differ    ? L"Red = different from the host's game. A player with red can't play until it matches."
              : waiting   ? L"Checking ..."
              : g_rs.p[1].here || g_rs.p[2].here || g_rs.p[3].here ? L"Everyone's game matches the host's."
                                                                     : L"Nobody else is here yet: this is the host's game.";
        {
            RECT rr = {S(10), S(6), r.right - S(10), S(28)};
            SelectObject(dc, g_font_list_b);
            SetTextColor(dc, differ ? RGB(255, 140, 120) : RGB(220, 225, 245));
            DrawTextW(dc, top, -1, &rr, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        }
        // header: the players
        SelectObject(dc, g_font_list_b);
        SetTextColor(dc, RGB(150, 160, 200));
        {
            RECT rr = {S(10), S(34), col0, S(54)};
            DrawTextW(dc, L"What must match", -1, &rr, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
        }
        for (int s = 0; s < ncol; s++) {
            wchar_t t[48];
            RECT rr = {col0 + s * colw, S(34), col0 + (s + 1) * colw - S(4), S(54)};
            if (!g_rs.p[s].here) continue;
            swprintf(t, 48, L"%d %ls%ls", s + 1, g_rs.p[s].name[0] ? g_rs.p[s].name : L"?", s == 0 ? L" (host)" : L"");
            SetTextColor(dc, g_rs.p[s].you ? RGB(255, 214, 90) : RGB(150, 160, 200));
            DrawTextW(dc, t, -1, &rr, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        }
        rowh = n ? (r.bottom - S(60)) / (int)n : S(20);
        if (rowh > S(22)) rowh = S(22);
        y = S(58);
        SelectObject(dc, g_font_list);
        for (uint32_t i = 0; i < n; i++, y += rowh) {
            const RoomCheckRow* row = &g_rs.check[i];
            RECT rr = {S(10), y, col0 - S(6), y + rowh};
            if (i % 2) {
                RECT band = {S(4), y, r.right - S(4), y + rowh};
                HBRUSH b2 = CreateSolidBrush(RGB(30, 35, 58));
                FillRect(dc, &band, b2);
                DeleteObject(b2);
            }
            SetTextColor(dc, RGB(220, 225, 245));
            DrawTextW(dc, row->name, -1, &rr, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
            for (int s = 0; s < ncol; s++) {
                const RoomCell* c = &row->c[s];
                RECT cr = {col0 + s * colw, y, col0 + (s + 1) * colw - S(4), y + rowh};
                if (c->state == CK_NONE) continue;
                SetTextColor(dc, c->state == CK_OK     ? RGB(110, 220, 120)
                                 : c->state == CK_DIFF ? RGB(255, 110, 90)
                                 : c->state == CK_WAIT ? RGB(130, 136, 160)
                                                       : RGB(235, 235, 245));
                DrawTextW(dc, c->text, -1, &cr, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
            }
        }
        EndPaint(w, &ps);
        return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

static WNDPROC g_edit_proc0;
static LRESULT CALLBACK edit_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {  // the chat box: Enter sends
    if (m == WM_GETDLGCODE && lp && ((MSG*)lp)->message == WM_KEYDOWN && ((MSG*)lp)->wParam == VK_RETURN)
        return DLGC_WANTALLKEYS;
    if (m == WM_KEYDOWN && wp == VK_RETURN) {
        PostMessageW(g_win, WM_COMMAND, MAKEWPARAM(ID_ROOM_SEND, BN_CLICKED), 0);
        return 0;
    }
    if (m == WM_CHAR && wp == L'\r') return 0;
    return CallWindowProcW(g_edit_proc0, w, m, wp, lp);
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
    wc.lpfnWndProc = chat_proc;
    wc.lpszClassName = L"mp3online_chat";
    RegisterClassW(&wc);
    wc.lpfnWndProc = check_proc;
    wc.lpszClassName = L"mp3online_check";
    RegisterClassW(&wc);

    g_mk_dy_from = 270;  // (everything from the list's bottom on moves down LIST_DY; reset at the end)
    g_mk_dy = LIST_DY;
    g_rm_title = mk(L"STATIC", L"", 0, 16, 12, 600, 30, 0);
    SendMessageW(g_rm_title, WM_SETFONT, (WPARAM)g_font_big, 0);
    g_rm_adv = mk(L"BUTTON", L"Advanced", WS_TABSTOP, 664, 14, 100, 28, ID_ROOM_ADV);
    g_rm_ports = mk(L"BUTTON", L"Ports", WS_TABSTOP, 556, 14, 100, 28, ID_ROOM_PORTS);
    g_rm_code_lbl = mk(L"STATIC", L"Room code:", 0, 16, 56, 90, 22, 0);
    g_rm_code = mk(L"EDIT", L"", ES_READONLY | ES_AUTOHSCROLL, 100, 53, 296, 26, 0);
    SendMessageW(g_rm_code, WM_SETFONT, (WPARAM)g_font_mono, 0);
    g_rm_copy = mk(L"BUTTON", L"Copy", WS_TABSTOP, 402, 52, 64, 28, ID_ROOM_COPY);
    g_rm_list = CreateWindowExW(0, L"mp3online_players", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP, S(16), S(92), S(748),
                                S(LIST_HEAD + ROOM_SEATS * LIST_ROW + 6), g_win, NULL, inst, NULL);
    g_rm_kick = mk(L"BUTTON", L"Remove player", WS_TABSTOP, 16, 272, 130, 28, ID_ROOM_KICK);
    g_rm_check = mk(L"BUTTON", L"Check games", WS_TABSTOP, 156, 272, 130, 28, ID_ROOM_CHECK);
    g_rm_ctable = CreateWindowExW(0, L"mp3online_check", L"", WS_CHILD, S(16), S(92), S(748), S(428 + LIST_DY), g_win,
                                  NULL, inst, NULL);
    g_rm_recheck = mk(L"BUTTON", L"Check again", WS_TABSTOP, 16, 528, 140, 28, ID_ROOM_RECHECK);
    g_rm_cback = mk(L"BUTTON", L"Back (B)", WS_TABSTOP, 664, 528, 100, 28, ID_ROOM_BACK);
    g_rm_blbl = mk(L"STATIC", L"Buffer:", 0, 300, 277, 56, 22, 0);
    g_rm_bauto = mk(L"BUTTON", L"Auto", BS_AUTOCHECKBOX | WS_TABSTOP, 358, 274, 80, 26, ID_ROOM_BAUTO);
    g_rm_bminus = mk(L"BUTTON", L"-", WS_TABSTOP, 440, 272, 30, 28, ID_ROOM_BMINUS);
    g_rm_bval = mk(L"STATIC", L"", SS_CENTER, 470, 277, 30, 22, 0);
    g_rm_bplus = mk(L"BUTTON", L"+", WS_TABSTOP, 500, 272, 30, 28, ID_ROOM_BPLUS);
    g_rm_bnote = mk(L"STATIC", L"", SS_LEFT, 544, 277, 220, 22, 0);  // (in the match, in the save's place)
    g_rm_slbl = mk(L"STATIC", L"Save:", 0, 544, 277, 40, 22, 0);
    g_rm_save = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, 586, 273, 178, 120, ID_ROOM_SAVE);
    SendMessageW(g_rm_save, WM_SETFONT, (WPARAM)g_font_list, 0);
    for (int k = 0; k < 3; k++) SendMessageW(g_rm_save, CB_ADDSTRING, 0, (LPARAM)SAVE_CHOICES[k]);
    g_rm_binfo = mk(L"STATIC", L"", SS_LEFT, 300, 277, 464, 22, 0);
    g_rm_status = mk(L"STATIC", L"", SS_LEFT, 16, 306, 748, 40, 0);
    SendMessageW(g_rm_status, WM_SETFONT, (WPARAM)g_font_list_b, 0);
    // the middle: chat (or one of the panels in its place)
    g_rm_chat = CreateWindowExW(0, L"mp3online_chat", L"", WS_CHILD | WS_VISIBLE, S(16), S(352 + LIST_DY), S(748),
                                S(168), g_win, NULL, inst, NULL);
    g_rm_edit = mk(L"EDIT", L"", ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 16, 528, 556, 28, ID_ROOM_CHATEDIT);
    SendMessageW(g_rm_edit, EM_LIMITTEXT, ROOM_CHAT_MAX, 0);
    g_edit_proc0 = (WNDPROC)SetWindowLongPtrW(g_rm_edit, GWLP_WNDPROC, (LONG_PTR)edit_proc);
    g_rm_send = mk(L"BUTTON", L"Send", WS_TABSTOP, 578, 528, 80, 28, ID_ROOM_SEND);
    g_rm_quick = mk(L"BUTTON", L"Quick (Y)", WS_TABSTOP, 664, 528, 100, 28, ID_ROOM_QUICK);
    g_rm_qlist = mk(L"LISTBOX", L"", LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_BORDER | WS_TABSTOP | WS_VSCROLL, 16, 384,
                    748, 136, ID_ROOM_QLIST);
    SendMessageW(g_rm_qlist, WM_SETFONT, (WPARAM)g_font_list, 0);
    for (size_t i = 0; i < sizeof QUICK / sizeof *QUICK; i++) SendMessageW(g_rm_qlist, LB_ADDSTRING, 0, (LPARAM)QUICK[i]);
    // panels
    g_rm_panel_t = mk(L"STATIC", L"", SS_LEFT, 16, 352, 640, 26, 0);
    SendMessageW(g_rm_panel_t, WM_SETFONT, (WPARAM)g_font_list_b, 0);
    g_rm_back = mk(L"BUTTON", L"Back (B)", WS_TABSTOP, 664, 350, 100, 28, ID_ROOM_BACK);
    g_rm_kwhy = mk(L"COMBOBOX", L"", CBS_DROPDOWN | WS_TABSTOP | WS_VSCROLL, 16, 388, 560, 200, ID_ROOM_KICK_WHY);
    SendMessageW(g_rm_kwhy, WM_SETFONT, (WPARAM)g_font_list, 0);
    for (size_t i = 0; i < sizeof KICK_WHY / sizeof *KICK_WHY; i++)
        SendMessageW(g_rm_kwhy, CB_ADDSTRING, 0, (LPARAM)KICK_WHY[i]);
    SendMessageW(g_rm_kwhy, CB_LIMITTEXT, 79, 0);
    g_rm_kgo = mk(L"BUTTON", L"Remove", WS_TABSTOP, 588, 387, 100, 30, ID_ROOM_KICK_GO);
    g_adv_l1 = mk(L"STATIC", L"This PC on your home network:", 0, 16, 388, 220, 22, 0);
    g_adv_local = mk(L"EDIT", L"", ES_READONLY | ES_AUTOHSCROLL, 240, 385, 300, 26, 0);
    SendMessageW(g_adv_local, WM_SETFONT, (WPARAM)g_font_mono, 0);
    g_adv_cl = mk(L"BUTTON", L"Copy", WS_TABSTOP, 548, 384, 64, 28, ID_ROOM_COPY_LOCAL);
    g_adv_l2 = mk(L"STATIC", L"This PC on the internet:", 0, 16, 418, 220, 22, 0);
    g_adv_ext = mk(L"EDIT", L"", ES_READONLY | ES_AUTOHSCROLL, 240, 415, 300, 26, 0);
    SendMessageW(g_adv_ext, WM_SETFONT, (WPARAM)g_font_mono, 0);
    g_adv_ce = mk(L"BUTTON", L"Copy", WS_TABSTOP, 548, 414, 64, 28, ID_ROOM_COPY_EXT);
    g_adv_l3 = mk(L"STATIC", L"Network port:", 0, 16, 448, 220, 22, 0);
    g_adv_port = mk(L"EDIT", L"", ES_NUMBER | WS_BORDER | WS_TABSTOP, 240, 445, 90, 26, ID_ROOM_PORT);
    SendMessageW(g_adv_port, EM_LIMITTEXT, 5, 0);
    g_adv_upnp = mk(L"BUTTON", L"Open the port on my router (UPnP)", BS_AUTOCHECKBOX | WS_TABSTOP, 344, 446, 300, 26,
                    ID_ROOM_UPNP);
    g_adv_router = mk(L"STATIC", L"", SS_LEFT, 16, 476, 748, 22, 0);
    g_adv_manual = mk(L"BUTTON", L"Manual codes", WS_TABSTOP, 16, 502, 120, 28, ID_ROOM_MANUAL);
    g_adv_note = mk(L"STATIC", L"The port and the router setting take effect the next time you open a room. Manual "
                               L"codes: for when friends can't reach the room service.",
                    SS_LEFT, 146, 500, 618, 40, 0);
    g_ov_lbl = mk(L"STATIC", L"On screen in the match:", 0, 16, 545, 170, 22, 0);
    {
        static const wchar_t* sw[4] = {L"Ping", L"Buffer", L"Messages", L"Who we wait for"};
        static const int x[4] = {190, 260, 344, 450}, wd[4] = {64, 78, 100, 150};
        for (int k = 0; k < 4; k++)
            g_ov_chk[k] = mk(L"BUTTON", sw[k], BS_AUTOCHECKBOX | WS_TABSTOP, x[k], 542, wd[k], 26, ID_ROOM_OV0 + k);
    }
    // the bottom
    g_rm_start = mk(L"BUTTON", L"Start match", BS_DEFPUSHBUTTON | WS_TABSTOP, 16, 570, 160, 38, ID_ROOM_START);
    SendMessageW(g_rm_start, WM_SETFONT, (WPARAM)g_font_big, 0);
    g_rm_ready = mk(L"BUTTON", L"I'm ready", BS_DEFPUSHBUTTON | WS_TABSTOP, 16, 570, 160, 38, ID_ROOM_READY);
    SendMessageW(g_rm_ready, WM_SETFONT, (WPARAM)g_font_big, 0);
    g_rm_leave = mk(L"BUTTON", L"Leave room", WS_TABSTOP, 634, 576, 130, 28, ID_ROOM_LEAVE);
    g_rm_replay = mk(L"BUTTON", L"Keep a replay of the match", BS_AUTOCHECKBOX | WS_TABSTOP, 190, 578, 260, 26,
                     ID_ROOM_REPLAY);
    for (int p = 0; p < 4; p++) {  // the Ports panel (in the chat's place)
        wchar_t t[16];
        swprintf(t, 16, L"Port %d:", p + 1);
        g_pt_lbl[p] = mk(L"STATIC", t, 0, 16, 392 + p * 32, 60, 22, 0);
        g_pt_cb[p] = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, 80, 388 + p * 32, 300, 320,
                        ID_ROOM_PORT0 + p);
        SendMessageW(g_pt_cb[p], WM_SETFONT, (WPARAM)g_font_list, 0);
    }
    g_pt_auto = mk(L"BUTTON", L"Automatic", WS_TABSTOP, 400, 387, 120, 28, ID_ROOM_PAUTO);
    g_pt_note = mk(L"STATIC", L"Automatic: port 1 is the host, then each PC in the order it came; the rest are "
                              L"computer players. Computer players take the last ports. A PC with no port watches. "
                              L"During the match a port can go to another PC's controller (best between turns).",
                   SS_LEFT, 400, 422, 364, 98, 0);
    // the network mode (host, before the match) and golf control (in the match)
    g_rm_mlbl = mk(L"STATIC", L"Mode:", 0, 462, 581, 44, 22, 0);
    g_rm_mode = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, 506, 577, 124, 200, ID_ROOM_MODE);
    SendMessageW(g_rm_mode, WM_SETFONT, (WPARAM)g_font_list, 0);
    for (int k = 0; k < MODE_COUNT; k++) SendMessageW(g_rm_mode, CB_ADDSTRING, 0, (LPARAM)MODE_CHOICES[k]);
    g_rm_gtake = mk(L"BUTTON", L"Take control (F7)", WS_TABSTOP, 16, 272, 150, 28, ID_ROOM_GTAKE);
    g_rm_ggive = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, 16, 273, 180, 240, ID_ROOM_GGIVE);
    SendMessageW(g_rm_ggive, WM_SETFONT, (WPARAM)g_font_list, 0);
    g_rm_gctl = mk(L"STATIC", L"", SS_LEFT, 16, 277, 280, 22, 0);
    // host, in the match: restart from the last turn (Lobby v2 group 7b; where Mode is before the match)
    g_rm_restart = mk(L"BUTTON", L"Restart from this turn", WS_TABSTOP, 452, 576, 172, 28, ID_ROOM_RESTART);
    g_mk_dy_from = 1 << 30;
    g_mk_dy = 0;
    g_rm_hint = mk(L"STATIC", L"", SS_LEFT, 16, 616 + LIST_DY, 748, 48, 0);  // (below the moved bottom row)
    g_rm_q = mk(L"STATIC", L"", SS_LEFT, 16, 92, 748, 250, 0);
    g_rm_yes = mk(L"BUTTON", L"Yes, get them", BS_DEFPUSHBUTTON | WS_TABSTOP, 16, 570, 160, 38, ID_ROOM_YES);
    g_rm_no = mk(L"BUTTON", L"No, leave the room", WS_TABSTOP, 190, 576, 160, 28, ID_ROOM_NO);
}

static HWND g_door[32];  // the Host / Join page's controls (hidden while the room is up)
static int g_ndoor;

static void room_size(int room) {  // the window grows for the room and goes back to its size afterwards
    RECT r = {0, 0, S(room ? ROOM_W : DOOR_W), S(room ? ROOM_H : DOOR_H)}, now;
    AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);
    GetWindowRect(g_win, &now);
    SetWindowPos(g_win, NULL, now.left, now.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
}

static HWND* room_all(size_t* n) {
    static HWND all[80];
    HWND list[] = {g_rm_title, g_rm_code_lbl, g_rm_code, g_rm_copy, g_rm_list, g_rm_status, g_rm_start, g_rm_kick,
                   g_rm_leave, g_rm_ready, g_rm_q, g_rm_yes, g_rm_no, g_rm_hint, g_rm_adv, g_rm_chat, g_rm_edit,
                   g_rm_send, g_rm_quick, g_rm_qlist, g_rm_back, g_rm_panel_t, g_rm_kwhy, g_rm_kgo, g_adv_l1,
                   g_adv_local, g_adv_cl, g_adv_l2, g_adv_ext, g_adv_ce, g_adv_l3, g_adv_port, g_adv_upnp,
                   g_adv_router, g_adv_manual, g_adv_note, g_rm_check, g_rm_ctable, g_rm_recheck, g_rm_cback,
                   g_rm_blbl, g_rm_bauto, g_rm_bminus, g_rm_bval, g_rm_bplus, g_rm_bnote, g_rm_binfo, g_ov_lbl,
                   g_ov_chk[0], g_ov_chk[1], g_ov_chk[2], g_ov_chk[3], g_rm_slbl, g_rm_save, g_rm_replay, g_rm_ports,
                   g_pt_lbl[0], g_pt_lbl[1], g_pt_lbl[2], g_pt_lbl[3], g_pt_cb[0], g_pt_cb[1], g_pt_cb[2], g_pt_cb[3],
                   g_pt_auto, g_pt_note, g_rm_mlbl, g_rm_mode, g_rm_gtake, g_rm_ggive, g_rm_gctl, g_rm_restart};
    *n = sizeof list / sizeof *list;
    memcpy(all, list, sizeof list);
    return all;
}

static void room_show(int on) {
    size_t n;
    HWND* all = room_all(&n);
    g_room_shown = on;
    for (size_t i = 0; i < n; i++) ShowWindow(all[i], SW_HIDE);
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
    room_size(on);
    if (on) SetTimer(g_win, ROOM_TIMER, 100, NULL);
    else KillTimer(g_win, ROOM_TIMER);
    if (!on) show_player_row();
    InvalidateRect(g_win, NULL, TRUE);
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

static void room_panel(int p);

// The settings Advanced saves (launcher.ini): the network port and the router forward. Used when the next room opens.
static int room_port(void) {
    int p = GetPrivateProfileIntW(L"launcher", L"port", PORT, g_ini);
    return p >= 1024 && p <= 65535 ? p : PORT;
}
static int room_upnp(void) { return GetPrivateProfileIntW(L"launcher", L"upnp", 1, g_ini) != 0; }

// The panels' controls for the page now (the chat in the middle, or a panel in its place).
static void room_panel_show(int asking, int playing) {
    int host = (int)g_rs.host, mid = !asking;
    int chat = mid && g_panel == PANEL_CHAT, quick = mid && g_panel == PANEL_QUICK, adv = mid && g_panel == PANEL_ADV,
        kick = mid && g_panel == PANEL_KICK, check = mid && g_panel == PANEL_CHECK,
        ports = mid && g_panel == PANEL_PORTS && host;
    show_if(g_rm_ctable, check);
    show_if(g_rm_recheck, check && host);
    show_if(g_rm_cback, check);
    EnableWindow(g_rm_recheck, g_rs.phase == RP_ROOM && !g_rs.check_busy && GetTickCount() - g_recheck_at > 3000);
    show_if(g_rm_list, !asking && !check);
    show_if(g_rm_status, !check);
    show_if(g_rm_check, !asking && !playing && !check && g_rs.phase >= RP_ROOM);
    SetWindowPos(g_rm_check, NULL, S(host ? 156 : 16), S(272 + LIST_DY), 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    show_if(g_rm_chat, chat);
    show_if(g_rm_edit, chat || quick);
    show_if(g_rm_send, chat || quick);
    show_if(g_rm_quick, chat || quick);
    show_if(g_rm_qlist, quick);
    show_if(g_rm_panel_t, quick || adv || kick || ports);
    show_if(g_rm_back, quick || adv || kick || ports);
    for (int p = 0; p < 4; p++) {
        show_if(g_pt_lbl[p], ports);
        show_if(g_pt_cb[p], ports);
    }
    show_if(g_pt_auto, ports);
    show_if(g_pt_note, ports);
    show_if(g_rm_ports, host && !asking && g_rs.phase >= RP_ROOM && g_rs.phase < RP_ENDED);
    show_if(g_rm_kwhy, kick);
    show_if(g_rm_kgo, kick);
    {
        HWND a[] = {g_adv_l1, g_adv_local, g_adv_cl, g_adv_l2, g_adv_ext, g_adv_ce, g_adv_l3, g_adv_port, g_adv_upnp,
                    g_adv_router, g_adv_manual, g_adv_note};
        for (size_t i = 0; i < sizeof a / sizeof *a; i++) show_if(a[i], adv && host && !playing);
        show_if(g_ov_lbl, adv);
        for (int k = 0; k < 4; k++) show_if(g_ov_chk[k], adv);
    }
    show_if(g_rm_adv, !asking && g_rs.phase >= RP_ROOM);
    EnableWindow(g_adv_manual, g_rs.phase == RP_ROOM);
}

// The buffer row and the on-screen switches (Lobby v2 group 3), every tick. The game's F6 box can change both during
// the match: the launcher takes those changes as its own (and keeps them in launcher.ini).
static void room_buffer_tick(int asking) {
    int host = (int)g_rs.host, playing = g_rs.phase == RP_PLAYING, on = !asking && g_rs.phase >= RP_ROOM &&
                                                                         g_rs.phase < RP_ENDED && g_panel != PANEL_CHECK;
    wchar_t t[160];
    int f = (g_rs.overlay & 0x80000000L) ? (int)(g_rs.overlay & 15) : 15;
    if (f != g_ov_flags) {
        g_ov_flags = f;
        swprintf(t, 16, L"%d", f);
        WritePrivateProfileStringW(L"launcher", L"overlay", t, g_ini);
    }
    for (int k = 0; k < 4; k++) {
        int c = (g_ov_flags >> k) & 1;
        if ((SendMessageW(g_ov_chk[k], BM_GETCHECK, 0, 0) == BST_CHECKED) != c)
            SendMessageW(g_ov_chk[k], BM_SETCHECK, c ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    if (host && g_rs.delay_set != g_buf_set && g_rs.delay_set >= 0 && g_rs.delay_set <= 20) {  // (the F6 box)
        g_buf_set = (int)g_rs.delay_set;
        swprintf(t, 16, L"%d", g_buf_set);
        WritePrivateProfileStringW(L"launcher", L"buffer", t, g_ini);
    }
    show_if(g_rm_blbl, on && host);
    show_if(g_rm_bauto, on && host);
    show_if(g_rm_bminus, on && host);
    show_if(g_rm_bval, on && host);
    show_if(g_rm_bplus, on && host);
    show_if(g_rm_bnote, on && host && playing);
    show_if(g_rm_slbl, on && host && !playing);
    show_if(g_rm_save, on && host && !playing);
    show_if(g_rm_binfo, on && !host);
    show_if(g_rm_replay, !asking && g_rs.phase >= RP_ROOM && g_rs.phase < RP_ENDED);
    if ((SendMessageW(g_rm_bauto, BM_GETCHECK, 0, 0) == BST_CHECKED) != (g_buf_set == 0))
        SendMessageW(g_rm_bauto, BM_SETCHECK, g_buf_set == 0 ? BST_CHECKED : BST_UNCHECKED, 0);
    {  // (only when the setting changed: never undo what is being picked in the list)
        static int shown = -1;
        if (shown != g_save_set || SendMessageW(g_rm_save, CB_GETCURSEL, 0, 0) < 0) {
            SendMessageW(g_rm_save, CB_SETCURSEL, g_save_set, 0);
            shown = g_save_set;
        }
    }
    if ((SendMessageW(g_rm_replay, BM_GETCHECK, 0, 0) == BST_CHECKED) != g_keep_replay)
        SendMessageW(g_rm_replay, BM_SETCHECK, g_keep_replay ? BST_CHECKED : BST_UNCHECKED, 0);
    swprintf(t, 160, L"Auto (%u)", g_rs.delay_suggest ? g_rs.delay_suggest : 2);
    set_text_if(g_rm_bauto, t);
    swprintf(t, 16, L"%u", g_buf_set ? (unsigned)g_buf_set : playing && g_rs.delay_now ? g_rs.delay_now
                                                                                         : g_rs.delay_suggest);
    set_text_if(g_rm_bval, g_rs.delay_suggest || g_buf_set || g_rs.delay_now ? t : L"-");
    if (playing && g_rs.delay_now)
        swprintf(t, 160, L"now %u (ping %u ms)", g_rs.delay_now, g_rs.ping_now);
    else
        swprintf(t, 160, L"(Auto picks %u from the ping)", g_rs.delay_suggest ? g_rs.delay_suggest : 2);
    set_text_if(g_rm_bnote, t);
    if (playing && g_rs.delay_now)
        swprintf(t, 160, L"Buffer: %u (the host can change it), ping %u ms", g_rs.delay_now, g_rs.ping_now);
    else if (g_rs.delay_host)
        swprintf(t, 160, L"Buffer: %u.  Save: %ls.  Mode: %ls", g_rs.delay_host,
                 SAVE_CHOICES[g_rs.save_host <= SAVE_KEEP ? g_rs.save_host : 0],
                 MODE_CHOICES[g_rs.mode_host < MODE_COUNT ? g_rs.mode_host : 0]);
    else
        swprintf(t, 160, L"Buffer: Auto (%u now).  Save: %ls.  Mode: %ls", g_rs.delay_suggest ? g_rs.delay_suggest : 2,
                 SAVE_CHOICES[g_rs.save_host <= SAVE_KEEP ? g_rs.save_host : 0],
                 MODE_CHOICES[g_rs.mode_host < MODE_COUNT ? g_rs.mode_host : 0]);
    set_text_if(g_rm_binfo, t);
}

// The Mode list (host, before the match) and, in a golf match, who has control: players get Take control (F7),
// the host a list to give it to anyone with a port (Lobby v2 group 6).
static void room_mode_tick(int asking) {
    int host = (int)g_rs.host, playing = g_rs.phase == RP_PLAYING, on = !asking && g_rs.phase >= RP_ROOM &&
                                                                         g_rs.phase < RP_ENDED && g_panel != PANEL_CHECK;
    int golf = playing && g_rs.mode_host == 2, mine = 0;
    wchar_t t[120];
    for (int p = 0; p < 4; p++) {
        int e = (int)((g_rs.port_map >> (8 * p)) & 0xFF);
        if (e && (e - 1) / 4 == (int)g_rs.my_seat) mine = 1;
    }
    show_if(g_rm_mlbl, on && host && !playing);
    show_if(g_rm_mode, on && host && !playing);
    {
        static int shown = -1;
        if (shown != g_mode_set || SendMessageW(g_rm_mode, CB_GETCURSEL, 0, 0) < 0) {
            SendMessageW(g_rm_mode, CB_SETCURSEL, g_mode_set, 0);
            shown = g_mode_set;
        }
    }
    show_if(g_rm_gtake, on && golf && !host && mine);
    show_if(g_rm_restart, on && host && playing);
    show_if(g_rm_ggive, on && golf && host);
    show_if(g_rm_gctl, on && playing && g_rs.mode_host != 0 && !(golf && host));
    {
        int c = (int)g_rs.control - 1;
        const wchar_t* who = c >= 0 && c < ROOM_SEATS && g_rs.p[c].name[0] ? g_rs.p[c].name : L"-";
        if (g_rs.mode_host == 1 || ((g_rs.mode_host == 4) && c == 0))
            swprintf(t, 120, L"%ls makes the frames (Host)", who);
        else if (c >= 0)
            swprintf(t, 120, golf && !host && mine ? L"Has it: %ls" : L"Control: %ls", who);
        else
            swprintf(t, 120, L"Control: nobody (Fair)");
        set_text_if(g_rm_gctl, t);
        if (golf && !host && mine) SetWindowPos(g_rm_gctl, NULL, S(172), S(277 + LIST_DY), S(124), S(22),
                                                SWP_NOZORDER | SWP_NOACTIVATE);
        else SetWindowPos(g_rm_gctl, NULL, S(16), S(277 + LIST_DY), S(280), S(22), SWP_NOZORDER | SWP_NOACTIVATE);
    }
    if (golf && host) {  // the list: "Control: name" for every PC with a port
        static wchar_t sig[400];
        wchar_t now[400];
        size_t k = 0;
        int seats[ROOM_SEATS], n = 0;
        for (int s = 0; s < ROOM_SEATS; s++) {
            int has = 0;
            for (int p = 0; p < 4; p++) {
                int e = (int)((g_rs.port_map >> (8 * p)) & 0xFF);
                if (e && (e - 1) / 4 == s) has = 1;
            }
            if (has && g_rs.p[s].here) {
                seats[n++] = s;
                k += (size_t)swprintf(now + k, 400 - k, L"%d:%ls|", s, g_rs.p[s].name);
            }
        }
        now[k] = 0;
        if (wcscmp(now, sig)) {
            wcscpy(sig, now);
            SendMessageW(g_rm_ggive, CB_RESETCONTENT, 0, 0);
            for (int i = 0; i < n; i++) {
                swprintf(t, 120, L"Control: %ls", g_rs.p[seats[i]].name);
                int at = (int)SendMessageW(g_rm_ggive, CB_ADDSTRING, 0, (LPARAM)t);
                SendMessageW(g_rm_ggive, CB_SETITEMDATA, at, seats[i]);
            }
            g_gg_pick_at = 0;
        }
        // (only when control changed, or 3 s after a pick that didn't take: never undo what is being picked)
        static int shown = -2;
        int expired = g_gg_pick_at && GetTickCount() - g_gg_pick_at > 3000;
        if ((!g_gg_pick_at && shown != (int)g_rs.control - 1) || expired) {
            int c = (int)g_rs.control - 1, cnt = (int)SendMessageW(g_rm_ggive, CB_GETCOUNT, 0, 0);
            g_gg_pick_at = 0;
            shown = c;
            if (SendMessageW(g_rm_ggive, CB_GETDROPPEDSTATE, 0, 0)) return;
            for (int i = 0; i < cnt; i++) {
                if ((int)SendMessageW(g_rm_ggive, CB_GETITEMDATA, i, 0) == c) {
                    if (SendMessageW(g_rm_ggive, CB_GETCURSEL, 0, 0) != i) SendMessageW(g_rm_ggive, CB_SETCURSEL, i, 0);
                    break;
                }
            }
        }
    }
}

// The Ports panel's lists (host): every PC here with its 4 controllers, and "computer player" (not in the match:
// the game chose the computer players when it began). They show the ports in use; a pick the host's game refused
// goes back after 2 s.
static void room_ports_tick(void) {
    wchar_t sig[600];
    size_t k = 0;
    int playing = g_rs.phase == RP_PLAYING;
    if (!g_rs.host || g_panel != PANEL_PORTS) return;
    k += (size_t)swprintf(sig, 600, L"%d|", playing);
    for (int s = 0; s < ROOM_SEATS && k < 560; s++)
        if (g_rs.p[s].here) k += (size_t)swprintf(sig + k, 600 - k, L"%d:%ls|", s, g_rs.p[s].name);
    if (wcscmp(sig, g_pt_sig)) {  // who is here changed: the lists again
        wcscpy(g_pt_sig, sig);
        for (int p = 0; p < 4; p++) {
            HWND c = g_pt_cb[p];
            LRESULT i;
            SendMessageW(c, CB_RESETCONTENT, 0, 0);
            if (!playing) {
                i = SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)L"Computer player");
                SendMessageW(c, CB_SETITEMDATA, (WPARAM)i, 0);
            }
            for (int s = 0; s < ROOM_SEATS; s++) {
                if (!g_rs.p[s].here) continue;
                for (int ctl = 0; ctl < 4; ctl++) {
                    wchar_t t[64];
                    swprintf(t, 64, L"%ls%ls, controller %d", g_rs.p[s].name[0] ? g_rs.p[s].name : L"?",
                             s == 0 ? L" (host)" : L"", ctl + 1);
                    i = SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)t);
                    SendMessageW(c, CB_SETITEMDATA, (WPARAM)i, (LPARAM)(s * 4 + ctl + 1));
                }
            }
        }
        g_pt_shown = 0xFFFFFFFFu;
    }
    if (g_pt_pick_at && GetTickCount() - g_pt_pick_at > 2000) {
        g_pt_pick_at = 0;
        g_pt_shown = 0xFFFFFFFFu;  // (a pick that didn't take: show what is in use)
    }
    if (g_pt_shown != g_rs.port_map && !g_pt_pick_at) {
        g_pt_shown = g_rs.port_map;
        for (int p = 0; p < 4; p++) {
            int e = (int)((g_rs.port_map >> (8 * p)) & 0xFF), n = (int)SendMessageW(g_pt_cb[p], CB_GETCOUNT, 0, 0), at = -1;
            for (int i = 0; i < n; i++)
                if ((int)SendMessageW(g_pt_cb[p], CB_GETITEMDATA, (WPARAM)i, 0) == e) at = i;
            SendMessageW(g_pt_cb[p], CB_SETCURSEL, (WPARAM)at, 0);
        }
    }
    {
        wchar_t t[400];
        if (g_rs.port_why[0])
            swprintf(t, 400, L"Can't use these ports: %ls", g_rs.port_why);
        else
            swprintf(t, 400, L"Automatic: port 1 is the host, then each PC in the order it came; the rest are computer "
                             L"players. Computer players take the last ports. A PC with no port watches. During the "
                             L"match a port can go to another PC's controller (best between turns).");
        set_text_if(g_pt_note, t);
    }
}

// Every 100 ms while the room is up: the block -> the page.
static void room_tick(void) {
    static RoomShm last;
    static int last_ok, last_sel = -2, was_playing, last_panel = -1;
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
    if (playing && !was_playing && g_panel != PANEL_CHAT) room_panel(PANEL_CHAT);
    if (playing && !was_playing) {  // who plays (the replay's file name), and that a match was played
        int n = 0;
        g_match_played = 1;
        g_match_names[0] = 0;
        for (int s = 0; s < ROOM_SEATS; s++)
            if (g_rs.p[s].here && g_rs.p[s].name[0] && n < 120)
                n += swprintf(g_match_names + n, 160 - n, L"%ls%ls", n ? L", " : L"", g_rs.p[s].name);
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
        if (g_auto_start && g_auto_yes && !g_auto_ask && asking && !g_room->mods_answer && GetTickCount() - ask_seen > 4000)
            InterlockedExchange(&g_room->mods_answer, 1);
    }
    if (g_panel == PANEL_KICK && (g_kick_seat < 1 || !g_rs.p[g_kick_seat].here)) room_panel(PANEL_CHAT);  // gone
    {  // (Check again comes back 3 s after a press)
        static int re_was;
        int re = GetTickCount() - g_recheck_at > 3000;
        if (re != re_was) re_was = re, last_ok = 0;
    }
    room_buffer_tick(asking);
    room_mode_tick(asking);
    room_ports_tick();
    if (g_panel == PANEL_PORTS && (!host || asking)) room_panel(PANEL_CHAT);
    if (last_ok && !memcmp(&last, &g_rs, sizeof last) && last_sel == g_room_sel && last_panel == g_panel) return;
    last = g_rs;
    last_ok = 1;
    last_sel = g_room_sel;
    last_panel = g_panel;
    if (host) {
        set_text_if(g_rm_title, L"Your room");
    } else {
        swprintf(t, 600, L"%ls's room", g_rs.p[0].here && g_rs.p[0].name[0] ? g_rs.p[0].name : L"The host");
        set_text_if(g_rm_title, g_rs.phase == RP_CONNECTING ? L"Joining a room" : t);
    }
    set_text_if(g_rm_status, g_rs.status);
    show_if(g_rm_title, 1);
    show_if(g_rm_code_lbl, host);
    show_if(g_rm_code, host);
    show_if(g_rm_copy, host);
    set_text_if(g_rm_code, g_rs.code[0] ? g_rs.code : L"(making it ...)");
    EnableWindow(g_rm_copy, g_rs.code[0] != 0);
    show_if(g_rm_q, asking);
    show_if(g_rm_yes, asking);
    show_if(g_rm_no, asking);
    if (asking) {
        set_text_if(g_rm_q, g_rs.question);
        set_text_if(g_rm_status, L"Get the host's mods? (Yours are kept as a backup.)");
    }
    room_panel_show(asking, playing);
    show_if(g_rm_start, host && !playing);
    EnableWindow(g_rm_start, g_rs.can_start);
    show_if(g_rm_kick, host && !playing && !asking && g_panel != PANEL_CHECK);
    set_text_if(g_rm_check, host ? L"Check games" : L"Game check");
    EnableWindow(g_rm_kick, g_room_sel >= 1 && g_rs.p[g_room_sel].here);
    show_if(g_rm_ready, !host && !asking && !playing && g_rs.phase == RP_ROOM);
    set_text_if(g_rm_ready, g_room->ready ? L"Not ready" : L"I'm ready");
    show_if(g_rm_leave, !asking);
    set_text_if(g_rm_leave, playing ? L"Leave match" : host ? L"Close room" : L"Leave room");
    show_if(g_rm_hint, !asking);
    if (playing) {
        swprintf(t, 600, L"%u PCs. The match is on: play in the game window. F6 in the game: chat, quick "
                         L"messages, what's on screen. To leave the match, press F8 in the game (or Leave match "
                         L"here): it ends for everyone.", g_rs.players);
        set_text_if(g_rm_hint, t);
    } else if (host) {
        set_text_if(g_rm_hint, L"Players join with the room code (up to 8 PCs; 4 play, the rest watch: see Ports). "
                               L"To remove someone, pick their row, then Remove player. Controller: D-pad moves, "
                               L"A presses, B goes back, Y quick messages, Start = Start match.");
    } else {
        set_text_if(g_rm_hint, L"The host starts the match once everyone is ready. The game window stays dark until "
                               L"then. Controller: D-pad moves, A presses, B goes back, Y quick messages, Start = "
                               L"Ready.");
    }
    if (g_panel == PANEL_ADV) {  // room info
        const wchar_t* u = g_rs.upnp == 2 ? L"Router: the port is open (UPnP)."
                           : g_rs.upnp == 1 ? L"Router: asking it to open the port ..."
                           : g_rs.upnp == 3 ? L"Router: it didn't open the port. Friends can still join through the "
                                              L"room code (most home networks)."
                                            : L"Router: not asked (UPnP is off for this room).";
        set_text_if(g_adv_local, g_rs.local_addr[0] ? g_rs.local_addr : L"(not known)");
        set_text_if(g_adv_ext, g_rs.ext_addr[0] ? g_rs.ext_addr : L"(finding it ...)");
        set_text_if(g_adv_router, u);
    }
    if (g_rs.chat_n != g_chat_seen) {  // new chat lines: the window text holds the newest few (tests read it)
        static wchar_t all[6000];  // (16 lines: a join adds a Ports line too)
        uint32_t first = g_rs.chat_n > 16 ? g_rs.chat_n - 16 : 0;
        all[0] = 0;
        for (uint32_t i = first; i < g_rs.chat_n; i++) {
            const RoomLine* l = &g_rs.chat[i % ROOM_CHAT_LINES];
            size_t k = wcslen(all);
            swprintf(all + k, 6000 - k, L"%ls%ls%ls%ls", k ? L" | " : L"", l->kind == RL_CHAT ? l->name : L"",
                     l->kind == RL_CHAT ? L": " : L"", l->text);
        }
        SetWindowTextW(g_rm_chat, all);
        g_chat_seen = g_rs.chat_n;
    }
    {  // the table as text (tests read it): "row: cell, cell | ..."
        wchar_t all[2400] = L"";
        for (uint32_t i = 0; i < g_rs.check_n && i < ROOM_CHECK_ROWS; i++) {
            size_t k = wcslen(all);
            swprintf(all + k, 2400 - k, L"%ls%ls:", k ? L" | " : L"", g_rs.check[i].name);
            for (int s = 0; s < ROOM_SEATS; s++) {
                const RoomCell* c = &g_rs.check[i].c[s];
                k = wcslen(all);
                if (c->state != CK_NONE)
                    swprintf(all + k, 2400 - k, L" %ls%ls", c->state == CK_DIFF ? L"!" : L"", c->text);
            }
        }
        set_text_if(g_rm_ctable, all);
    }
    InvalidateRect(g_rm_list, NULL, FALSE);
    InvalidateRect(g_rm_chat, NULL, FALSE);
    InvalidateRect(g_rm_ctable, NULL, FALSE);
}

static void copy_text(const wchar_t* s, HWND button) {
    HGLOBAL g;
    size_t n = (wcslen(s) + 1) * sizeof(wchar_t);
    if (!s[0] || !OpenClipboard(g_win)) return;
    EmptyClipboard();
    if ((g = GlobalAlloc(GMEM_MOVEABLE, n))) {
        memcpy(GlobalLock(g), s, n);
        GlobalUnlock(g);
        SetClipboardData(CF_UNICODETEXT, g);
    }
    CloseClipboard();
    SetWindowTextW(button, L"Copied");
}

// Send one chat line through the game (the DLL takes it: chat_seq / chat_taken).
static void room_say(const wchar_t* text) {
    wchar_t t[ROOM_CHAT_MAX + 1];
    DWORD t0 = GetTickCount();
    if (!g_room || g_rs.phase < RP_ROOM || g_rs.phase >= RP_ENDED) return;
    wcsncpy(t, text, ROOM_CHAT_MAX);
    t[ROOM_CHAT_MAX] = 0;
    if (!t[0]) return;
    while (g_room->chat_taken != g_room->chat_seq && GetTickCount() - t0 < 500) Sleep(10);  // the last one taken
    if (g_room->chat_taken != g_room->chat_seq) return;
    memcpy((void*)g_room->chat_out, t, sizeof t);
    MemoryBarrier();
    InterlockedIncrement(&g_room->chat_seq);
}

static void room_panel(int p) {
    g_panel = p;
    if (p == PANEL_QUICK) {
        set_text_if(g_rm_panel_t, L"Quick messages: pick one (A or double-click) to send it.");
        SendMessageW(g_rm_qlist, LB_SETCURSEL, 0, 0);
    } else if (p == PANEL_ADV) {
        wchar_t b[16];
        set_text_if(g_rm_panel_t, g_rs.host && g_rs.phase != RP_PLAYING ? L"Advanced: this room's connection"
                                                                           : L"Advanced: what the game shows in the match");
        swprintf(b, 16, L"%d", room_port());
        SetWindowTextW(g_adv_port, b);
        SendMessageW(g_adv_upnp, BM_SETCHECK, room_upnp() ? BST_CHECKED : BST_UNCHECKED, 0);
        SetWindowTextW(g_adv_cl, L"Copy");
        SetWindowTextW(g_adv_ce, L"Copy");
    } else if (p == PANEL_PORTS) {
        set_text_if(g_rm_panel_t, g_rs.phase == RP_PLAYING ? L"Ports: give a port to another PC's controller"
                                                           : L"Ports: who plays which of the game's 4 controller ports");
        g_pt_shown = 0xFFFFFFFFu;  // (fill the lists now)
        g_pt_sig[0] = 0;
        room_ports_tick();
    } else if (p == PANEL_KICK) {
        wchar_t t[200];
        swprintf(t, 200, L"Remove %ls from the room? They can't come back to this room. Reason they will see:",
                 g_rs.p[g_kick_seat].name[0] ? g_rs.p[g_kick_seat].name : L"this player");
        set_text_if(g_rm_panel_t, t);
        SendMessageW(g_rm_kwhy, CB_SETCURSEL, 0, 0);
    }
    room_panel_show(g_rs.phase == RP_MODS_ASK, g_rs.phase == RP_PLAYING);
    SetFocus(p == PANEL_QUICK ? g_rm_qlist : p == PANEL_ADV ? (g_rs.host && g_rs.phase != RP_PLAYING ? g_adv_cl : g_ov_chk[0])
             : p == PANEL_KICK ? g_rm_kwhy
             : p == PANEL_PORTS ? g_pt_cb[0]
             : p == PANEL_CHECK ? (g_rs.host ? g_rm_recheck : g_rm_cback) : g_rm_edit);
    InvalidateRect(g_win, NULL, TRUE);
}

static void room_save_adv(void) {  // Advanced's settings -> launcher.ini (when the panel closes)
    wchar_t b[16];
    int port;
    GetWindowTextW(g_adv_port, b, 16);
    port = _wtoi(b);
    if (port >= 1024 && port <= 65535) {
        swprintf(b, 16, L"%d", port);
        WritePrivateProfileStringW(L"launcher", L"port", b, g_ini);
    }
    WritePrivateProfileStringW(L"launcher", L"upnp",
                               SendMessageW(g_adv_upnp, BM_GETCHECK, 0, 0) == BST_CHECKED ? L"1" : L"0", g_ini);
}

// The room page's buttons. 1 = it was one of them.
static int room_command(int id, int code) {
    if (!g_room) return 0;
    switch (id) {
    case ID_ROOM_COPY:
        copy_text(g_rs.code, g_rm_copy);
        return 1;
    case ID_ROOM_COPY_LOCAL:
        copy_text(g_rs.local_addr, g_adv_cl);
        return 1;
    case ID_ROOM_COPY_EXT:
        copy_text(g_rs.ext_addr, g_adv_ce);
        return 1;
    case ID_ROOM_MANUAL:
        InterlockedExchange(&g_room->cmd_manual, 1);
        return 1;
    case ID_ROOM_ADV:
        if (g_panel == PANEL_ADV) {
            room_save_adv();
            room_panel(PANEL_CHAT);
        } else {
            room_panel(PANEL_ADV);
        }
        return 1;
    case ID_ROOM_BACK:
        if (g_panel == PANEL_ADV) room_save_adv();
        room_panel(PANEL_CHAT);
        return 1;
    case ID_ROOM_PORT:
    case ID_ROOM_UPNP:
        return 1;
    case ID_ROOM_BAUTO:
    case ID_ROOM_BMINUS:
    case ID_ROOM_BPLUS: {
        wchar_t b[16];
        int now = g_buf_set ? g_buf_set : g_rs.phase == RP_PLAYING && g_rs.delay_now ? (int)g_rs.delay_now
                                                                                       : (int)g_rs.delay_suggest;
        if (now < 1) now = 2;
        if (id == ID_ROOM_BAUTO) g_buf_set = SendMessageW(g_rm_bauto, BM_GETCHECK, 0, 0) == BST_CHECKED ? 0 : now;
        else g_buf_set = now + (id == ID_ROOM_BPLUS ? 1 : -1);
        if (g_buf_set < 0) g_buf_set = 0;
        if (id != ID_ROOM_BAUTO && g_buf_set < 1) g_buf_set = 1;
        if (g_buf_set > 20) g_buf_set = 20;
        InterlockedExchange(&g_room->delay_set, g_buf_set);
        swprintf(b, 16, L"%d", g_buf_set);
        WritePrivateProfileStringW(L"launcher", L"buffer", b, g_ini);
        room_read();
        room_buffer_tick(0);
        return 1;
    }
    case ID_ROOM_OV0:
    case ID_ROOM_OV1:
    case ID_ROOM_OV2:
    case ID_ROOM_OV3: {
        wchar_t b[16];
        g_ov_flags ^= 1 << (id - ID_ROOM_OV0);
        InterlockedExchange(&g_room->overlay, (long)(0x80000000UL | (unsigned)g_ov_flags));
        swprintf(b, 16, L"%d", g_ov_flags);
        WritePrivateProfileStringW(L"launcher", L"overlay", b, g_ini);
        room_read();
        return 1;
    }
    case ID_ROOM_SAVE: {
        wchar_t b[16];
        int k = (int)SendMessageW(g_rm_save, CB_GETCURSEL, 0, 0);
        if (code != CBN_SELCHANGE || k < SAVE_HOST || k > SAVE_KEEP) return 1;
        g_save_set = k;
        InterlockedExchange(&g_room->save_mode, g_save_set);
        swprintf(b, 16, L"%d", g_save_set);
        WritePrivateProfileStringW(L"launcher", L"save", b, g_ini);
        return 1;
    }
    case ID_ROOM_MODE: {
        wchar_t b[16];
        int k = (int)SendMessageW(g_rm_mode, CB_GETCURSEL, 0, 0);
        if (code != CBN_SELCHANGE || k < 0 || k >= MODE_COUNT) return 1;
        g_mode_set = k;
        InterlockedExchange(&g_room->mode_set, g_mode_set);
        swprintf(b, 16, L"%d", g_mode_set);
        WritePrivateProfileStringW(L"launcher", L"mode", b, g_ini);
        return 1;
    }
    case ID_ROOM_RESTART:
        if (ask_yes(L"Restart the match from the start of the last turn?\n\nEvery game closes and opens again with "
                    L"your save as it was then, and everyone comes back to this room by itself. Then everyone "
                    L"picks the save file and continues the party in the game's menu."))
            InterlockedExchange(&g_room->cmd_restart, 1);
        return 1;
    case ID_ROOM_GTAKE:
        InterlockedExchange(&g_room->golf_take, 1);
        return 1;
    case ID_ROOM_GGIVE: {
        int k = (int)SendMessageW(g_rm_ggive, CB_GETCURSEL, 0, 0);
        if (code != CBN_SELCHANGE || k < 0) return 1;
        InterlockedExchange(&g_room->golf_give, (long)SendMessageW(g_rm_ggive, CB_GETITEMDATA, k, 0) + 1);
        g_gg_pick_at = GetTickCount();
        return 1;
    }
    case ID_ROOM_PORTS:
        room_panel(g_panel == PANEL_PORTS ? PANEL_CHAT : PANEL_PORTS);
        return 1;
    case ID_ROOM_PAUTO:
        InterlockedExchange(&g_room->ports_on, 0);
        g_pt_pick_at = 0;
        g_pt_shown = 0xFFFFFFFFu;
        return 1;
    case ID_ROOM_PORT0:
    case ID_ROOM_PORT1:
    case ID_ROOM_PORT2:
    case ID_ROOM_PORT3: {
        int p = id - ID_ROOM_PORT0;
        LRESULT i = SendMessageW(g_pt_cb[p], CB_GETCURSEL, 0, 0);
        if (code != CBN_SELCHANGE || i < 0) return 1;
        if (!g_room->ports_on) {  // from automatic: start from the ports in use
            for (int q = 0; q < 4; q++) InterlockedExchange(&g_room->ports_set[q], (long)((g_rs.port_map >> (8 * q)) & 0xFF));
        }
        InterlockedExchange(&g_room->ports_set[p], (long)SendMessageW(g_pt_cb[p], CB_GETITEMDATA, (WPARAM)i, 0));
        InterlockedExchange(&g_room->ports_on, 1);
        g_pt_pick_at = GetTickCount();
        return 1;
    }
    case ID_ROOM_REPLAY:
        g_keep_replay = SendMessageW(g_rm_replay, BM_GETCHECK, 0, 0) == BST_CHECKED;
        WritePrivateProfileStringW(L"launcher", L"replay", g_keep_replay ? L"1" : L"0", g_ini);
        return 1;
    case ID_ROOM_START:
        if (g_rs.can_start) InterlockedExchange(&g_room->cmd_start, 1);
        return 1;
    case ID_ROOM_KICK:
        if (g_room_sel < 1 || !g_rs.p[g_room_sel].here) return 1;
        g_kick_seat = g_room_sel;
        room_panel(PANEL_KICK);
        return 1;
    case ID_ROOM_KICK_WHY:
        return 1;
    case ID_ROOM_CHECK:
        room_panel(g_panel == PANEL_CHECK ? PANEL_CHAT : PANEL_CHECK);
        return 1;
    case ID_ROOM_RECHECK:
        if (g_rs.host && g_rs.phase == RP_ROOM && GetTickCount() - g_recheck_at > 3000) {
            g_recheck_at = GetTickCount();
            InterlockedExchange(&g_room->cmd_check, 1);
            room_panel_show(0, 0);
        }
        return 1;
    case ID_ROOM_KICK_GO: {
        wchar_t why[80];
        if (g_kick_seat < 1 || !g_rs.p[g_kick_seat].here) {
            room_panel(PANEL_CHAT);
            return 1;
        }
        GetWindowTextW(g_rm_kwhy, why, 80);
        if (!wcscmp(why, KICK_WHY[0])) why[0] = 0;
        memcpy((void*)g_room->kick_reason, why, sizeof why);
        MemoryBarrier();
        InterlockedExchange(&g_room->cmd_kick, g_kick_seat + 1);
        g_room_sel = -1;
        g_kick_seat = -1;
        room_panel(PANEL_CHAT);
        return 1;
    }
    case ID_ROOM_SEND: {
        wchar_t t[ROOM_CHAT_MAX + 1];
        GetWindowTextW(g_rm_edit, t, ROOM_CHAT_MAX + 1);
        room_say(t);
        SetWindowTextW(g_rm_edit, L"");
        if (g_panel != PANEL_CHAT) room_panel(PANEL_CHAT);
        return 1;
    }
    case ID_ROOM_QUICK:
        room_panel(g_panel == PANEL_QUICK ? PANEL_CHAT : PANEL_QUICK);
        return 1;
    case ID_ROOM_QLIST:
        if (code == LBN_DBLCLK || code == 0x7FFF) {  // (0x7FFF: A on a controller, or Enter)
            int i = (int)SendMessageW(g_rm_qlist, LB_GETCURSEL, 0, 0);
            if (i >= 0 && i < (int)(sizeof QUICK / sizeof *QUICK)) room_say(QUICK[i]);
            room_panel(PANEL_CHAT);
        }
        return 1;
    case ID_ROOM_CHATEDIT:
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

// The yellow frame around the control that has the focus (mouse, keyboard or controller), drawn on the page.
static void room_paint_focus(HDC dc) {
    HWND f = GetFocus();
    RECT r;
    HPEN pen;
    if (!g_room_shown || !f || GetParent(f) != g_win || !IsWindowVisible(f)) return;
    GetWindowRect(f, &r);
    MapWindowPoints(NULL, g_win, (POINT*)&r, 2);
    InflateRect(&r, S(3), S(3));
    pen = CreatePen(PS_SOLID, S(3), RGB(235, 170, 0));
    SelectObject(dc, pen);
    SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, r.left, r.top, r.right, r.bottom);
    DeleteObject(pen);
}

#include "pad.c"
