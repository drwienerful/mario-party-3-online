// The mailbox (netplay Phase 5 step 1): short encrypted notes through a public ntfy server, so a player's address
// reaches the host without a reply code. Included by punch.c (uses say(), sha_mem()).
//
// Both sides derive everything from the secret in the short invite code: the mailbox name ("topic": a hash of the
// secret, so it means nothing to anyone else) and an AES-256-GCM key. Every note is encrypted with a fresh random
// nonce and checked on arrival (a note from anyone without the secret fails the check and is dropped). The server
// only ever holds unreadable bytes under a meaningless name; it sees the PCs' internet addresses when they connect,
// like any website. ntfy keeps notes 12 hours at most.
//
// Reading: one long-lived HTTPS request (GET <server>/<topic>/json?since=all: the notes already there, then each
// new one as it comes), on its own thread. Sending: one short POST per note, each on its own thread. The game's
// threads never wait on the network here: mb_post() and mb_take() only touch memory.
// MP3NET_MAILBOX: the server (default https://ntfy.sh; http:// allowed, for a local test server); "off" = no mailbox.
#include <winhttp.h>

#define MB_NOTE_MAX 96
#define MB_INBOX 64

static int g_mb_on;
static wchar_t g_mb_base[256];   // e.g. https://ntfy.sh
static char g_mb_topic[48];
static uint8_t g_mb_aes[32];
static CRITICAL_SECTION g_mb_lock;
static uint8_t g_mb_in[MB_INBOX][MB_NOTE_MAX];
static int g_mb_in_len[MB_INBOX], g_mb_in_head, g_mb_in_tail;
static volatile LONG g_mb_stop, g_mb_connected, g_mb_failures;
static BCRYPT_ALG_HANDLE g_mb_alg;
static BCRYPT_KEY_HANDLE g_mb_key;

static const char B64U[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
static int b64u_enc(const uint8_t* b, int n, char* out, int cap) {
    int k = 0;
    for (int i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)b[i] << 16 | (i + 1 < n ? (uint32_t)b[i + 1] << 8 : 0) | (i + 2 < n ? b[i + 2] : 0);
        int chars = i + 2 < n ? 4 : i + 1 < n ? 3 : 2;
        for (int c = 0; c < chars && k + 1 < cap; c++) out[k++] = B64U[(v >> (18 - 6 * c)) & 63];
    }
    out[k] = 0;
    return k;
}
static int b64u_dec(const char* s, int len, uint8_t* out, int cap) {  // bytes, or -1
    uint32_t acc = 0;
    int bits = 0, n = 0;
    for (int i = 0; i < len; i++) {
        const char* p = strchr(B64U, s[i]);
        if (!p || !s[i]) return -1;
        acc = acc << 6 | (uint32_t)(p - B64U);
        bits += 6;
        if (bits >= 8) {
            if (n >= cap) return -1;
            out[n++] = (uint8_t)(acc >> (bits - 8));
            bits -= 8;
        }
    }
    return n;
}

