// Mario Party 3 Online: the launcher (netplay Phase 4 step 2). One .exe that replaces the test package's .bat files.
//
// Put it in any folder. It keeps everything next to itself, in "MP3 Online\":
//   - the online copy of the game: a portable copy (portable.txt), so its settings, save and mods stay in that
//     folder and the normal game is never touched;
//   - launcher.ini: the last answers and where the normal game is.
// First run: finds the normal game (this folder, the one above it, or asks for MarioParty3Recompiled.exe) and copies
// the stored ROM copy, settings, save, mods and mod list into the online copy, all on this PC. The game program comes
// from the recomp's own GitHub release instead, the version this launcher was tested with (gamever.c; 0.2.1+), so
// every player has the same one whatever version their normal game is. Nothing else is downloaded, and nothing is
// sent anywhere by the launcher itself, except the update check (update.c: asks GitHub for the newest version;
// downloads it only when the player clicks Update).
// Every start: writes the netplay mod packed inside this .exe into the copy (a newer launcher = a newer mod), puts
// mods got from a host in place (mods_incoming\install.cmd, made by the netplay mod), sets the MP3NET_* answers the
// netplay mod reads (the same ones the .bat files set) and starts the game with --boot (no game menu). The host's
// invite code then appears in the netplay mod's own "codes" window over the game.
// Version 0.2.0 (Phase 5): the invite code is short and is all a player needs (the rest goes through the netplay
// mod's mailbox; the host gives out the player numbers). A long manual code (the host's "Manual codes" button)
// still works: then the player number box appears. After a hosted game closes, the launcher removes the router
// forward the game asked for (upnp.c; the game itself can't while it closes).
//
// For tests (tools/np_launcher_test.py, np_room_test.py): --game <MarioParty3Recompiled.exe> --host N | --join CODE
// [--player P], --name NAME, --start (press the big button at once; with --host N > 0 also Start match once N are in
// the room), --ready (a player presses Ready at once), --yes (answer Yes to questions, the mods question too). MP3_EXTRA replaces --boot on the game's command
// line; other MP3NET_* test settings in the environment (MP3NET_CODE_DIR, MP3NET_FAKE_PAD ...) pass through.
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>  // (upnp.c)
#include <ws2tcpip.h>
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <stdint.h>

#define PORT 27016          // the same as the test package (tools/np_package.py)
#define RES_NRM 101         // packed files (launcher.rc)
#define RES_DLL 102
#define RES_NOISE 103
#define WM_APP_GAME_END (WM_APP + 1)
#define WM_APP_COPY_DONE (WM_APP + 2)
#define WM_APP_STATUS (WM_APP + 3)

enum { ID_HOST = 10, ID_JOIN, ID_PLAYERS, ID_CODE, ID_PLAYER, ID_START, ID_SETTINGS, ID_RECOPY, ID_LOGS, ID_PASTE, ID_UPDATE,
       ID_NAME, ID_REPLAYS };

static wchar_t g_self_dir[MAX_PATH], g_online[MAX_PATH], g_ini[MAX_PATH], g_game_dir[MAX_PATH];
static HWND g_win, g_host, g_join, g_code, g_player, g_start, g_settings, g_recopy, g_status, g_replays;
static HWND g_lbl_code, g_lbl_player, g_where, g_paste, g_name, g_title;
static HFONT g_font, g_font_big;
static int g_dpi = 96;
static HANDLE g_game;              // the running game (ours), or NULL
static int g_game_online;          // 1 = started for online play, 0 = "Game settings"
static int g_busy;                 // copying
static int g_auto_start, g_auto_yes, g_auto_ask;  // (tests: --ask leaves the room's mods question to the test)
static int is_host(void);
static void show_player_row(void);
static wchar_t g_status_text[1024];
#include "../mp3_netplay/room_shared.h"
#include "../mp3_netplay/roomcode.h"
// the room page (room_ui.c, included further down)
static RoomShm* g_room;
static RoomShm g_rs;
static int g_room_shown;
static wchar_t g_room_last_code[64];
static void room_show(int on);
static void room_tick(void);
static int room_read(void);

static int S(int v) { return MulDiv(v, g_dpi, 96); }

static void status(const wchar_t* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vswprintf(g_status_text, sizeof g_status_text / sizeof(wchar_t), fmt, ap);
    va_end(ap);
    if (g_status) SetWindowTextW(g_status, g_status_text);
}

// (from a worker thread: the window thread sets the text)
static void status_bg(const wchar_t* text) {
    wchar_t* copy = _wcsdup(text);
    if (!PostMessageW(g_win, WM_APP_STATUS, 0, (LPARAM)copy)) free(copy);
}

static int th_box(const wchar_t* text, int yes_no);  // (theme.c: our Yes / No box)
static int ask_yes(const wchar_t* text) {
    if (g_auto_yes) return 1;
    return th_box(text, 1) == IDYES;
}

static void info_box(const wchar_t* text) {
    if (g_auto_yes) return;
    th_box(text, 0);
}

static int exists(const wchar_t* p) { return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }

static void path(wchar_t* out, const wchar_t* dir, const wchar_t* name) {
    swprintf(out, MAX_PATH, L"%ls\\%ls", dir, name);
}

// ---- files ----

static int copy_tree(const wchar_t* src, const wchar_t* dst) {  // a file or a whole folder; 1 = all copied
    WIN32_FIND_DATAW fd;
    wchar_t pat[MAX_PATH], s[MAX_PATH], d[MAX_PATH];
    HANDLE h;
    int ok = 1;
    DWORD a = GetFileAttributesW(src);
    if (a == INVALID_FILE_ATTRIBUTES) return 1;  // nothing there: nothing to copy
    if (!(a & FILE_ATTRIBUTE_DIRECTORY)) return CopyFileW(src, dst, FALSE) != 0;
    CreateDirectoryW(dst, NULL);
    path(pat, src, L"*");
    h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 1;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        path(s, src, fd.cFileName);
        path(d, dst, fd.cFileName);
        ok &= copy_tree(s, d);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return ok;
}

static void delete_tree(const wchar_t* p) {
    WIN32_FIND_DATAW fd;
    wchar_t pat[MAX_PATH], s[MAX_PATH];
    HANDLE h;
    DWORD a = GetFileAttributesW(p);
    if (a == INVALID_FILE_ATTRIBUTES) return;
    if (!(a & FILE_ATTRIBUTE_DIRECTORY)) {
        SetFileAttributesW(p, FILE_ATTRIBUTE_NORMAL);
        DeleteFileW(p);
        return;
    }
    path(pat, p, L"*");
    h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
            path(s, p, fd.cFileName);
            delete_tree(s);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(p);
}

static char* read_all(const wchar_t* p, DWORD* size) {
    HANDLE f = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    DWORD n = 0, got = 0;
    char* buf;
    if (f == INVALID_HANDLE_VALUE) return NULL;
    n = GetFileSize(f, NULL);
    buf = malloc(n + 1);
    if (buf && !ReadFile(f, buf, n, &got, NULL)) got = 0;
    CloseHandle(f);
    if (!buf) return NULL;
    buf[got] = 0;
    if (size) *size = got;
    return buf;
}

