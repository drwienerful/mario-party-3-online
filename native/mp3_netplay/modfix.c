// Getting the host's mods (netplay Phase 3 step 3). Included by netplay.c after gameset.c.
//
// When a guest's mods differ from the host's (and the game program and ROM are the same), the guest asks for the
// host's file list (PK_LIST: GfEntry = mod id, "mods/<file>" or "mod_config/<id>.json", size, SHA-256), works out
// per mod what to do, and asks the player in a Yes/No window (naming each mod, its size and code; mods with a .dll
// get a stronger warning: the user's choice, 2026-12-03). On Yes the files come over in 1 KB chunks (PK_GET /
// PK_CHUNK), each file's SHA-256 is checked, and they are installed once the game closes (it keeps its mod files
// open): mods_incoming\install.cmd moves the replaced files and mods.json to <data>\mods_backup\<time>\, then puts
// the host's files and a mods.json with the host's mods and order in place. The game loads mods only when it
// starts, so the player then restarts the game and joins again (the host is still waiting).
// Per mod: same code here -> nothing; here but turned off, files identical (.nrm, .dll, options) -> just turn it
// on; otherwise -> all its files from the host. Mods turned on here that the host doesn't use -> turned off.

enum { FIX_NONE, FIX_LIST, FIX_ASK, FIX_GET, FIX_DONE, FIX_NO, FIX_FAIL };
typedef struct {
    GfEntry e;
    int need;         // download it
    uint8_t* data;
    uint32_t nchunks, ngot;
    uint8_t* got;     // a byte per chunk
} FixFile;
static int g_fix_state;
static FixFile g_fix[GF_MAX];
static uint32_t g_fix_total = 0xFFFFFFFFu, g_fix_have;  // host's file count (from its PK_LIST); entries we have
static uint32_t g_fix_bytes, g_fix_bytes_got;
static char g_fix_why[160];                               // FIX_FAIL: why
static volatile LONG g_fix_answer;                       // the Yes/No window: 0 open, 1 Yes, 2 No
static wchar_t g_fix_question[4096];
static char g_fix_on[GS_MAX][28];                        // host mods to just turn on (files already here)
static int g_fix_n_on;

static int fix_name_ok(const char* n) {  // only plain files in mods\ or mod_config\, of the right kinds
    const char* base;
    size_t len = strlen(n);
    if (strstr(n, "..") || strchr(n, '\\') || strchr(n, ':') || len < 6) return 0;
    if (strncmp(n, "mods/", 5) == 0) {
        base = n + 5;
        if (strchr(base, '/') || !base[0]) return 0;
        return (len > 9 && (_stricmp(n + len - 4, ".nrm") == 0 || _stricmp(n + len - 4, ".dll") == 0));
    }
    if (strncmp(n, "mod_config/", 11) == 0) {
        base = n + 11;
        return !strchr(base, '/') && base[0] && len > 16 && _stricmp(n + len - 5, ".json") == 0;
    }
    return 0;
}
static void fix_local_path(const char* name, wchar_t* out) {  // "mods/x.nrm" -> <data>\mods\x.nrm
    wchar_t wn[128];
    MultiByteToWideChar(CP_UTF8, 0, name, -1, wn, 128);
    for (wchar_t* c = wn; *c; c++) {
        if (*c == L'/') *c = L'\\';
    }
    swprintf(out, MAX_PATH, L"%ls\\%ls", g_data_dir, wn);
}
static const LocalMod* fix_local_mod(const char* id) {
    for (int i = 0; i < g_n_lm; i++) {
        if (strcmp(g_lm[i].id, id) == 0) return &g_lm[i];
    }
    return NULL;
}