// nonce(12) | ciphertext | tag(16)
static int mb_seal(const uint8_t* plain, int n, uint8_t* out, int cap) {
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    ULONG got = 0;
    if (12 + n + 16 > cap) return -1;
    BCryptGenRandom(NULL, out, 12, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = out;
    info.cbNonce = 12;
    info.pbTag = out + 12 + n;
    info.cbTag = 16;
    if (BCryptEncrypt(g_mb_key, (PUCHAR)plain, (ULONG)n, &info, NULL, 0, out + 12, (ULONG)n, &got, 0) != 0) return -1;
    return 12 + n + 16;
}
static int mb_open(const uint8_t* in, int n, uint8_t* plain, int cap) {  // bytes, or -1 (not ours / damaged)
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    ULONG got = 0;
    int m = n - 28;
    if (m <= 0 || m > cap) return -1;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = (PUCHAR)in;
    info.cbNonce = 12;
    info.pbTag = (PUCHAR)in + 12 + m;
    info.cbTag = 16;
    if (BCryptDecrypt(g_mb_key, (PUCHAR)in + 12, (ULONG)m, &info, NULL, 0, plain, (ULONG)m, &got, 0) != 0) return -1;
    return m;
}

static HINTERNET mb_session(void) {
    HINTERNET s = WinHttpOpen(L"mp3-online-netplay", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                              WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) s = WinHttpOpen(L"mp3-online-netplay", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                            WINHTTP_NO_PROXY_BYPASS, 0);
    return s;
}
// A request to <server><path>; NULL = failed. *conn must be closed by the caller.
static HINTERNET mb_request(HINTERNET s, const wchar_t* method, const wchar_t* path, HINTERNET* conn) {
    URL_COMPONENTS u;
    wchar_t host[128];
    memset(&u, 0, sizeof u);
    u.dwStructSize = sizeof u;
    u.lpszHostName = host;
    u.dwHostNameLength = 128;
    u.dwUrlPathLength = 1;
    *conn = NULL;
    if (!WinHttpCrackUrl(g_mb_base, 0, 0, &u)) return NULL;
    if (!(*conn = WinHttpConnect(s, host, u.nPort, 0))) return NULL;
    return WinHttpOpenRequest(*conn, method, path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                              u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
}

static void mb_got(const char* b64, int len) {  // one note as it came: open it, keep it for mb_take
    uint8_t raw[MB_NOTE_MAX + 64], plain[MB_NOTE_MAX];
    int n = b64u_dec(b64, len, raw, sizeof raw), m;
    if (n < 0 || (m = mb_open(raw, n, plain, sizeof plain)) < 0) return;
    EnterCriticalSection(&g_mb_lock);
    if ((g_mb_in_head + 1) % MB_INBOX != g_mb_in_tail) {
        memcpy(g_mb_in[g_mb_in_head], plain, (size_t)m);
        g_mb_in_len[g_mb_in_head] = m;
        g_mb_in_head = (g_mb_in_head + 1) % MB_INBOX;
    }
    LeaveCriticalSection(&g_mb_lock);
}

static DWORD WINAPI mb_read_thread(LPVOID arg) {
    wchar_t path[128];
    (void)arg;
    swprintf(path, 128, L"/%hs/json?since=all", g_mb_topic);
    while (!g_mb_stop) {
        HINTERNET s = mb_session(), c = NULL, r = NULL;
        char line[4096];
        int ll = 0;
        DWORD code = 0, len = sizeof code, got;
        if (s) {
            WinHttpSetTimeouts(s, 8000, 8000, 8000, 90000);  // (ntfy sends a keepalive line every 45 s)
            r = mb_request(s, L"GET", path, &c);
        }
        if (r && WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(r, NULL) &&
            WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                                &code, &len, WINHTTP_NO_HEADER_INDEX) &&
            code == 200) {
            InterlockedExchange(&g_mb_connected, 1);
            g_mb_ever = 1;
            for (;;) {  // one JSON object per line
                char buf[1024];
                DWORD avail = 0;
                // (wait for SOME data first: a plain read would wait until the whole buffer is full, so a new note
                // would sit unread until more came)
                if (g_mb_stop || !WinHttpQueryDataAvailable(r, &avail) || !avail) break;
                if (!WinHttpReadData(r, buf, avail < sizeof buf ? avail : sizeof buf, &got) || !got) break;
                for (DWORD i = 0; i < got; i++) {
                    if (buf[i] != '\n') {
                        if (ll + 1 < (int)sizeof line) line[ll++] = buf[i];
                        continue;
                    }
                    line[ll] = 0;
                    ll = 0;
                    if (strstr(line, "\"event\":\"message\"")) {
                        char* m = strstr(line, "\"message\":\"");
                        if (m) {
                            char* e;
                            m += 11;
                            if ((e = strchr(m, '"'))) mb_got(m, (int)(e - m));
                        }
                    }
                }
            }
        } else if (!g_mb_stop) {
            InterlockedIncrement(&g_mb_failures);
        }
        InterlockedExchange(&g_mb_connected, 0);
        if (r) WinHttpCloseHandle(r);
        if (c) WinHttpCloseHandle(c);
        if (s) WinHttpCloseHandle(s);
        for (int i = 0; i < 20 && !g_mb_stop; i++) Sleep(100);  // then again (since=all: nothing is missed)
    }
    return 0;
}

static DWORD WINAPI mb_post_thread(LPVOID arg) {
    char* body = (char*)arg;
    wchar_t path[64];
    HINTERNET s = mb_session(), c = NULL, r = NULL;
    swprintf(path, 64, L"/%hs", g_mb_topic);
    if (s) {
        WinHttpSetTimeouts(s, 8000, 8000, 8000, 8000);
        r = mb_request(s, L"POST", path, &c);
    }
    if (!(r && WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, body, (DWORD)strlen(body), (DWORD)strlen(body), 0) &&
          WinHttpReceiveResponse(r, NULL)))
        InterlockedIncrement(&g_mb_failures);
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    if (s) WinHttpCloseHandle(s);
    free(body);
    return 0;
}