static int write_all(const wchar_t* p, const void* data, DWORD n) {
    HANDLE f = CreateFileW(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD put = 0;
    int ok;
    if (f == INVALID_HANDLE_VALUE) return 0;
    ok = WriteFile(f, data, n, &put, NULL) && put == n;
    CloseHandle(f);
    return ok;
}

// A file packed inside this .exe, written to p unless it is already the same. 1 = in place.
static int unpack(int id, const wchar_t* p) {
    HRSRC r = FindResourceW(NULL, MAKEINTRESOURCEW(id), (LPCWSTR)RT_RCDATA);
    HGLOBAL g;
    const void* data;
    DWORD n, have_n = 0;
    char* have;
    int same;
    if (!r || !(g = LoadResource(NULL, r)) || !(data = LockResource(g))) return 0;
    n = SizeofResource(NULL, r);
    have = read_all(p, &have_n);
    same = have && have_n == n && memcmp(have, data, n) == 0;
    free(have);
    return same || write_all(p, data, n);
}

// mods.json with the netplay mod turned on (added to "enabled_mods" and "mod_order" where missing).
static void json_add(char** js, const char* key) {
    char k[64], *p, *end, *out;
    size_t at;
    snprintf(k, sizeof k, "\"%s\"", key);
    p = strstr(*js, k);
    if (!p || !(p = strchr(p, '['))) return;
    end = strchr(p, ']');
    if (!end) return;
    *end = 0;
    if (strstr(p, "\"mp3_netplay\"")) {
        *end = ']';
        return;
    }
    *end = ']';
    p++;
    while (*p == ' ' || *p == '\r' || *p == '\n' || *p == '\t') p++;
    at = (size_t)(p - *js);
    out = malloc(strlen(*js) + 32);
    memcpy(out, *js, at);
    sprintf(out + at, *p == ']' ? "\"mp3_netplay\"" : "\"mp3_netplay\",\n        ");
    strcat(out, *js + at);
    free(*js);
    *js = out;
}

static int mods_json_netplay_on(void) {
    wchar_t p[MAX_PATH];
    char* js;
    int ok;
    path(p, g_online, L"mods.json");
    js = read_all(p, NULL);
    if (!js || !strstr(js, "\"enabled_mods\"")) {
        static const char fresh[] = "{\n    \"enabled_mods\": [\n        \"mp3_netplay\"\n    ],\n    \"mod_order\": [\n"
                                    "        \"mp3_netplay\"\n    ],\n    \"latest_game_mode\": \"\"\n}\n";
        free(js);
        return write_all(p, fresh, sizeof fresh - 1);
    }
    json_add(&js, "enabled_mods");
    json_add(&js, "mod_order");
    ok = write_all(p, js, (DWORD)strlen(js));
    free(js);
    return ok;
}

// ---- the normal game ----

static int is_game_dir(const wchar_t* dir) {
    wchar_t p[MAX_PATH];
    if (!dir[0] || _wcsicmp(dir, g_online) == 0) return 0;
    path(p, dir, L"MarioParty3Recompiled.exe");
    return exists(p);
}

static void data_dir_of(const wchar_t* game_dir, wchar_t* out) {  // where the normal game keeps settings, ROM, mods
    wchar_t p[MAX_PATH];
    path(p, game_dir, L"portable.txt");
    if (exists(p)) {
        wcscpy(out, game_dir);
        return;
    }
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", p, MAX_PATH)) p[0] = 0;
    path(out, p, L"MarioParty3Recompiled");
}

static int find_game(void) {
    wchar_t c[MAX_PATH], *slash;
    OPENFILENAMEW of;
    wchar_t file[MAX_PATH] = L"MarioParty3Recompiled.exe";
    if (is_game_dir(g_game_dir)) return 1;
    wcscpy(c, g_self_dir);
    if (is_game_dir(c)) goto found;
    if ((slash = wcsrchr(c, L'\\')) != NULL) {
        *slash = 0;
        if (is_game_dir(c)) goto found;
    }
    info_box(L"First time: the online copy of the game is made from your normal Mario Party 3: Recompiled.\n\n"
         L"In the next window, pick MarioParty3Recompiled.exe in your normal game folder.");
    memset(&of, 0, sizeof of);
    of.lStructSize = sizeof of;
    of.hwndOwner = g_win;
    of.lpstrFilter = L"Mario Party 3: Recompiled\0MarioParty3Recompiled.exe\0";
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH;
    of.lpstrTitle = L"Pick MarioParty3Recompiled.exe in your normal game folder";
    of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&of)) return 0;
    wcscpy(c, file);
    if ((slash = wcsrchr(c, L'\\')) != NULL) *slash = 0;
    if (!is_game_dir(c)) {
        info_box(L"That isn't a Mario Party 3: Recompiled folder (MarioParty3Recompiled.exe not found there).");
        return 0;
    }
found:
    wcscpy(g_game_dir, c);
    WritePrivateProfileStringW(L"launcher", L"game_dir", g_game_dir, g_ini);
    return 1;
}

// ---- making the online copy (worker thread) ----

static const wchar_t* PROGRAM[] = {L"MarioParty3Recompiled.exe", L"SDL2.dll", L"dxcompiler.dll", L"dxil.dll",
                                   L"recompcontrollerdb.txt", L"assets", L"LICENSE", L"recomplauncher.json"};
static const wchar_t* DATA[] = {L"controls.json", L"general.json", L"graphics.json", L"sound.json", L"saves",
                                L"mod_config", L"mods", L"mods.json", L"marioparty3.n64.us.1.0.z64"};
static wchar_t g_copy_err[512];
static int game_version_current(void);  // (gamever.c)
static int game_program_get(void);
static void aspect_original(void);

static DWORD WINAPI copy_thread(void* arg) {
    // 1 = first copy, 0 = "copy my normal game again", -1 = only get the game program (a newer tested version)
    int fresh = (int)(INT_PTR)arg;
    wchar_t data[MAX_PATH], s[MAX_PATH], d[MAX_PATH];
    int ok = 1;
    g_copy_err[0] = 0;
    CreateDirectoryW(g_online, NULL);
    // the game program: the tested version from the recomp's GitHub release (gamever.c), not the normal game's
    if (!game_version_current() && !game_program_get()) ok = 0;
    if (fresh < 0 || !ok) {
        PostMessageW(g_win, WM_APP_COPY_DONE, ok, fresh);
        return 0;
    }
    data_dir_of(g_game_dir, data);
    path(d, g_online, L"portable.txt");
    write_all(d, "", 0);
    status_bg(L"Copying your ROM copy, settings, save and mods ...");
    if (!fresh) {  // the mods as they are in the normal game: the old online ones (and any from a host) go
        path(d, g_online, L"mods");
        delete_tree(d);
        path(d, g_online, L"mods_incoming");
        delete_tree(d);
    }
    for (size_t i = 0; i < sizeof DATA / sizeof *DATA; i++) {
        path(s, data, DATA[i]);
        path(d, g_online, DATA[i]);
        if (!copy_tree(s, d) && !g_copy_err[0]) {
            ok = 0;
            swprintf(g_copy_err, 512, L"couldn't copy %ls", DATA[i]);
        }
    }
    path(d, g_online, L"mods");
    CreateDirectoryW(d, NULL);
    path(d, g_online, L"netplay-files");
    CreateDirectoryW(d, NULL);
    path(d, g_online, L"netplay-logs");
    CreateDirectoryW(d, NULL);
    PostMessageW(g_win, WM_APP_COPY_DONE, ok, fresh);
    return 0;
}

