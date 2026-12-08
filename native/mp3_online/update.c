// Updates for the launcher (included by launcher.c). The launcher carries the netplay mod inside it, so updating the
// launcher updates the mod too; and every player in a match needs the same version (the game set check compares it).
//
// On start, a background thread asks GitHub for the newest release of the public repo (one HTTPS request to
// api.github.com, nothing about the player in it). If its tag (vX.Y.Z) is newer than LAUNCHER_VERSION, an Update
// button appears; nothing is downloaded until the player clicks it. Update downloads the release's .exe next to this
// one, checks it is a Windows program, swaps the two (Windows lets a running .exe be renamed: this one becomes
// "<name>.old", deleted on the next start), and starts the new one.
//
// Release steps: bump LAUNCHER_VERSION, build, tag vX.Y.Z on GitHub, attach the .exe (any name ending in .exe) and the
// player zip (tools/np_launcher_pack.py). Test hook: MP3ONLINE_UPDATE_URL = another address for the release info (a
// local test server; http allowed only then).
#include <winhttp.h>

#ifndef LAUNCHER_VERSION  // (tests build other versions with -DLAUNCHER_VERSION=...)
#define LAUNCHER_VERSION "0.11.0"
#endif
#define UPDATE_URL L"https://api.github.com/repos/drwienerful/mario-party-3-online/releases/latest"
#define WM_APP_UPDATE (WM_APP + 10)

static HWND g_update, g_update_lbl;
static char g_new_version[32];
static wchar_t g_new_url[1024];

// GET url into a buffer (redirects followed). NULL = failed. *n = size.
static char* http_get(const wchar_t* url, DWORD* n, int allow_http) {
    URL_COMPONENTS u;
    wchar_t host[256], urlpath[2048];
    HINTERNET s = NULL, c = NULL, r = NULL;
    char* buf = NULL;
    DWORD size = 0, cap = 0, got, code = 0, len = sizeof code;
    memset(&u, 0, sizeof u);
    u.dwStructSize = sizeof u;
    u.lpszHostName = host;
    u.dwHostNameLength = 256;
    u.lpszUrlPath = urlpath;
    u.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(url, 0, 0, &u)) return NULL;
    if (u.nScheme != INTERNET_SCHEME_HTTPS && !allow_http) return NULL;
    s = WinHttpOpen(L"mp3-online-launcher/" LAUNCHER_VERSION, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) s = WinHttpOpen(L"mp3-online-launcher", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                            WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) return NULL;
    WinHttpSetTimeouts(s, 10000, 10000, 15000, 60000);
    if (!(c = WinHttpConnect(s, host, u.nPort, 0))) goto done;
    r = WinHttpOpenRequest(c, L"GET", urlpath, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                           u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    if (!r) goto done;
    WinHttpAddRequestHeaders(r, L"Accept: application/vnd.github+json, application/octet-stream", (DWORD)-1,
                             WINHTTP_ADDREQ_FLAG_ADD);
    if (!WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(r, NULL))
        goto done;
    WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &code, &len, WINHTTP_NO_HEADER_INDEX);
    if (code != 200) goto done;
    for (;;) {
        if (size + 65536 + 1 > cap) {
            char* nb;
            cap = cap ? cap * 2 : 1 << 20;
            if (cap > (64u << 20) || !(nb = realloc(buf, cap))) {  // (nothing we fetch is anywhere near 64 MB)
                free(buf);
                buf = NULL;
                goto done;
            }
            buf = nb;
        }
        if (!WinHttpReadData(r, buf + size, 65536, &got)) {
            free(buf);
            buf = NULL;
            goto done;
        }
        if (!got) break;
        size += got;
    }
    buf[size] = 0;
    *n = size;
done:
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return buf;
}

// "v1.2.3" / "1.2.3" -> comparable number
static unsigned long long version_num(const char* v) {
    unsigned long long n = 0;
    int parts = 0;
    while (*v == 'v' || *v == 'V') v++;
    while (parts < 3) {
        n = n * 100000 + strtoul(v, (char**)&v, 10);
        parts++;
        if (*v != '.') break;
        v++;
    }
    while (parts++ < 3) n *= 100000;
    return n;
}

// The string value after "key": in JSON (no escapes inside: tags and URLs have none). 1 = found.
static int json_str(const char* js, const char* key, char* out, size_t cap, const char** after) {
    char k[64];
    const char *p, *e;
    snprintf(k, sizeof k, "\"%s\"", key);
    if (!(p = strstr(js, k))) return 0;
    p += strlen(k);
    while (*p == ' ' || *p == ':' || *p == '\n' || *p == '\r' || *p == '\t') p++;
    if (*p != '"') return 0;
    e = strchr(++p, '"');
    if (!e || (size_t)(e - p) >= cap) return 0;
    memcpy(out, p, (size_t)(e - p));
    out[e - p] = 0;
    if (after) *after = e;
    return 1;
}

