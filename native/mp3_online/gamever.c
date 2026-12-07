// The game version online play uses (included by launcher.c, after update.c: it uses http_get).
//
// Mario Party 3: Recompiled puts out new versions often (several a day in December 2026), and every PC in a match needs
// the same one (the game set check compares the game program). So the online copy doesn't take the program from the
// player's normal game: it gets the version this launcher was tested with, GAME_VERSION, from the recomp's own GitHub
// release (the Windows zip, which holds no game data), checks its SHA-256 against GAME_ZIP_SHA256, and unpacks the
// program files into the online copy (Windows' own tar.exe unpacks zips). The player's ROM copy, settings, save and
// mods still come from their normal game, which can be any version. game_version.txt in the online copy says which
// version it has; a launcher with a newer GAME_VERSION gets that one at its next Start.
//
// Moving to a newer game version: test it (tools/np_test.py with MP3_GAME_DIR = the unpacked new version), then set
// the three values below (the zip's SHA-256: certutil -hashfile <zip> SHA256), build, and release the launcher.
// Test hook: MP3ONLINE_GAME_URL = another address for the zip (a local test server: http allowed then).
#include <bcrypt.h>

#define GAME_VERSION "0.2.59"
#define GAME_ZIP_DIR L"MarioParty3Recompiled-v0.2.59-windows-x64"
#define GAME_ZIP_URL                                                                                                \
    L"https://github.com/n64hub/mario-party-3-recomp/releases/download/v0.2.59/"                                    \
    L"MarioParty3Recompiled-v0.2.59-windows-x64.zip"
#define GAME_ZIP_SHA256 "36e3ecfd59e2f16368dc10798b540a9c0a30f67b4a4ddf8c4ee52cb85a4bc7ab"
#define GAME_ZIP_MB 27

// 1 = the online copy has GAME_VERSION's program.
static int game_version_current(void) {
    wchar_t p[MAX_PATH];
    DWORD n = 0;
    char* v;
    int ok;
    path(p, g_online, L"MarioParty3Recompiled.exe");
    if (!exists(p)) return 0;
    path(p, g_online, L"game_version.txt");
    if (!(v = read_all(p, &n))) return 0;
    ok = n >= strlen(GAME_VERSION) && strncmp(v, GAME_VERSION, strlen(GAME_VERSION)) == 0;
    free(v);
    return ok;
}

static int sha256_hex(const char* data, DWORD n, char out[65]) {
    BCRYPT_ALG_HANDLE alg = NULL;
    BCRYPT_HASH_HANDLE h = NULL;
    unsigned char d[32];
    int ok = 0;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0) != 0) return 0;
    if (BCryptCreateHash(alg, &h, NULL, 0, NULL, 0, 0) == 0 && BCryptHashData(h, (PUCHAR)data, n, 0) == 0 &&
        BCryptFinishHash(h, d, 32, 0) == 0) {
        for (int i = 0; i < 32; i++) sprintf(out + i * 2, "%02x", d[i]);
        ok = 1;
    }
    if (h) BCryptDestroyHash(h);
    BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

// (worker thread) Get GAME_VERSION's program into the online copy. 1 = done; else g_copy_err says why.
static int game_program_get(void) {
    wchar_t url[1024], dl[MAX_PATH], zip[MAX_PATH], unz[MAX_PATH], tar[MAX_PATH], cmd[3 * MAX_PATH], s[MAX_PATH],
        d[MAX_PATH], msg[200];
    char hex[65];
    char* buf;
    DWORD n = 0, code = 1;
    int test = 0, ok = 1;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    if (GetEnvironmentVariableW(L"MP3ONLINE_GAME_URL", url, 1024)) test = 1;
    else wcscpy(url, GAME_ZIP_URL);
    swprintf(msg, 200, L"Getting the game program (Mario Party 3: Recompiled v%hs, %d MB) from its GitHub page ...",
             GAME_VERSION, GAME_ZIP_MB);
    status_bg(msg);
    buf = http_get(url, &n, test);
    if (!buf) {
        swprintf(g_copy_err, 512, L"couldn't download the game program (v%hs): check your internet connection",
                 GAME_VERSION);
        return 0;
    }
    if (!sha256_hex(buf, n, hex) || strcmp(hex, GAME_ZIP_SHA256) != 0) {
        free(buf);
        swprintf(g_copy_err, 512, L"the downloaded game program (v%hs) isn't the expected file, so it wasn't used",
                 GAME_VERSION);
        return 0;
    }
    path(dl, g_online, L"download");
    delete_tree(dl);
    CreateDirectoryW(dl, NULL);
    path(zip, dl, L"game.zip");
    path(unz, dl, L"game");
    CreateDirectoryW(unz, NULL);
    ok = write_all(zip, buf, n);
    free(buf);
    if (!ok) {
        swprintf(g_copy_err, 512, L"couldn't save the downloaded game program");
        return 0;
    }
    status_bg(L"Unpacking the game program ...");
    GetSystemDirectoryW(tar, MAX_PATH);
    wcscat(tar, L"\\tar.exe");
    swprintf(cmd, sizeof cmd / sizeof(wchar_t), L"\"%ls\" -xf \"%ls\" -C \"%ls\"", tar, zip, unz);
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    if (!CreateProcessW(tar, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, dl, &si, &pi)) {
        delete_tree(dl);
        swprintf(g_copy_err, 512, L"couldn't unpack the game program (Windows' tar.exe is missing?)");
        return 0;
    }
    if (WaitForSingleObject(pi.hProcess, 180000) != WAIT_OBJECT_0) TerminateProcess(pi.hProcess, 1);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    swprintf(s, MAX_PATH, L"%ls\\%ls\\MarioParty3Recompiled.exe", unz, GAME_ZIP_DIR);
    if (code != 0 || !exists(s)) {
        delete_tree(dl);
        swprintf(g_copy_err, 512, L"couldn't unpack the game program");
        return 0;
    }
    status_bg(L"Putting the game program in the online copy ...");
    path(d, g_online, L"game_version.txt");
    DeleteFileW(d);  // (until the program is all in place)
    ok = 1;
    for (size_t i = 0; i < sizeof PROGRAM / sizeof *PROGRAM; i++) {
        wchar_t from[MAX_PATH];
        swprintf(from, MAX_PATH, L"%ls\\%ls\\%ls", unz, GAME_ZIP_DIR, PROGRAM[i]);
        path(d, g_online, PROGRAM[i]);
        if (!exists(from)) continue;  // (a file only some versions have)
        if (GetFileAttributesW(from) & FILE_ATTRIBUTE_DIRECTORY) delete_tree(d);  // no old version's leftovers
        if (!copy_tree(from, d)) {
            ok = 0;
            swprintf(g_copy_err, 512, L"couldn't copy %ls (is the online game still open?)", PROGRAM[i]);
        }
    }
    delete_tree(dl);
    if (ok) {
        path(d, g_online, L"game_version.txt");
        ok = write_all(d, GAME_VERSION "\r\n", (DWORD)strlen(GAME_VERSION) + 2);
    }
    return ok;
}