static int copy_made(void) {
    wchar_t p[MAX_PATH];
    path(p, g_online, L"MarioParty3Recompiled.exe");
    return exists(p);
}

static void set_buttons(void);

static void start_copy(int fresh) {
    g_busy = 1;
    set_buttons();
    CloseHandle(CreateThread(NULL, 0, copy_thread, (void*)(INT_PTR)fresh, 0, NULL));
}

// ---- starting the game ----

static int install_pending(void) {
    wchar_t p[MAX_PATH];
    swprintf(p, MAX_PATH, L"%ls\\mods_incoming\\install.cmd", g_online);
    return exists(p);
}

// Mods got from a host: install.cmd puts them in place (it starts itself when the game closes; this also runs it,
// it lets only one copy work). Waits up to 2 minutes. 1 = nothing left to do.
static int run_install(void) {
    wchar_t p[MAX_PATH], cmd[MAX_PATH + 32], inc[MAX_PATH];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    if (!install_pending()) return 1;
    swprintf(inc, MAX_PATH, L"%ls\\mods_incoming", g_online);
    path(p, inc, L"install.cmd");
    swprintf(cmd, sizeof cmd / sizeof(wchar_t), L"cmd.exe /c \"\"%ls\"\"", p);
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, inc, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 120000);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    for (int i = 0; i < 40 && install_pending(); i++) Sleep(250);  // (another copy of it may still be finishing)
    return !install_pending();
}

static DWORD WINAPI wait_thread(void* h) {
    WaitForSingleObject((HANDLE)h, INFINITE);
    PostMessageW(g_win, WM_APP_GAME_END, 0, 0);
    return 0;
}

static const wchar_t* NET_VARS[] = {L"MP3NET_HOST", L"MP3NET_SEATS", L"MP3NET_CODES", L"MP3NET_JOIN", L"MP3NET_SEAT",
                                    L"MP3NET_LOCAL_PORT", L"MP3NET_KEY", L"MP3NET_LOG", L"MP3NET_NOISE",
                                    L"MP3NET_RECORD", L"MP3NET_SNAPS", L"MP3NET_ROOM", L"MP3NET_NAME",
                                    L"MP3NET_REPLAY"};
static void room_reset(const wchar_t* player_name);  // (room_ui.c)
static int room_port(void);                         // (room_ui.c: Advanced's network port and router setting)
static int room_upnp(void);
static wchar_t g_player_name[ROOM_NAME_MAX + 1];
// Lobby v2 group 4: the match just played (its logs folder has inputs.rec), and a replay to play
static wchar_t g_match_logdir[MAX_PATH], g_match_names[160];
static int g_match_played, g_match_host;
static wchar_t g_replay_file[MAX_PATH];  // set: launch() plays this replay (no room)
static int g_game_replay;                // the game open now plays a replay
static int g_mk_dy_from = 1 << 30, g_mk_dy;  // mk: controls from this y on go g_mk_dy further down (room_build)
static int g_save_set;                   // host: the save setting (SAVE_*; launcher.ini "save")
static int g_keep_replay = 1;            // keep a replay of each match (launcher.ini "replay")

static void setenv_int(const wchar_t* k, int v) {
    wchar_t b[16];
    swprintf(b, 16, L"%d", v);
    SetEnvironmentVariableW(k, b);
}

static int launch(int online, int host, const wchar_t* code, int player) {
    wchar_t exe[MAX_PATH], cmd[2048], extra[512], logdir[MAX_PATH], p[MAX_PATH], stamp[64];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    SYSTEMTIME t;
    for (size_t i = 0; i < sizeof NET_VARS / sizeof *NET_VARS; i++) SetEnvironmentVariableW(NET_VARS[i], NULL);
    if (!run_install()) {
        status(L"The host's mods couldn't be put in place yet (a file is still in use). Wait a moment and click "
               L"Start again.");
        return 0;
    }
    // the netplay mod packed in this launcher
    path(p, g_online, L"mods");
    CreateDirectoryW(p, NULL);
    swprintf(p, MAX_PATH, L"%ls\\mods\\mp3_netplay.nrm", g_online);
    if (!unpack(RES_NRM, p)) goto locked;
    swprintf(p, MAX_PATH, L"%ls\\mods\\mp3_netplay.dll", g_online);
    if (!unpack(RES_DLL, p)) goto locked;
    path(p, g_online, L"netplay-files");
    CreateDirectoryW(p, NULL);
    swprintf(p, MAX_PATH, L"%ls\\netplay-files\\noise.txt", g_online);
    unpack(RES_NOISE, p);
    if (!mods_json_netplay_on()) goto locked;
    aspect_original();  // the same picture shape on every PC (gamever.c)
    {  // tests only (MP3ONLINE_TEST_MUTE=1): the online copy muted, so rehearsals on the user's PC stay quiet
        wchar_t m[4];
        if (GetEnvironmentVariableW(L"MP3ONLINE_TEST_MUTE", m, 4) && m[0] == L'1') {
            static const char quiet[] = "{\n    \"main_volume\": 0\n}\n";
            path(p, g_online, L"sound.json");
            write_all(p, quiet, sizeof quiet - 1);
        }
    }
    if (online) {
        GetLocalTime(&t);
        swprintf(stamp, 64, L"%04u-%02u-%02u_%02u-%02u-%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
                 t.wSecond);
        path(p, g_online, L"netplay-logs");
        CreateDirectoryW(p, NULL);
        if (host) swprintf(logdir, MAX_PATH, L"%ls\\netplay-logs\\%ls-host", g_online, stamp);
        else if (player) swprintf(logdir, MAX_PATH, L"%ls\\netplay-logs\\%ls-player%d", g_online, stamp, player);
        else swprintf(logdir, MAX_PATH, L"%ls\\netplay-logs\\%ls-join", g_online, stamp);
        CreateDirectoryW(logdir, NULL);
        SetEnvironmentVariableW(L"MP3NET_LOG", logdir);
        wcscpy(g_match_logdir, logdir);
        g_match_host = host;
        swprintf(p, MAX_PATH, L"%ls\\netplay-files\\noise.txt", g_online);
        SetEnvironmentVariableW(L"MP3NET_NOISE", p);
        path(p, logdir, L"inputs.rec");
        SetEnvironmentVariableW(L"MP3NET_RECORD", p);
        SetEnvironmentVariableW(L"MP3NET_SNAPS", L"16");
        room_reset(g_player_name);  // the room is shown here, in the launcher (room_ui.c)
        if (host) {
            // no player count: whoever is in the room when the host presses Start match plays
            setenv_int(L"MP3NET_HOST", room_port());
            {  // the router forward (Advanced): off = MP3NET_UPNP=0
                static int upnp_off_set;
                if (!room_upnp()) {
                    SetEnvironmentVariableW(L"MP3NET_UPNP", L"0");
                    upnp_off_set = 1;
                } else if (upnp_off_set) {
                    SetEnvironmentVariableW(L"MP3NET_UPNP", NULL);
                    upnp_off_set = 0;
                }
            }
            SetEnvironmentVariableW(L"MP3NET_CODES", L"1");
        } else {
            SetEnvironmentVariableW(L"MP3NET_JOIN", code);
            // short code (player 0): the host gives the number; long manual code: the one picked here
            if (player) setenv_int(L"MP3NET_SEAT", player - 1);
            // the same network port each time, so a restart (after getting the host's mods) keeps the reply code
            setenv_int(L"MP3NET_LOCAL_PORT", PORT + 10 + player);
        }
    }
    g_game_replay = !online && g_replay_file[0];
    if (g_game_replay) {  // a replay: the game plays the recording (its own logs folder, for replay.txt)
        GetLocalTime(&t);
        swprintf(stamp, 64, L"%04u-%02u-%02u_%02u-%02u-%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
                 t.wSecond);
        path(p, g_online, L"netplay-logs");
        CreateDirectoryW(p, NULL);
        swprintf(logdir, MAX_PATH, L"%ls\\netplay-logs\\%ls-replay", g_online, stamp);
        CreateDirectoryW(logdir, NULL);
        SetEnvironmentVariableW(L"MP3NET_LOG", logdir);
        swprintf(p, MAX_PATH, L"%ls\\netplay-files\\noise.txt", g_online);
        SetEnvironmentVariableW(L"MP3NET_NOISE", p);
        SetEnvironmentVariableW(L"MP3NET_REPLAY", g_replay_file);
    }
    path(exe, g_online, L"MarioParty3Recompiled.exe");
    if (!GetEnvironmentVariableW(L"MP3_EXTRA", extra, 512))
        wcscpy(extra, online || g_game_replay ? L"--boot" : L"");
    swprintf(cmd, 2048, L"\"%ls\" %ls", exe, extra);
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, 0, NULL, g_online, &si, &pi)) {
        status(L"Couldn't start the game (error %lu).", GetLastError());
        return 0;
    }
    CloseHandle(pi.hThread);
    g_game = pi.hProcess;
    g_game_online = online;
    CloseHandle(CreateThread(NULL, 0, wait_thread, g_game, 0, NULL));
    return 1;