// Can step 3 fix it? Mods differ, and the game program and ROM are the same.
static int fix_possible(const GameSet* host, const GameSet* mine) {
    const GsItem *a = gs_find(host, GS_PROGRAM, ""), *b = gs_find(mine, GS_PROGRAM, "");
    int mods_differ = 0;
    if (!a || !b || memcmp(a->code, b->code, 16) != 0) return 0;
    a = gs_find(host, GS_ROM, "");
    b = gs_find(mine, GS_ROM, "");
    if (!a || !b || memcmp(a->code, b->code, 16) != 0) return 0;
    for (uint32_t i = 0; i < host->n; i++) {
        if (host->it[i].kind != GS_MOD) continue;
        b = gs_find(mine, GS_MOD, host->it[i].id);
        if (!b || memcmp(b->code, host->it[i].code, 16) != 0) mods_differ = 1;
    }
    for (uint32_t i = 0; i < mine->n; i++) {
        if (mine->it[i].kind == GS_MOD && !gs_find(host, GS_MOD, mine->it[i].id)) mods_differ = 1;
    }
    if (!mods_differ) {  // same mods, other order?
        uint32_t i = 0, j = 0;
        for (;;) {
            while (i < host->n && host->it[i].kind != GS_MOD) i++;
            while (j < mine->n && mine->it[j].kind != GS_MOD) j++;
            if (i >= host->n || j >= mine->n) break;
            if (strcmp(host->it[i].id, mine->it[j].id) != 0) return 1;
            i++;
            j++;
        }
    }
    return mods_differ;
}

// With the host's whole file list here: what to download, what to turn on, and the question for the player.
// Returns the number of mods to download.
static int fix_plan(const GameSet* host, const GameSet* mine) {
    char text[4096];
    int n = 0, n_get = 0, dlls = 0;
    g_fix_bytes = 0;
    g_fix_n_on = 0;
    n += snprintf(text + n, sizeof text - n, "The host's game has mods that yours doesn't match.\n\n");
    for (uint32_t i = 0; i < host->n; i++) {
        const GsItem* hm = &host->it[i];
        const GsItem* lm;
        const LocalMod* loc;
        int same_files = 1, have_dll = 0;
        uint32_t size = 0;
        if (hm->kind != GS_MOD) continue;
        lm = gs_find(mine, GS_MOD, hm->id);
        if (lm && memcmp(lm->code, hm->code, 16) == 0) continue;  // same here
        // turned off here, but the very same files? (.nrm/.dll by path; the options file present on both or neither)
        loc = fix_local_mod(hm->id);
        for (uint32_t f = 0; f < g_fix_total; f++) {
            uint8_t sha[32];
            wchar_t p[MAX_PATH];
            if (strcmp(g_fix[f].e.mod, hm->id) != 0) continue;
            fix_local_path(g_fix[f].e.name, p);
            if (!loc || !sha_file(p, sha, NULL) || memcmp(sha, g_fix[f].e.sha, 32) != 0) same_files = 0;
            size += g_fix[f].e.size;
            if (strstr(g_fix[f].e.name, ".dll")) have_dll = 1;
        }
        if (loc && same_files) {  // the options file: here but not at the host?
            wchar_t p[MAX_PATH];
            uint8_t sha[32];
            int host_cfg = 0;
            for (uint32_t f = 0; f < g_fix_total; f++) {
                if (strcmp(g_fix[f].e.mod, hm->id) == 0 && strncmp(g_fix[f].e.name, "mod_config/", 11) == 0) host_cfg = 1;
            }
            swprintf(p, MAX_PATH, L"%ls\\mod_config\\%hs.json", g_data_dir, hm->id);
            if (!host_cfg && sha_file(p, sha, NULL)) same_files = 0;
        }
        if (loc && same_files) {
            if (g_fix_n_on < GS_MAX) snprintf(g_fix_on[g_fix_n_on++], 28, "%s", hm->id);
            n += snprintf(text + n, sizeof text - n, "  - %s %s: already here, will be turned on\n", hm->id, hm->ver);
            continue;
        }
        for (uint32_t f = 0; f < g_fix_total; f++) {
            if (strcmp(g_fix[f].e.mod, hm->id) == 0) {
                g_fix[f].need = 1;
                g_fix_bytes += g_fix[f].e.size;
            }
        }
        {
            char hx[17];
            hex8(hm->code, hx);
            n += snprintf(text + n, sizeof text - n, "  - %s %s: get it from the host (%u KB, code %s)%s\n", hm->id,
                          hm->ver, (size + 1023) / 1024, hx,
                          have_dll ? "\n        INCLUDES A PROGRAM FILE (.dll): it runs as a program on this PC" : "");
        }
        n_get++;
        dlls += have_dll;
    }
    for (uint32_t i = 0; i < mine->n; i++) {
        if (mine->it[i].kind == GS_MOD && !gs_find(host, GS_MOD, mine->it[i].id))
            n += snprintf(text + n, sizeof text - n, "  - %s %s: will be turned off (the host doesn't use it)\n",
                          mine->it[i].id, mine->it[i].ver);
    }
    n += snprintf(text + n, sizeof text - n, "\nOnly accept mods from people you trust.%s\n",
                  dlls ? " WARNING: a mod with a program file (.dll) can do anything a program can on this PC." : "");
    n += snprintf(text + n, sizeof text - n,
                  "Your current mod files and mod list are kept in the mods_backup folder.\n\n%s",
                  g_room ? "Yes: get them. The game restarts by itself and you're back in the room.\nNo: you leave "
                           "the room."
                         : "Yes: get them, then close the game and start it again to play.\nNo: don't join.");
    MultiByteToWideChar(CP_UTF8, 0, text, -1, g_fix_question, (int)(sizeof g_fix_question / sizeof(wchar_t)));
    for (uint32_t f = 0; f < g_fix_total; f++) {
        if (!g_fix[f].need) continue;
        g_fix[f].nchunks = (g_fix[f].e.size + 1023) / 1024;
        g_fix[f].data = (uint8_t*)malloc(g_fix[f].e.size + 1);
        g_fix[f].got = (uint8_t*)calloc(g_fix[f].nchunks + 1, 1);
        g_fix[f].ngot = 0;
    }
    return n_get;
}