// One text setting in a settings file of the online copy (general.json, graphics.json): its value replaced, or the
// setting added first. 1 = the file has it now.
static int json_set(const wchar_t* file, const char* key, const char* val) {
    wchar_t p[MAX_PATH];
    DWORD n = 0;
    char *js, *out, *k, qk[80];
    size_t kl, vl = strlen(val);
    int ok = 0;
    snprintf(qk, sizeof qk, "\"%s\"", key);
    kl = strlen(qk);
    path(p, g_online, file);
    js = read_all(p, &n);
    if (!js) {
        char fresh[200];
        int m = snprintf(fresh, sizeof fresh, "{\n    %s: \"%s\"\n}\n", qk, val);
        return write_all(p, fresh, (DWORD)m);
    }
    out = malloc(n + kl + vl + 64);
    if (!out) {
        free(js);
        return 0;
    }
    if ((k = strstr(js, qk)) != NULL) {  // replace its value
        char *q1 = strchr(k + kl, '"'), *q2 = q1 ? strchr(q1 + 1, '"') : NULL;
        if (q1 && q2 && (size_t)(q2 - q1 - 1) == vl && strncmp(q1 + 1, val, vl) == 0) {
            ok = 1;  // already
        } else if (q1 && q2) {
            n = (DWORD)sprintf(out, "%.*s%s%s", (int)(q1 + 1 - js), js, val, q2);
            ok = write_all(p, out, n);
        }
    } else if ((k = strchr(js, '{')) != NULL) {  // add it first
        const char* rest = k + 1;
        while (*rest == ' ' || *rest == '\r' || *rest == '\n' || *rest == '\t') rest++;
        n = (DWORD)sprintf(out, "%.*s\n    %s: \"%s\"%s\n    %s", (int)(k + 1 - js), js, qk, val,
                           *rest == '}' ? "" : ",", rest);
        ok = write_all(p, out, n);
    }
    free(out);
    free(js);
    return ok;
}

// The picture's shape the same on every PC: Aspect Ratio "Original" (4:3) in the online copy's graphics.json. With
// "Expand" the game (v0.2.59) lays out its picture and part of its memory by each window's shape, so players with
// differently shaped windows would differ (2026-12-07 tests). Done before every start; the player's normal game keeps
// its own setting.
static void aspect_original(void) { json_set(L"graphics.json", "ar_option", "Original"); }

// Before a restart in a room (Lobby v2 group 2): the host's game options that differ, from the game (room block
// host_opts, one per line: "general.json board_movement Fast"). Only these two files and plain words are taken.
// Returns how many were put in.
static int host_opts_apply(const wchar_t* lines) {
    int n = 0;
    char all[800], *line, *next;
    if (!WideCharToMultiByte(CP_UTF8, 0, lines, -1, all, sizeof all, NULL, NULL)) return 0;
    for (line = all; line && *line; line = next) {
        char file[32], key[48], val[48];
        wchar_t wf[32];
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        if (sscanf(line, "%31s %47s %47s", file, key, val) != 3) continue;
        if (strcmp(file, "general.json") && strcmp(file, "graphics.json")) continue;
        if (strspn(key, "abcdefghijklmnopqrstuvwxyz_") != strlen(key)) continue;
        if (strspn(val, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-.") != strlen(val)) continue;
        if (!strcmp(key, "ar_option")) continue;  // (always Original: aspect_original)
        MultiByteToWideChar(CP_UTF8, 0, file, -1, wf, 32);
        n += json_set(wf, key, val);
    }
    return n;
}