locked:
    status(L"Couldn't update the online copy's files: is its game still open? Close it and click Start again.");
    return 0;
}

#include "update.c"
#include "gamever.c"

// ---- the window ----

static int is_host(void) { return SendMessageW(g_host, BM_GETCHECK, 0, 0) == BST_CHECKED; }

static void set_buttons(void) {
    int idle = !g_game && !g_busy, host = is_host();
    EnableWindow(g_start, idle);
    EnableWindow(g_settings, idle);
    EnableWindow(g_replays, idle);
    EnableWindow(g_recopy, idle && copy_made());
    EnableWindow(g_update, idle);
    EnableWindow(g_host, idle);
    EnableWindow(g_join, idle);
    EnableWindow(g_name, idle);
    SetWindowTextW(g_start, host ? L"Open my room" : L"Join room");
    EnableWindow(g_code, idle && !host);
    EnableWindow(g_paste, idle && !host);
    EnableWindow(g_player, idle && !host);
    EnableWindow(g_lbl_code, !host);
    EnableWindow(g_lbl_player, !host);
    show_player_row();
}

static void show_where(void) {
    wchar_t t[MAX_PATH + 64];
    swprintf(t, sizeof t / sizeof(wchar_t), L"Online copy: %ls", g_online);
    SetWindowTextW(g_where, t);
}

// The code as typed or pasted. 1 = a room code (written back as XXXX-XXXX-XXXX), 2 = a long manual invite code (spaces
// and line breaks dropped), 0 = not a code, -1 = a room code with a typo, -2 = a room code from launcher 0.3.0/0.4.0.
static int clean_code(wchar_t* code) {
    wchar_t* o = code;
    char a[256];
    uint8_t secret[RC_SECRET];
    int dashes = 0, n = 0, r;
    for (wchar_t* c = code; *c; c++) {
        if (*c == L' ' || *c == L'\t' || *c == L'\r' || *c == L'\n') continue;
        if (*c == L'-') dashes++;
        else if (!iswalnum(*c) || *c > 127) return 0;
        *o++ = *c;
        n++;
    }
    *o = 0;
    if (dashes >= 4 && n >= 25) return 2;
    for (n = 0; code[n] && n < 255; n++) a[n] = (char)code[n];
    a[n] = 0;
    r = rc_read(a, secret);
    if (r == RC_OK) {
        char c[16];
        rc_make(secret, c);
        swprintf(code, 16, L"%hs", c);
    }
    return r == RC_OK ? 1 : r;
}

// The player-number box: only for a long manual code.
static void show_player_row(void) {
    wchar_t c[256];
    int show;
    GetWindowTextW(g_code, c, 256);
    show = !is_host() && clean_code(c) == 2;
    ShowWindow(g_player, show ? SW_SHOW : SW_HIDE);
    ShowWindow(g_lbl_player, show ? SW_SHOW : SW_HIDE);
}

static int g_pending_start = 0;  // 1 = Start was clicked before the first copy was made: start once it is done

static void do_start(void) {
    wchar_t code[256], nm[64];
    int host = is_host();
    int player = (int)SendMessageW(g_player, CB_GETCURSEL, 0, 0) + 2, kind;
    GetWindowTextW(g_name, nm, 64);
    {  // the name: what the others see in the room (spaces at the ends dropped)
        wchar_t* a = nm;
        size_t n;
        while (*a == L' ') a++;
        n = wcslen(a);
        while (n && a[n - 1] == L' ') a[--n] = 0;
        if (!*a) {
            status(L"Type your name first (the others see it in the room).");
            SetFocus(g_name);
            return;
        }
        a[ROOM_NAME_MAX] = 0;
        wcscpy(g_player_name, a);
        WritePrivateProfileStringW(L"launcher", L"name", g_player_name, g_ini);
    }
    GetWindowTextW(g_code, code, 256);
    kind = clean_code(code);
    if (!host && kind <= 0) {
        status(kind == RC_TYPO ? L"That room code has a typo: check it with your host (codes never have 0, O, 1 or I)."
               : kind == RC_OLD ? L"That code is from an older version of Mario Party 3 Online. Your host needs the "
                                  L"same version as you (%hs): ask them to update."
               : code[0]        ? L"That isn't a room code. Paste the whole code your host sent, like K7PM-4XQ2-HT9C."
                                : L"Paste the room code from your host first, like K7PM-4XQ2-HT9C.",
               LAUNCHER_VERSION);
        SetFocus(g_code);
        return;
    }
    if (!host) SetWindowTextW(g_code, code);
    WritePrivateProfileStringW(L"launcher", L"mode", host ? L"host" : L"join", g_ini);
    {
        wchar_t b[8];
        swprintf(b, 8, L"%d", player);
        WritePrivateProfileStringW(L"launcher", L"player", b, g_ini);
    }
    if (!host && kind == 1) player = 0;  // (short code: the host gives the number)
    WritePrivateProfileStringW(L"launcher", L"invite", host ? L"" : code, g_ini);
    if (!copy_made()) {
        if (!find_game()) {
            status(L"No online copy yet: click Start again and pick MarioParty3Recompiled.exe in your normal game "
                   L"folder.");
            return;
        }
        g_pending_start = 1;
        start_copy(1);
        return;
    }
    if (!game_version_current()) {  // this launcher plays a newer game version: get it first
        g_pending_start = 1;
        start_copy(-1);
        return;
    }
    if (launch(1, host, code, player)) {
        wcscpy(g_room_last_code, host ? L"" : code);
        if (!host && player)
            status(L"Joining as player %d with a manual code. A \"codes\" window opens over the game:\n"
                   L"click Copy and send your REPLY code back to the host (same chat).", player);
        room_show(1);
        room_tick();
    }
    set_buttons();
}