// Start the mailbox for this secret. 0 = turned off (MP3NET_MAILBOX=off) or no crypto.
static int mb_start(const uint8_t* secret, int n) {
    char env[256] = "";
    uint8_t buf[64], h[32];
    if (!GetEnvironmentVariableA("MP3NET_MAILBOX", env, sizeof env) || !env[0]) strcpy(env, "https://ntfy.sh");
    if (!_stricmp(env, "off")) return 0;
    MultiByteToWideChar(CP_UTF8, 0, env, -1, g_mb_base, 256);
    {  // the mailbox name and the key, each a hash of the secret with its own label
        memcpy(buf, secret, (size_t)n);
        memcpy(buf + n, "mp3o-topic", 10);
        sha_mem(buf, (size_t)n + 10, h);
        strcpy(g_mb_topic, "mp3o-");
        for (int i = 0; i < 12; i++) sprintf(g_mb_topic + 5 + 2 * i, "%02x", h[i]);
        memcpy(buf + n, "mp3o-aes", 8);
        sha_mem(buf, (size_t)n + 8, g_mb_aes);
    }
    if (BCryptOpenAlgorithmProvider(&g_mb_alg, BCRYPT_AES_ALGORITHM, NULL, 0) != 0 ||
        BCryptSetProperty(g_mb_alg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_GCM, sizeof BCRYPT_CHAIN_MODE_GCM, 0) != 0 ||
        BCryptGenerateSymmetricKey(g_mb_alg, &g_mb_key, NULL, 0, g_mb_aes, 32, 0) != 0)
        return 0;
    InitializeCriticalSection(&g_mb_lock);
    g_mb_on = 1;
    CloseHandle(CreateThread(NULL, 0, mb_read_thread, NULL, 0, NULL));
    return 1;
}

// Sealed and sent in the background. wait_ms > 0: wait up to that long for it to be sent (a game about to close).
static void mb_post_ex(const void* plain, int n, DWORD wait_ms) {
    uint8_t sealed[MB_NOTE_MAX + 64];
    char* body;
    HANDLE t;
    int m;
    if (!g_mb_on || n > MB_NOTE_MAX || (m = mb_seal((const uint8_t*)plain, n, sealed, sizeof sealed)) < 0) return;
    if (!(body = malloc((size_t)m * 2 + 8))) return;
    b64u_enc(sealed, m, body, m * 2 + 8);
    if (!(t = CreateThread(NULL, 0, mb_post_thread, body, 0, NULL))) return;
    if (wait_ms) WaitForSingleObject(t, wait_ms);
    CloseHandle(t);
}

static int mb_take(uint8_t* out) {  // the next note that came (its length), or 0
    int n = 0;
    if (!g_mb_on) return 0;
    EnterCriticalSection(&g_mb_lock);
    if (g_mb_in_tail != g_mb_in_head) {
        n = g_mb_in_len[g_mb_in_tail];
        memcpy(out, g_mb_in[g_mb_in_tail], (size_t)n);
        g_mb_in_tail = (g_mb_in_tail + 1) % MB_INBOX;
    }
    LeaveCriticalSection(&g_mb_lock);
    return n;
}

static void mb_stop(void) {  // the reading thread ends by itself at its next line (ntfy: 45 s at most)
    if (g_mb_on) InterlockedExchange(&g_mb_stop, 1);
}