static const wchar_t* update_url(wchar_t* buf, int* test) {
    *test = GetEnvironmentVariableW(L"MP3ONLINE_UPDATE_URL", buf, 1024) > 0;
    return *test ? buf : UPDATE_URL;
}

static DWORD WINAPI update_check_thread(void* arg) {
    wchar_t ub[1024];
    int test;
    DWORD n;
    char* js;
    char tag[32], url[1024];
    const char *p;
    (void)arg;
    js = http_get(update_url(ub, &test), &n, test);
    if (!js) return 0;  // offline, no release yet, GitHub busy: just no update offer
    if (json_str(js, "tag_name", tag, sizeof tag, NULL) && version_num(tag) > version_num(LAUNCHER_VERSION)) {
        // the first asset whose download address ends in .exe
        p = strstr(js, "\"assets\"");
        while (p && json_str(p, "browser_download_url", url, sizeof url, &p)) {
            size_t l = strlen(url);
            if (l > 4 && _stricmp(url + l - 4, ".exe") == 0) {
                snprintf(g_new_version, sizeof g_new_version, "%s", tag[0] == 'v' ? tag + 1 : tag);
                MultiByteToWideChar(CP_UTF8, 0, url, -1, g_new_url, 1024);
                PostMessageW(g_win, WM_APP_UPDATE, 0, 0);
                break;
            }
        }
    }
    free(js);
    return 0;
}

static void update_start_check(void) {
    wchar_t old[MAX_PATH + 8];
    GetModuleFileNameW(NULL, old, MAX_PATH);
    wcscat(old, L".old");  // left by the last update
    for (int i = 0; i < 20 && exists(old) && !DeleteFileW(old); i++) Sleep(100);
    CloseHandle(CreateThread(NULL, 0, update_check_thread, NULL, 0, NULL));
}

static void update_offer(void) {  // (window thread) a newer version is out
    wchar_t t[256];
    swprintf(t, 256, L"Version %hs is out (this is %hs). Everyone playing together needs the same version.",
             g_new_version, LAUNCHER_VERSION);
    SetWindowTextW(g_update_lbl, t);
    ShowWindow(g_update_lbl, SW_SHOW);
    ShowWindow(g_update, SW_SHOW);
}

// (window thread, Update clicked) download, swap, restart. 1 = the new version is starting (this one closes).
static int update_install(void) {
    wchar_t self[MAX_PATH], dl[MAX_PATH + 16], old[MAX_PATH + 8], ub[1024];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    DWORD n = 0;
    char* exe;
    int test;
    update_url(ub, &test);
    status(L"Downloading version %hs ...", g_new_version);
    UpdateWindow(g_status);
    exe = http_get(g_new_url, &n, test);
    if (!exe || n < 4096 || exe[0] != 'M' || exe[1] != 'Z') {
        free(exe);
        status(L"Couldn't download the update. Check your internet and try again (or download it from the "
               L"GitHub page).");
        return 0;
    }
    GetModuleFileNameW(NULL, self, MAX_PATH);
    swprintf(dl, MAX_PATH + 16, L"%ls.download", self);
    swprintf(old, MAX_PATH + 8, L"%ls.old", self);
    if (!write_all(dl, exe, n)) {
        free(exe);
        status(L"Couldn't save the update next to the launcher (is the folder read-only?).");
        return 0;
    }
    free(exe);
    DeleteFileW(old);
    if (!MoveFileExW(self, old, MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(dl);
        status(L"Couldn't replace the launcher (error %lu). Download the new version from the GitHub page.",
               GetLastError());
        return 0;
    }
    if (!MoveFileExW(dl, self, MOVEFILE_REPLACE_EXISTING)) {
        MoveFileExW(old, self, MOVEFILE_REPLACE_EXISTING);  // put this version back
        DeleteFileW(dl);
        status(L"Couldn't put the new version in place. Download it from the GitHub page.");
        return 0;
    }
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    {
        wchar_t cmd[MAX_PATH + 4];
        swprintf(cmd, MAX_PATH + 4, L"\"%ls\"", self);
        if (!CreateProcessW(self, cmd, NULL, NULL, FALSE, 0, NULL, g_self_dir, &si, &pi)) {
            status(L"Updated to version %hs: close the launcher and open it again.", g_new_version);
            return 0;
        }
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 1;
}