// After a hosted game: remove the router forward it asked for (its details: saves\mp3_netplay\upnp.txt), on a
// thread with short timeouts. The file goes once the router no longer has it.
static void say(const char* fmt, ...) { (void)fmt; }
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"  // (the launcher only removes forwards)
#include "../mp3_netplay/upnp.c"
#pragma clang diagnostic pop
static DWORD WINAPI unforward_thread(void* arg) {
    char p[MAX_PATH], args[300], out[2048];
    unsigned port = 0;
    int err = 0;
    FILE* f;
    (void)arg;
    snprintf(p, sizeof p, "%ls\\saves\\mp3_netplay\\upnp.txt", g_online);
    if (!(f = fopen(p, "r"))) return 0;
    if (fscanf(f, "%511s %127s %u", g_upnp_ctrl, g_upnp_svc, &port) != 3) port = 0;
    fclose(f);
    snprintf(args, sizeof args,
             "<NewRemoteHost></NewRemoteHost><NewExternalPort>%u</NewExternalPort><NewProtocol>UDP</NewProtocol>", port);
    if (port && (upnp_soap("DeletePortMapping", args, out, sizeof out, &err) == 200 || err == 714)) DeleteFileA(p);
    return 0;
}

static DWORD g_game_exit;  // the game's exit code (0 = closed itself or normally; else a crash)

static int copy_file(const wchar_t* from, const wchar_t* to) {
    return CopyFileW(from, to, FALSE) != 0;
}
static int same_file(const wchar_t* a, const wchar_t* b) {  // 1 = both there and the same bytes
    char x[4096], y[4096];
    size_t n, m;
    int same = 1;
    FILE* f = _wfopen(a, L"rb");
    FILE* g = _wfopen(b, L"rb");
    if (!f || !g) same = 0;
    while (same) {
        n = fread(x, 1, sizeof x, f);
        m = fread(y, 1, sizeof y, g);
        if (n != m || memcmp(x, y, n)) same = 0;
        if (!n) break;
    }
    if (f) fclose(f);
    if (g) fclose(g);
    return same;
}