static DWORD WINAPI fix_ask_thread(LPVOID arg) {
    (void)arg;
    int r = MessageBoxW(NULL, g_fix_question, L"Mario Party 3 online: get the host's mods?",
                        MB_YESNO | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND | MB_DEFBUTTON2);
    InterlockedExchange(&g_fix_answer, r == IDYES ? 1 : 2);
    return 0;
}
static void fix_ask(void) {  // MP3NET_AUTO_ACCEPT=1/0 (tests): answer without the window
    char buf[8];
    say("network: asking the player:\n%ls\n", g_fix_question);
    if (GetEnvironmentVariableA("MP3NET_AUTO_ACCEPT", buf, sizeof buf)) {
        InterlockedExchange(&g_fix_answer, buf[0] == '1' ? 1 : 2);
        say("network: MP3NET_AUTO_ACCEPT=%s: answered %s (test)\n", buf, buf[0] == '1' ? "Yes" : "No");
        return;
    }
    if (g_room) {  // the launcher asks (room.c)
        InterlockedExchange(&g_rm_asking, 1);
        return;
    }
    CloseHandle(CreateThread(NULL, 0, fix_ask_thread, NULL, 0, NULL));
}


// Everything downloaded and checked: install. The running game keeps its .nrm files open (they can't be moved or
// replaced until it closes), so the files are written to <data>\mods_incoming\ (and checked again there), and
// mods_incoming\install.cmd does the rest once the game has closed: it waits for this game's process to end, moves
// the replaced files (every .nrm with a replaced mod's id, its .dlls, its options) and mods.json into
// <data>\mods_backup\<time>\, moves the host's files and the new mods.json into place, writes installed.txt and
// deletes itself. It is started now (hidden), and "Join a game.bat" also runs it if it's still there. 1 = ready.
static FILE* g_cmd;
static void cmd_line(const wchar_t* fmt, ...) {  // one line of install.cmd (UTF-8)
    wchar_t w[2048];
    char u[4096];
    va_list ap;
    va_start(ap, fmt);
    vswprintf(w, 2048, fmt, ap);
    va_end(ap);
    WideCharToMultiByte(CP_UTF8, 0, w, -1, u, sizeof u, NULL, NULL);
    fprintf(g_cmd, "%s\r\n", u);
}
static void cmd_move_aside(const wchar_t* path, const wchar_t* bdir) {
    if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) cmd_line(L"call :mv \"%ls\" \"%ls\\\"", path, bdir);
}
static int fix_install(const GameSet* host, const GameSet* mine) {
    wchar_t inc[MAX_PATH], bdir[MAX_PATH], p[MAX_PATH], p2[MAX_PATH], cmdline[MAX_PATH + 32];
    SYSTEMTIME t;
    char* js;
    char latest[64] = "", order[64][64];
    int n_ord;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    (void)mine;
    // a clean staging folder
    swprintf(inc, MAX_PATH, L"%ls\\mods_incoming", g_data_dir);
    CreateDirectoryW(inc, NULL);
    {
        WIN32_FIND_DATAW fd;
        HANDLE h;
        swprintf(p, MAX_PATH, L"%ls\\*", inc);
        h = FindFirstFileW(p, &fd);
        while (h != INVALID_HANDLE_VALUE) {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                swprintf(p, MAX_PATH, L"%ls\\%ls", inc, fd.cFileName);
                DeleteFileW(p);
            }
            if (!FindNextFileW(h, &fd)) break;
        }
        if (h != INVALID_HANDLE_VALUE) FindClose(h);
        swprintf(p, MAX_PATH, L"%ls\\running", inc);  // an old install.cmd's "at work" mark
        RemoveDirectoryW(p);
    }
    // the host's files, written and checked again
    for (uint32_t f = 0; f < g_fix_total; f++) {
        FILE* o;
        uint8_t sha[32];
        if (!g_fix[f].need) continue;
        swprintf(p, MAX_PATH, L"%ls\\file%02u.bin", inc, f);
        o = _wfopen(p, L"wb");
        if (!o || fwrite(g_fix[f].data, 1, g_fix[f].e.size, o) != g_fix[f].e.size) {
            if (o) fclose(o);
            snprintf(g_fix_why, sizeof g_fix_why, "can't write to the mods_incoming folder");
            return 0;
        }
        fclose(o);
        if (!sha_file(p, sha, NULL) || memcmp(sha, g_fix[f].e.sha, 32) != 0) {
            snprintf(g_fix_why, sizeof g_fix_why, "%s didn't save correctly", g_fix[f].e.name);
            return 0;
        }
    }
    // the new mods.json: the host's mods on, in its order; every other mod off, after them in the old order
    swprintf(p, MAX_PATH, L"%ls\\mods.json", g_data_dir);
    js = read_whole(p, NULL);
    n_ord = js ? json_list(js, "mod_order", order, 64) : 0;
    if (js) json_str(js, "latest_game_mode", latest, sizeof latest);
    free(js);
    swprintf(p, MAX_PATH, L"%ls\\mods.json", inc);
    {
        FILE* o = _wfopen(p, L"wb");
        int first = 1;
        if (!o) {
            snprintf(g_fix_why, sizeof g_fix_why, "can't write to the mods_incoming folder");
            return 0;
        }
        fprintf(o, "{\n    \"enabled_mods\": [");
        for (uint32_t i = 0; i < host->n; i++) {
            if (host->it[i].kind != GS_MOD) continue;
            fprintf(o, "%s\n        \"%s\"", first ? "" : ",", host->it[i].id);
            first = 0;
        }
        fprintf(o, "\n    ],\n    \"latest_game_mode\": \"%s\",\n    \"mod_order\": [", latest);
        first = 1;
        for (uint32_t i = 0; i < host->n; i++) {
            if (host->it[i].kind != GS_MOD) continue;
            fprintf(o, "%s\n        \"%s\"", first ? "" : ",", host->it[i].id);
            first = 0;
        }
        for (int k = 0; k < n_ord; k++) {
            if (gs_find(host, GS_MOD, order[k])) continue;
            fprintf(o, "%s\n        \"%s\"", first ? "" : ",", order[k]);
            first = 0;
        }
        fprintf(o, "\n    ]\n}\n");
        fclose(o);
    }
    // install.cmd
    GetLocalTime(&t);
    swprintf(bdir, MAX_PATH, L"%ls\\mods_backup\\%04u-%02u-%02u_%02u-%02u-%02u", g_data_dir, t.wYear, t.wMonth,
             t.wDay, t.wHour, t.wMinute, t.wSecond);
    swprintf(p, MAX_PATH, L"%ls\\installed.txt", inc);
    DeleteFileW(p);
    swprintf(p, MAX_PATH, L"%ls\\install.cmd", inc);
    g_cmd = _wfopen(p, L"wb");
    if (!g_cmd) {
        snprintf(g_fix_why, sizeof g_fix_why, "can't write to the mods_incoming folder");
        return 0;
    }
    cmd_line(L"@echo off");
    cmd_line(L"rem Made by the Mario Party 3 netplay mod: puts the host's mods in place once the game has closed.");
    cmd_line(L"rem Your old mod files and mod list go to %ls", bdir);
    cmd_line(L"chcp 65001 >nul");
    cmd_line(L":wait");
    // (Windows' own find.exe and tasklist by full path: a PATH with Git's or another find first would skip the wait)
    cmd_line(L"\"%%SystemRoot%%\\System32\\tasklist.exe\" /FI \"PID eq %lu\" /NH 2>nul | \"%%SystemRoot%%\\System32\\find.exe\" "
             L"\" %lu \" >nul && (ping -n 2 127.0.0.1 >nul & goto wait)",
             GetCurrentProcessId(), GetCurrentProcessId());
    cmd_line(L"rem (a moment more: a closing game, or a virus scanner, can hold a file a little longer)");
    cmd_line(L"ping -n 3 127.0.0.1 >nul");
    cmd_line(L"rem Only one copy of this at work (it is started hidden by the game, and by Join a game.bat).");
    cmd_line(L"set TRIES=0");
    cmd_line(L":lock");
    cmd_line(L"mkdir \"%ls\\running\" 2>nul && goto locked", inc);
    cmd_line(L"if not exist \"%%~f0\" exit /b 0");
    cmd_line(L"set /a TRIES+=1");
    cmd_line(L"if %%TRIES%% gtr 200 (rmdir \"%ls\\running\" 2>nul & goto lock)", inc);
    cmd_line(L"ping -n 2 127.0.0.1 >nul & goto lock");
    cmd_line(L":locked");
    cmd_line(L"if not exist \"%%~f0\" (rmdir \"%ls\\running\" & exit /b 0)", inc);
    cmd_line(L"set ERR=");
    swprintf(p, MAX_PATH, L"%ls\\mods_backup", g_data_dir);
    cmd_line(L"mkdir \"%ls\" 2>nul", p);
    cmd_line(L"mkdir \"%ls\" 2>nul", bdir);
    cmd_line(L"mkdir \"%ls\\mod_config\" 2>nul", g_data_dir);
    swprintf(p, MAX_PATH, L"%ls\\mods.json", g_data_dir);
    cmd_line(L"copy /y \"%ls\" \"%ls\\\" >nul", p, bdir);
    for (uint32_t i = 0; i < host->n; i++) {  // the mods being replaced, moved aside
        int replacing = 0;
        if (host->it[i].kind != GS_MOD) continue;
        for (uint32_t f = 0; f < g_fix_total; f++) replacing |= g_fix[f].need && strcmp(g_fix[f].e.mod, host->it[i].id) == 0;
        if (!replacing) continue;
        for (int m = 0; m < g_n_lm; m++) {
            if (strcmp(g_lm[m].id, host->it[i].id) != 0) continue;
            cmd_move_aside(g_lm[m].path, bdir);
            for (int d = 0; d < g_lm[m].ndll; d++) {
                swprintf(p, MAX_PATH, L"%ls\\mods\\%hs.dll", g_data_dir, g_lm[m].dll[d]);
                cmd_move_aside(p, bdir);
            }
        }
        swprintf(p, MAX_PATH, L"%ls\\mod_config\\%hs.json", g_data_dir, host->it[i].id);
        cmd_move_aside(p, bdir);
    }
    for (uint32_t f = 0; f < g_fix_total; f++) {  // the host's files in place
        if (!g_fix[f].need) continue;
        fix_local_path(g_fix[f].e.name, p);
        cmd_move_aside(p, bdir);  // a file of that name from some other mod: kept too
        swprintf(p2, MAX_PATH, L"%ls\\file%02u.bin", inc, f);
        cmd_line(L"call :mv \"%ls\" \"%ls\"", p2, p);
    }
    swprintf(p, MAX_PATH, L"%ls\\mods.json", g_data_dir);
    swprintf(p2, MAX_PATH, L"%ls\\mods.json", inc);
    cmd_line(L"if not defined ERR call :mv \"%ls\" \"%ls\"", p2, p);
    cmd_line(L"if defined ERR (rmdir \"%ls\\running\" & exit /b 1)", inc);
    cmd_line(L"echo installed> \"%ls\\installed.txt\"", inc);
    cmd_line(L"rmdir \"%ls\\running\"", inc);
    cmd_line(L"rem (leaves this script first, then deletes it: no \"batch file cannot be found\" message)");
    cmd_line(L"(goto) 2>nul & del \"%%~f0\"");
    cmd_line(L"");
    cmd_line(L"rem Moves %%1 to %%2, trying for up to 60 s (a file may still be held for a while); nothing there: done.");
    cmd_line(L":mv");
    cmd_line(L"if not exist %%1 exit /b 0");
    cmd_line(L"for /l %%%%i in (1,1,60) do (move /y %%1 %%2 >nul 2>&1 && exit /b 0 & echo %%time%% still held: %%1>> "
             L"\"%ls\\install-log.txt\" & ping -n 2 127.0.0.1 >nul)", inc);
    cmd_line(L"echo couldn't move %%1 to %%2>> \"%ls\\install-errors.txt\"", inc);
    cmd_line(L"set ERR=1");
    cmd_line(L"exit /b 1");
    fclose(g_cmd);
    g_cmd = NULL;
    // start it, hidden: it waits for this game to close
    swprintf(p, MAX_PATH, L"%ls\\install.cmd", inc);
    swprintf(cmdline, sizeof cmdline / sizeof(wchar_t), L"cmd.exe /c \"\"%ls\"\"", p);
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    // (out of the game's job if it has one, so nothing that ends the game's process group ends this too)
    if (CreateProcessW(NULL, cmdline, NULL, NULL, FALSE, CREATE_NO_WINDOW | CREATE_BREAKAWAY_FROM_JOB, NULL, inc, &si,
                       &pi) ||
        CreateProcessW(NULL, cmdline, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, inc, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    } else {
        say("network: couldn't start install.cmd (error %lu); Join a game.bat will run it\n", GetLastError());
    }
    say("network: the host's mods are in mods_incoming; install.cmd puts them in place when the game closes "
        "(old files and mod list to %ls)\n", bdir);
    return 1;
}