// Lobby v2 group 4, after a played online match: the replay into the Replays folder; the host with "Host's (kept)"
// is asked whether to keep what the match saved. Adds a sentence to `say` (the page's status).
static void after_match(wchar_t* say, size_t say_n) {
    wchar_t from[MAX_PATH], to[MAX_PATH], dir[MAX_PATH], nm[160], stamp[64];
    SYSTEMTIME t;
    size_t k = 0;
    GetLocalTime(&t);
    swprintf(stamp, 64, L"%04u-%02u-%02u %02u-%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute);
    say[0] = 0;
    path(from, g_match_logdir, L"inputs.rec");
    if (g_keep_replay && exists(from)) {
        for (const wchar_t* c = g_match_names; *c && k < 100; c++)  // (no characters a file name can't have)
            nm[k++] = wcschr(L"\\/:*?\"<>|", *c) ? L'_' : *c;
        nm[k] = 0;
        path(dir, g_online, L"Replays");
        CreateDirectoryW(dir, NULL);
        swprintf(to, MAX_PATH, L"%ls\\%ls%ls%ls.mp3replay", dir, stamp, nm[0] ? L" - " : L"", nm);
        if (copy_file(from, to))
            swprintf(say, say_n, L"The replay is kept: Replays (on the first page) plays it.");
    }
    if (g_match_host && g_save_set == SAVE_KEEP) {
        wchar_t normal[MAX_PATH], data[MAX_PATH], bak[MAX_PATH], own[MAX_PATH], line[400];
        int test = GetEnvironmentVariableW(L"MP3ONLINE_TEST_NORMAL_SAVE", normal, MAX_PATH) != 0;
        swprintf(from, MAX_PATH, L"%ls\\saves\\mp3_netplay\\online.bin", g_online);
        swprintf(own, MAX_PATH, L"%ls\\saves\\marioparty3.n64.us.1.0.bin", g_online);
        if (!test) {
            data_dir_of(g_game_dir, data);
            swprintf(normal, MAX_PATH, L"%ls\\saves\\marioparty3.n64.us.1.0.bin", data);
        }
        line[0] = 0;
        if (!exists(from)) {
            swprintf(line, 400, L"This match's save wasn't found, so nothing was kept.");
        } else if (same_file(from, normal)) {
            swprintf(line, 400, L"The match didn't change the save: nothing to keep.");
        } else if (!test && g_auto_yes) {  // (tests without the override never touch the real save)
            swprintf(line, 400, L"(Test: the normal save was left alone.)");
        } else if (ask_yes(L"Keep what this match saved (unlocks, records, stars) in your normal game?\n\n"
                           L"Your normal save is backed up first (in the online copy's \"save-backups\" folder). "
                           L"If your normal game is open, close it first.")) {
            path(dir, g_online, L"save-backups");
            CreateDirectoryW(dir, NULL);
            swprintf(bak, MAX_PATH, L"%ls\\%ls normal.bin", dir, stamp);
            if (exists(normal) && !copy_file(normal, bak)) {
                swprintf(line, 400, L"Couldn't back up your normal save, so it was left alone.");
            } else if (copy_file(from, normal)) {
                copy_file(from, own);  // the online copy's own save too (the next match starts from it)
                swprintf(line, 400, L"This match's save is now your normal save (the old one is in save-backups).");
            } else {
                swprintf(line, 400, L"Couldn't write your normal save (is the game open?). It was left alone.");
            }
        } else {
            swprintf(line, 400, L"This match's save was not kept.");
        }
        if (line[0]) {
            size_t n = wcslen(say);
            swprintf(say + n, say_n - n, L"%ls%ls", n ? L" " : L"", line);
        }
    }
}

static void game_ended_status(int online, int phase, const wchar_t* why);
static void game_ended(void) {
    int online = g_game_online, phase = -1;
    wchar_t why[400] = L"";
    if (online) CloseHandle(CreateThread(NULL, 0, unforward_thread, NULL, 0, NULL));
    if (!GetExitCodeProcess(g_game, &g_game_exit)) g_game_exit = 0;
    CloseHandle(g_game);
    g_game = NULL;
    if (online && room_read()) {
        phase = (int)g_rs.phase;
        wcscpy(why, g_rs.status);
    }
    if (online && phase == RP_REOPEN) {  // host: restart from the last turn (Lobby v2 group 7b): open the room again
        wchar_t from[MAX_PATH], to[MAX_PATH], code[64], plan[300];
        int ok;
        swprintf(from, MAX_PATH, L"%ls\\saves\\mp3_netplay\\online.bin", g_online);
        swprintf(to, MAX_PATH, L"%ls\\saves\\mp3_netplay\\restart.bin", g_online);
        wcscpy(code, g_rs.code);
        wcscpy(plan, g_rs.restart_plan);
        status(L"Restarting the match from the last turn: opening the room again ...");
        UpdateWindow(g_status);
        if (g_match_played && g_save_set != SAVE_KEEP) {  // (the replay of the match so far; a kept save waits for the end)
            wchar_t more[800];
            after_match(more, 800);
        }
        g_match_played = 0;
        ok = code[0] && copy_file(from, to);
        if (ok) {
            SetEnvironmentVariableW(L"MP3NET_REUSE_CODE", code);
            SetEnvironmentVariableW(L"MP3NET_RESTART_SAVE", to);
            SetEnvironmentVariableW(L"MP3NET_AUTO_START", plan);
            ok = launch(1, 1, NULL, 0);
            SetEnvironmentVariableW(L"MP3NET_REUSE_CODE", NULL);
            SetEnvironmentVariableW(L"MP3NET_RESTART_SAVE", NULL);
            SetEnvironmentVariableW(L"MP3NET_AUTO_START", NULL);
        }
        if (ok) {
            room_show(1);
            room_tick();
            set_buttons();
            return;
        }
        room_show(0);
        status(L"Couldn't restart the match (the match's save or the room code was missing). Open your room again "
               L"and start a new match.");
        set_buttons();
        return;
    }
    // A rejoin's game that closed before it even reached the room (seen once in tests, exit code 0 and no netplay
    // log: the game itself, before the mod ran): try again, twice at most.
    static int rejoin_tries;
    if (online && rejoin_tries > 0 && phase == RP_CONNECTING) {
        int ok;
        rejoin_tries--;
        status(L"The game closed while joining the room again after the restart: trying again ...");
        UpdateWindow(g_status);
        SetEnvironmentVariableW(L"MP3NET_REJOIN", L"1");
        ok = launch(1, 0, g_room_last_code, 0);
        SetEnvironmentVariableW(L"MP3NET_REJOIN", NULL);
        if (ok) {
            room_show(1);
            room_tick();
            set_buttons();
            return;
        }
    }
    if (phase != RP_CONNECTING) rejoin_tries = 0;
    if (online && phase == RP_RESTART && g_rs.restart_kind == 1) {  // player: the host restarts the match: join again
        int ok;
        rejoin_tries = 2;
        status(L"The host is restarting the match from the last turn: joining the room again ...");
        UpdateWindow(g_status);
        if (g_match_played) {
            wchar_t more[800];
            after_match(more, 800);
        }
        g_match_played = 0;
        SetEnvironmentVariableW(L"MP3NET_REJOIN", L"1");
        ok = launch(1, 0, g_room_last_code, 0);
        SetEnvironmentVariableW(L"MP3NET_REJOIN", NULL);
        if (ok) {
            room_show(1);
            room_tick();
            set_buttons();
            return;
        }
        room_show(0);
        set_buttons();
        return;
    }
    if (online && phase == RP_RESTART) {  // the host's mods and/or options: put them in place, join the same room again
        int opts = host_opts_apply(g_rs.host_opts), ok;
        status(opts ? L"Using the host's game options ..." : L"Putting the host's mods in place ...");
        UpdateWindow(g_status);
        // (MP3NET_OPTS_APPLIED: the game won't restart again for options in this room, so it can never loop)
        SetEnvironmentVariableW(L"MP3NET_OPTS_APPLIED", opts ? L"1" : NULL);
        ok = run_install() && launch(1, 0, g_room_last_code, 0);
        SetEnvironmentVariableW(L"MP3NET_OPTS_APPLIED", NULL);
        if (ok) {
            room_show(1);
            room_tick();
            set_buttons();
            return;
        }
        room_show(0);
        status(L"The host's mods couldn't be put in place yet (a file is still in use). Click Join room in a "
               L"moment: it tries again first.");
        set_buttons();
        return;
    }
    if (online) room_show(0);
    {
        static wchar_t more[800];
        more[0] = 0;
        if (online && g_match_played) after_match(more, 800);
        g_match_played = 0;
        if (more[0]) {  // (said after the sentence below)
            wchar_t* keep = _wcsdup(more);
            game_ended_status(online, phase, why);
            status(L"%ls\n%ls", g_status_text, keep);
            free(keep);
            set_buttons();
            return;
        }
    }
    game_ended_status(online, phase, why);
    set_buttons();
}

// game_ended's sentence for the page
static void game_ended_status(int online, int phase, const wchar_t* why) {
    if (g_game_replay) {
        g_game_replay = 0;
        status(L"The replay closed.");
        return;
    }
    if (online && phase == RP_ENDED && why[0]) {
        status(L"%ls", why);
    } else if (online && phase >= 0 && phase < RP_PLAYING && g_game_exit != 0) {
        status(L"The game closed unexpectedly before the match started. Try again; if it keeps happening, send us the "
               L"logs (Open logs folder, the newest folder).");
    } else if (online && phase >= 0 && phase < RP_PLAYING) {
        status(L"The game closed before the match started.");
    } else if (install_pending()) {
        status(L"Putting the host's mods in place ...");
        UpdateWindow(g_status);
        if (run_install())
            status(L"The host's mods are in place. Click Start to join the same game again (the host keeps their "
                   L"game open).");
        else
            status(L"The host's mods couldn't be put in place yet (a file is still in use). Click Start in a "
                   L"moment: it tries again first.");
    } else if (online) {
        status(L"The game closed. To send logs after a test: Open logs folder, and send the newest folder.");
    } else {
        status(L"Game settings closed. Click Start to play online.");
    }
}

#include "theme.c"  // the look: colours, our buttons, our Yes / No box

static HWND mk(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id) {
    if (y >= g_mk_dy_from) y += g_mk_dy;  // (the room page: what is below the player list moves down with it)
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, S(x), S(y), S(w), S(h), g_win,
                             (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)g_font, 0);
    th_control(c, cls, style);
    return c;
}

static HWND mk_combo(int x, int y, int id, int first, int last, int pick) {
    HWND c = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, x, y, 60, 120, id);
    for (int i = first; i <= last; i++) {
        wchar_t b[4];
        swprintf(b, 4, L"%d", i);
        SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)b);
    }
    SendMessageW(c, CB_SETCURSEL, (pick >= first && pick <= last ? pick : first) - first, 0);
    return c;
}

#include "room_ui.c"

static void build_ui(void) {
    wchar_t code[256];
    int host, player;
    wchar_t nm[64];
    LOGFONTW lf;
    memset(&lf, 0, sizeof lf);
    lf.lfHeight = -MulDiv(10, g_dpi, 72);
    wcscpy(lf.lfFaceName, L"Segoe UI");
    g_font = CreateFontIndirectW(&lf);
    lf.lfHeight = -MulDiv(15, g_dpi, 72);
    lf.lfWeight = FW_SEMIBOLD;
    g_font_big = CreateFontIndirectW(&lf);

    {
        wchar_t m[16];
        GetPrivateProfileStringW(L"launcher", L"mode", L"host", m, 16, g_ini);
        host = wcscmp(m, L"join") != 0;
    }
    player = GetPrivateProfileIntW(L"launcher", L"player", 2, g_ini);
    GetPrivateProfileStringW(L"launcher", L"invite", L"", code, 256, g_ini);

    GetPrivateProfileStringW(L"launcher", L"name", L"", nm, 64, g_ini);

    g_title = mk(L"STATIC", L"Mario Party 3 online", 0, 16, 12, 400, 30, 0);
    SendMessageW(g_title, WM_SETFONT, (WPARAM)g_font_big, 0);
    g_door[g_ndoor++] = g_title;
    g_door[g_ndoor++] = mk(L"STATIC", L"Your name:", 0, 16, 56, 90, 22, 0);
    g_name = mk(L"EDIT", nm, WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP, 104, 52, 200, 26, ID_NAME);
    SendMessageW(g_name, EM_LIMITTEXT, ROOM_NAME_MAX, 0);
    g_door[g_ndoor++] = g_name;
    g_door[g_ndoor++] = mk(L"STATIC", L"(the others see it in the room)", 0, 314, 56, 250, 22, 0);
    th_muted(g_door[g_ndoor - 1]);

    g_host = mk(L"BUTTON", L"Host a game (you are player 1)", BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, 16, 94,
                300, 22, ID_HOST);
    g_door[g_ndoor++] = g_host;
    g_join = mk(L"BUTTON", L"Join a game", BS_AUTORADIOBUTTON | WS_TABSTOP, 16, 122, 300, 22, ID_JOIN);
    g_door[g_ndoor++] = g_join;
    g_lbl_code = mk(L"STATIC", L"The room code from your host (paste it):", 0, 40, 148, 300, 20, 0);
    g_door[g_ndoor++] = g_lbl_code;
    g_code = mk(L"EDIT", code, WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP, 40, 170, 440, 26, ID_CODE);
    g_door[g_ndoor++] = g_code;
    g_paste = mk(L"BUTTON", L"Paste", WS_TABSTOP, 488, 170, 72, 26, ID_PASTE);
    g_door[g_ndoor++] = g_paste;
    g_lbl_player = mk(L"STATIC", L"Manual code: your player number:", 0, 40, 204, 300, 22, 0);
    g_player = mk_combo(340, 201, ID_PLAYER, 2, 4, player);

    SendMessageW(host ? g_host : g_join, BM_SETCHECK, BST_CHECKED, 0);

    g_start = mk(L"BUTTON", L"Open my room", BS_DEFPUSHBUTTON | WS_TABSTOP, 16, 240, 150, 36, ID_START);
    SendMessageW(g_start, WM_SETFONT, (WPARAM)g_font_big, 0);
    g_door[g_ndoor++] = g_start;
    g_settings = mk(L"BUTTON", L"Game settings", WS_TABSTOP, 180, 246, 120, 28, ID_SETTINGS);
    g_door[g_ndoor++] = g_settings;
    g_door[g_ndoor++] = mk(L"BUTTON", L"Open logs folder", WS_TABSTOP, 310, 246, 130, 28, ID_LOGS);
    g_replays = mk(L"BUTTON", L"Replays", WS_TABSTOP, 450, 246, 114, 28, ID_REPLAYS);
    g_door[g_ndoor++] = g_replays;
    g_recopy = mk(L"BUTTON", L"Copy my normal game again", WS_TABSTOP, 16, 430, 200, 26, ID_RECOPY);
    g_door[g_ndoor++] = g_recopy;

    g_status = mk(L"STATIC", L"", SS_LEFT, 16, 290, 548, 100, 0);
    g_door[g_ndoor++] = g_status;
    g_update_lbl = mk(L"STATIC", L"", SS_LEFT, 16, 396, 410, 34, 0);
    g_update = mk(L"BUTTON", L"Update", WS_TABSTOP, 440, 398, 124, 28, ID_UPDATE);
    ShowWindow(g_update_lbl, SW_HIDE);
    ShowWindow(g_update, SW_HIDE);
    g_where = mk(L"STATIC", L"", SS_LEFT | SS_PATHELLIPSIS, 226, 434, 338, 22, 0);
    g_door[g_ndoor++] = g_where;
    th_muted(g_where);
    show_where();
    room_build(GetModuleHandleW(NULL));
    room_show(0);
    if (copy_made())
        status(L"Type your name, pick Host or Join, and click the big button.\n\nFirst time on this PC? Click Game "
               L"settings once to check your controller in the game's menu.");
    else
        status(L"Type your name, pick Host or Join, and click the big button. The first time makes the online copy "
               L"of your game (a separate copy in the folder below; your normal game and save are never changed).");
    set_buttons();
}

// Replays: pick a file in the Replays folder. 1 = g_replay_file has it.
static int pick_replay(void) {
    wchar_t dir[MAX_PATH];
    OPENFILENAMEW of;
    path(dir, g_online, L"Replays");
    CreateDirectoryW(dir, NULL);
    g_replay_file[0] = 0;
    memset(&of, 0, sizeof of);
    of.lStructSize = sizeof of;
    of.hwndOwner = g_win;
    of.lpstrFilter = L"Mario Party 3 Online replays\0*.mp3replay;*.rec\0";
    of.lpstrFile = g_replay_file;
    of.nMaxFile = MAX_PATH;
    of.lpstrInitialDir = dir;
    of.lpstrTitle = L"Play a replay";
    of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&of) != 0;
}

static void open_logs(void) {
    wchar_t p[MAX_PATH];
    path(p, g_online, L"netplay-logs");
    if (!exists(p)) {
        status(L"No logs yet: they appear after the first online game.");
        return;
    }
    ShellExecuteW(g_win, L"explore", p, NULL, NULL, SW_SHOWNORMAL);
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_TIMER:
        if (w == ROOM_TIMER && g_room_shown) room_tick();
        if (w == PAD_TIMER) pad_tick();
        return 0;
    case WM_PAINT: {  // (the controls draw themselves; the page draws the focus frame around one of them)
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        th_paint_page(dc);
        room_paint_focus(dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_COMMAND:
        if (room_command(LOWORD(w), HIWORD(w))) return 0;
        switch (LOWORD(w)) {
        case ID_HOST:
        case ID_JOIN:
            set_buttons();
            if (LOWORD(w) == ID_JOIN) SetFocus(g_code);
            return 0;
        case ID_START:
            if (HIWORD(w) == BN_CLICKED && !g_game && !g_busy) do_start();
            return 0;
        case ID_SETTINGS:
            if (g_game || g_busy) return 0;
            if (!copy_made()) {
                if (!find_game()) return 0;
                g_pending_start = 2;
                start_copy(1);
                return 0;
            }
            if (!game_version_current()) {
                g_pending_start = 2;
                start_copy(-1);
                return 0;
            }
            if (launch(0, 0, L"", 0))
                status(L"The game is open with its own menu, offline: set up your controller and settings there "
                       L"(they are kept in the online copy), then close it.");
            set_buttons();
            return 0;
        case ID_RECOPY:
            if (g_game || g_busy) return 0;
            if (!find_game()) return 0;
            if (!ask_yes(L"Copy your normal game into the online copy again?\n\nYour ROM copy, settings, save "
                         L"and mods are copied again from your normal game (the game program stays the version "
                         L"online play is tested with). Mods you got from a "
                         L"host are replaced by your normal ones (the host's come back when you join them).")) return 0;
            start_copy(0);
            return 0;
        case ID_CODE:
            if (HIWORD(w) == EN_CHANGE) show_player_row();
            return 0;
        case ID_PASTE:  // the clipboard replaces what is in the box
            SetWindowTextW(g_code, L"");
            SendMessageW(g_code, WM_PASTE, 0, 0);
            {
                wchar_t c[256];
                GetWindowTextW(g_code, c, 256);
                if (clean_code(c) > 0) SetWindowTextW(g_code, c);
            }
            return 0;
        case ID_UPDATE:
            if (g_game || g_busy) return 0;
            if (update_install()) DestroyWindow(h);
            return 0;
        case ID_LOGS:
            open_logs();
            return 0;
        case ID_REPLAYS:
            if (g_game || g_busy) return 0;
            if (HIWORD(w) != 1 && !pick_replay()) return 0;  // (1: --replay FILE, already set)
            status(L"Playing the replay ...");
            if (!launch(0, 0, L"", 0)) g_replay_file[0] = 0;
            else status(L"Playing the replay. It goes on with your own controllers when it ends; close the game to "
                        L"stop.");
            g_replay_file[0] = 0;
            set_buttons();
            return 0;
        }
        break;
    case WM_APP_STATUS:
        status(L"%ls", (wchar_t*)l);
        free((void*)l);
        return 0;
    case WM_APP_COPY_DONE: {
        int fresh_done = (int)l;
        g_busy = 0;
        if (!w) {
            status(L"The online copy isn't complete: %ls. Close the online game if it is open and try again.",
                   g_copy_err);
            g_pending_start = 0;
        } else {
            wchar_t rom[MAX_PATH];
            path(rom, g_online, L"marioparty3.n64.us.1.0.z64");
            if (fresh_done < 0) status(L"Game program updated to v%hs.", GAME_VERSION);
            else status(exists(rom) ? L"Online copy made." : L"Online copy made. The game will ask for your Mario Party 3 "
                                                        L"ROM file once.");
            if (g_pending_start == 1) do_start();
            else if (g_pending_start == 2) PostMessageW(h, WM_COMMAND, ID_SETTINGS, 0);
            g_pending_start = 0;
        }
        set_buttons();
        return 0;
    }
    case WM_APP_UPDATE:
        update_offer();
        return 0;
    case WM_APP_GAME_END:
        game_ended();
        return 0;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLORBTN:
        return th_ctlcolor(m, (HDC)w, (HWND)l);
    case WM_DRAWITEM:
        th_draw_button((const DRAWITEMSTRUCT*)l);
        return TRUE;
    case WM_CLOSE:
        if (g_game && g_game_online && g_room_shown && g_rs.phase < RP_PLAYING) {  // in the room: leave it first
            if (!ask_yes(g_rs.host ? L"Close your room and the launcher?" : L"Leave the room and close the launcher?"))
                return 0;
            InterlockedExchange(&g_room->cmd_leave, 1);
            WaitForSingleObject(g_game, 3000);
        } else if (g_game && !ask_yes(L"The game is still open. Close the launcher anyway? (The game keeps running.)"))
            return 0;
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmdline, int show) {
    WNDCLASSW wc;
    MSG msg;
    RECT r;
    HDC dc;
    int argc;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    wchar_t* slash;
    (void)prev;
    (void)cmdline;
    SetProcessDPIAware();
    dc = GetDC(NULL);
    g_dpi = GetDeviceCaps(dc, LOGPIXELSY);
    ReleaseDC(NULL, dc);

    GetModuleFileNameW(NULL, g_self_dir, MAX_PATH);
    if ((slash = wcsrchr(g_self_dir, L'\\')) != NULL) *slash = 0;
    path(g_online, g_self_dir, L"MP3 Online");
    CreateDirectoryW(g_online, NULL);
    path(g_ini, g_online, L"launcher.ini");
    GetPrivateProfileStringW(L"launcher", L"game_dir", L"", g_game_dir, MAX_PATH, g_ini);

    // test switches (written to launcher.ini, so the window shows them)
    for (int i = 1; i < argc; i++) {
        if (!wcscmp(argv[i], L"--start")) g_auto_start = 1;
        else if (!wcscmp(argv[i], L"--yes")) g_auto_yes = 1;
        else if (!wcscmp(argv[i], L"--ask")) g_auto_ask = 1;
        else if (!wcscmp(argv[i], L"--ready")) g_auto_ready = 1;
        else if (i + 1 < argc && !wcscmp(argv[i], L"--game")) {
            wcscpy(g_game_dir, argv[++i]);
            if ((slash = wcsrchr(g_game_dir, L'\\')) != NULL && !_wcsicmp(slash + 1, L"MarioParty3Recompiled.exe"))
                *slash = 0;
            WritePrivateProfileStringW(L"launcher", L"game_dir", g_game_dir, g_ini);
        } else if (i + 1 < argc && !wcscmp(argv[i], L"--host")) {  // --host N: with --start, Start match once N are in
            WritePrivateProfileStringW(L"launcher", L"mode", L"host", g_ini);
            g_auto_room = _wtoi(argv[++i]);
        } else if (i + 1 < argc && !wcscmp(argv[i], L"--name")) {
            WritePrivateProfileStringW(L"launcher", L"name", argv[++i], g_ini);
        } else if (i + 1 < argc && !wcscmp(argv[i], L"--join")) {
            WritePrivateProfileStringW(L"launcher", L"mode", L"join", g_ini);
            WritePrivateProfileStringW(L"launcher", L"invite", argv[++i], g_ini);
        } else if (i + 1 < argc && !wcscmp(argv[i], L"--replay")) {  // play this replay at once
            GetFullPathNameW(argv[++i], MAX_PATH, g_replay_file, NULL);
        } else if (i + 1 < argc && !wcscmp(argv[i], L"--player")) {
            WritePrivateProfileStringW(L"launcher", L"player", argv[++i], g_ini);
        }
    }
    LocalFree(argv);

    th_init();
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = g_th_bg;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.lpszClassName = L"mp3online_launcher";
    RegisterClassW(&wc);
    r.left = 0;
    r.top = 0;
    r.right = S(580);
    r.bottom = S(470);
    AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);
    g_win = CreateWindowExW(0, wc.lpszClassName, L"Mario Party 3 online  (version " LAUNCHER_VERSION ")",
                            WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN, CW_USEDEFAULT,
                            CW_USEDEFAULT,
                            r.right - r.left, r.bottom - r.top, NULL, NULL, inst, NULL);
    th_window(g_win);
    room_make_block();
    build_ui();
    update_start_check();
    SetTimer(g_win, PAD_TIMER, 30, NULL);  // controllers (pad.c) and the focus frame
    ShowWindow(g_win, g_auto_start ? SW_SHOWNOACTIVATE : show);
    UpdateWindow(g_win);
    if (g_replay_file[0]) PostMessageW(g_win, WM_COMMAND, MAKEWPARAM(ID_REPLAYS, 1), 0);
    else if (g_auto_start) PostMessageW(g_win, WM_COMMAND, MAKEWPARAM(ID_START, BN_CLICKED), 0);
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (IsDialogMessageW(g_win, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
