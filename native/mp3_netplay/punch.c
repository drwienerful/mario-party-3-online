// Connecting with codes, no port forwarding (netplay Phase 4 step 1). Included by netplay.c after modfix.c.
//
// The way it works comes from a friend's two-code hole punch (punch.py, "accountless P2P connectivity": STUN
// discovery + a mutual UDP burst), used with his permission. Each PC asks a free public STUN server, through the
// game's own UDP socket, which address the internet sees it at; the players swap those as short codes in any chat;
// then both sides send to each other at once, so each router lets the other's packets in.
//
//   Host  (MP3NET_HOST=port, MP3NET_CODES=1): makes a random match key and shows an INVITE code: its internet
//         address, its home-network addresses, the number of players and the key. A window lets the host copy it
//         and paste each player's REPLY code; from then on the host sends that player PK_PUNCH packets until the
//         player is heard from.
//   Guest (MP3NET_JOIN=<invite code>, MP3NET_SEAT): takes the host's addresses, the player count and the key from
//         the code, shows its own REPLY code (its internet and home addresses, its seat, a key check) in a window,
//         and sends to every host address until one answers; that one is used from then on.
// A host whose port is forwarded still works without the reply: the guest's packets get in anyway. Phase 5 step 2:
// the host asks its router for that forward itself (upnp.c, UPnP) and, if it works, puts the forwarded address in
// its codes and notes.
// Tests: MP3NET_CODE_DIR=dir: the host writes dir\invite.txt and reads dir\reply-<seat>.txt; MP3NET_JOIN=@file
// makes a guest wait for the invite in that file and write its reply to dir\reply-<seat>.txt.
//
// Phase 5 (short codes, no reply): when the mailbox is on (mailbox.c; MP3NET_MAILBOX, default ntfy.sh), the host's
// invite is SHORT: only a random secret. The match key, the mailbox name and its encryption key all come from it.
// The host posts a HOST note (its addresses, the number of players); each player posts a JOIN note (an id that
// stays the same when the player restarts, the player number it asks for or 0 = any, its addresses); the host
// answers each with a SEAT note (the player number it gives: the one asked for if free, else the lowest free one,
// the same one again for the same id) and punches to the player's addresses, as after a reply code. The player
// punches to the host's addresses once it has its number. The long invite and reply codes still work (the host's
// window shows the long one under "Manual codes"), for when the mailbox can't be reached.
//
// Long codes: bytes in Crockford base 32 (no I, L, O, U; those typed by mistake are read as 1, 1, 0, V), in groups of
// 5 with dashes; the last byte is a check, so a mistyped code is caught. Nothing from the game is in them. The short
// room code (12 characters, no 0/O/1/I) is in roomcode.h.
//
// Step 2 of the UI milestone (netplay 0.5.0): notes carry a format version (NOTE_VER; a HOST note ends with the
// host's netplay version, so a player with another version is told which); a host closing its room posts a CLOSED
// note; a player gives up with one plain sentence instead of waiting minutes (room mode: netplay.c, "the room,
// player"). Test switches: MP3NET_TEST_VIA=ip:port (player: reach the host only through that address, e.g. the chaos
// relay), MP3NET_TEST_DEAF=1 (player: nothing to or from the host: "can't connect"), MP3NET_TEST_NOTE_VER=n (host).
#include "roomcode.h"
#define NETPLAY_VERSION "0.12.0"  // (mods/netplay/mod.toml; shown to a player whose version differs)
#define PK_PUNCH 10
static HWND g_game_win;  // netplay.c's "waiting" box finds the game window; the codes window sits on it too
static BOOL CALLBACK find_game_window(HWND w, LPARAM lp);
#define CODE_INVITE 0xA1
#define CODE_REPLY  0xB1
#define CODE_MAX_LAN 3
#define SECRET_N RC_SECRET  // (roomcode.h: 12-character room codes since step 2 of the UI milestone)
#define NOTE_VER 9       // the notes' format: 1 = netplay 0.3.0/0.4.0; 2 = 0.5.0 (HOST notes end with the mod's version); 3 = 0.6.0 (room packets changed: Lobby v2); 4 = 0.7.0 (game check table); 5 = 0.8.0 (frame packets: buffer, ping); 6 = 0.9.0 (save settings: PK_SAVE count, HELLO dump); 7 = 0.10.0 (ports: NetHead pmap, 8 PCs); 8 = 0.11.0 (network modes: agreed packet layout, RELAY, MADE); 9 = 0.12.0 (repair: NetHead rs_*, RSYNC)
#define NOTE_CLOSED 'X'  // host: the room closed (a player who finds it is told at once)
#define NOTE_HOST 'H'
#define NOTE_JOIN 'J'
#define NOTE_SEAT 'A'

static const char B32[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";

static int g_codes;                   // 1 = host or guest connecting with codes
static int g_peer_locked;             // guest: the host answered from g_peer[0]: keep it
typedef struct { uint32_t ip; uint16_t port; } Ep;  // network byte order
typedef struct { Ep pub; uint16_t lan_port; uint32_t lan[CODE_MAX_LAN]; int nlan; } Eps;
static Eps g_me;                      // our own addresses (pub.ip = 0 until STUN answers)
static Eps g_host_eps;                // guest: the host's, from the invite
static Eps g_guest_eps[MAX_SEATS];    // host: each player's, from its reply
static int g_guest_has_reply[MAX_SEATS];
static int g_stun_done;               // 1 = answered, 2 = gave up
static DWORD g_stun_t0, g_stun_sent;
static struct sockaddr_in g_stun_srv[4];
static int g_stun_n;
static uint8_t g_stun_tid[12];
static DWORD g_punch_last;
static char g_paste_err[160];  // host: why the last pasted code was refused (shown for 15 s)
static DWORD g_paste_err_at;
static char g_code_dir[MAX_PATH];
static char g_my_code[96];            // host: the invite; guest: the reply ("" until STUN is done)
static int g_code_written;
static int g_short;                   // short invite code + mailbox (Phase 5)
static uint8_t g_secret[SECRET_N];
static char g_long_code[96];          // host: the Phase 4 invite, for "Manual codes"
static int g_seat_ready = 1;          // guest: 0 until the host gave us a player number (short codes)
static int g_seat_given = -1;         // guest: the number the host gave (-1 none yet)
static int g_want_seat;               // guest: MP3NET_SEAT if set, else 0 (any)
static uint8_t g_gid[8];              // guest: our id in the mailbox (the same after a restart)
static int g_have_host_note, g_mb_full;
static DWORD g_note_at;               // last HOST (host) / JOIN (guest) note posted
static uint8_t g_seat_gid[MAX_SEATS][8];
static int g_seat_taken[MAX_SEATS];
static DWORD g_seat_note_at[MAX_SEATS];
static int rm_is_kicked(const uint8_t* gid);  // (room.c) host: a player removed from the room
static char g_host_ver[16];           // player: the host's netplay version, when its notes are another format ("" = same)
static int g_room_closed;             // player: the host's CLOSED note came
static DWORD g_join_first_at;         // player: our first JOIN note
static DWORD g_seat_given_at;         // player: when the host gave us a number
static int g_mb_ever;                 // the mailbox answered at least once
static DWORD g_other_ver_at;          // host: a JOIN note of another format came (the room says so for a while)
static struct sockaddr_in g_test_via; // player (tests): the only address the host is reached through
static int g_test_deaf;               // player (tests): drop everything from the host
static int g_rm_removed;                      // player: the host removed us from the room

// ---- codes ----
static uint8_t code_check(const uint8_t* b, int n) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return (uint8_t)(h ^ (h >> 8) ^ (h >> 16) ^ (h >> 24));
}
static void code_enc(const uint8_t* b, int n, char* out, size_t cap) {
    uint32_t acc = 0;
    int bits = 0, k = 0, chars = 0;
    for (int i = 0; i < n || bits > 0; i++) {
        if (i < n) {
            acc = (acc << 8) | b[i];
            bits += 8;
        } else {
            acc <<= 5 - bits;
            bits = 5;
        }
        while (bits >= 5 && k + 2 < (int)cap) {
            if (chars && chars % 5 == 0) out[k++] = '-';
            out[k++] = B32[(acc >> (bits - 5)) & 31];
            bits -= 5;
            chars++;
        }
    }
    out[k] = 0;
}
static int code_dec(const char* s, uint8_t* out, int cap) {  // bytes, or -1
    uint32_t acc = 0;
    int bits = 0, n = 0;
    for (; *s; s++) {
        int c = (unsigned char)*s, v = -1;
        if (c == '-' || c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '"') continue;
        if (c >= 'a' && c <= 'z') c -= 32;
        if (c == 'I' || c == 'L') c = '1';
        if (c == 'O') c = '0';
        if (c == 'U') c = 'V';
        for (int j = 0; j < 32; j++)
            if (B32[j] == c) v = j;
        if (v < 0) return -1;
        acc = (acc << 5) | (uint32_t)v;
        bits += 5;
        if (bits >= 8) {
            if (n >= cap) return -1;
            out[n++] = (uint8_t)(acc >> (bits - 8));
            bits -= 8;
        }
    }
    return n;
}
static int eps_put(uint8_t* b, const Eps* e) {  // pub ip, pub port, lan port, n, lan ips
    int k = 0;
    memcpy(b + k, &e->pub.ip, 4), k += 4;
    memcpy(b + k, &e->pub.port, 2), k += 2;
    memcpy(b + k, &e->lan_port, 2), k += 2;
    b[k++] = (uint8_t)e->nlan;
    for (int i = 0; i < e->nlan; i++) memcpy(b + k, &e->lan[i], 4), k += 4;
    return k;
}
static int eps_get(const uint8_t* b, int n, Eps* e) {  // bytes used, or -1
    int k = 9;
    if (n < 9) return -1;
    memset(e, 0, sizeof *e);
    memcpy(&e->pub.ip, b, 4);
    memcpy(&e->pub.port, b + 4, 2);
    memcpy(&e->lan_port, b + 6, 2);
    e->nlan = b[8];
    if (e->nlan > CODE_MAX_LAN || n < 9 + 4 * e->nlan) return -1;
    for (int i = 0; i < e->nlan; i++) memcpy(&e->lan[i], b + k, 4), k += 4;
    return k;
}
static void make_invite(char* out, size_t cap) {
    uint8_t b[64];
    int k = 0;
    b[k++] = CODE_INVITE;
    k += eps_put(b + k, &g_me);
    b[k++] = (uint8_t)g_seats;
    memcpy(b + k, &g_key, 8), k += 8;
    b[k] = code_check(b, k), k++;
    code_enc(b, k, out, cap);
}
static void make_reply(char* out, size_t cap) {
    uint8_t b[64];
    int k = 0;
    b[k++] = CODE_REPLY;
    k += eps_put(b + k, &g_me);
    b[k++] = (uint8_t)g_seat;
    b[k++] = (uint8_t)g_key;
    b[k++] = (uint8_t)(g_key >> 8);
    b[k] = code_check(b, k), k++;
    code_enc(b, k, out, cap);
}
// An invite: the host's addresses, players, key. 0 = not an invite (or mistyped).
static int read_invite(const char* s, Eps* e, int* seats, uint64_t* key) {
    uint8_t b[64];
    int n = code_dec(s, b, sizeof b), k;
    if (n < 2 || b[0] != CODE_INVITE || code_check(b, n - 1) != b[n - 1]) return 0;
    k = eps_get(b + 1, n - 2, e);
    if (k < 0 || 1 + k + 9 != n - 1) return 0;
    *seats = b[1 + k];
    memcpy(key, b + 2 + k, 8);
    return *seats >= 2 && *seats <= MAX_SEATS;
}
// A reply, checked against our key: its seat, or -1 (with why).
static int read_reply(const char* s, Eps* e, const char** why) {
    uint8_t b[64];
    int n = code_dec(s, b, sizeof b), k;
    *why = "that isn't a reply code (check it was copied whole)";
    if (n < 2 || code_check(b, n - 1) != b[n - 1]) return -1;
    if (b[0] == CODE_INVITE) {
        *why = "that's an invite code: paste the code the PLAYER sent back";
        return -1;
    }
    if (b[0] != CODE_REPLY) return -1;
    k = eps_get(b + 1, n - 2, e);
    if (k < 0 || 1 + k + 3 != n - 1) return -1;
    if (b[2 + k] != (uint8_t)g_key || b[3 + k] != (uint8_t)(g_key >> 8)) {
        *why = "that reply is for another game (an older invite code?)";
        return -1;
    }
    if (b[1 + k] < 1 || b[1 + k] >= g_seats) {
        *why = "that player number isn't in this game";
        return -1;
    }
    return b[1 + k];
}
static void ep_text(const Ep* e, char* out, size_t cap) {
    char ip[INET_ADDRSTRLEN] = "?";
    inet_ntop(AF_INET, &e->ip, ip, sizeof ip);
    snprintf(out, cap, "%s:%u", ip, ntohs(e->port));
}
static struct sockaddr_in ep_addr(uint32_t ip, uint16_t port) {
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = ip;
    a.sin_port = port;
    return a;
}

#include "mailbox.c"  // the encrypted mailbox (Phase 5)
#include "upnp.c"     // the host's router forward (Phase 5 step 2)
static DWORD g_upnp_t0;
static int g_upnp_used;  // 1 = the forward is in our code (players reach us straight)

static void make_short(char* out, size_t cap) {  // the room code (roomcode.h)
    char c[16];
    rc_make(g_secret, c);
    snprintf(out, cap, "%s", c);
}
static int read_short(const char* s, uint8_t* secret) {  // 1 = a room code
    return rc_read(s, secret) == RC_OK;
}
static uint64_t secret_key(void) {  // the match key (in every game packet), from the secret
    uint8_t buf[32], h[32];
    uint64_t k;
    memcpy(buf, g_secret, SECRET_N);
    memcpy(buf + SECRET_N, "mp3o-key", 8);
    sha_mem(buf, SECRET_N + 8, h);
    memcpy(&k, h, 8);
    return k;
}
static int g_note_ver = NOTE_VER;  // (MP3NET_TEST_NOTE_VER: pretend to be another version, tests)
static void note_post_ex(uint8_t type, const uint8_t* body, int n, DWORD wait_ms) {
    uint8_t b[MB_NOTE_MAX];
    b[0] = 'M', b[1] = '3', b[2] = (uint8_t)g_note_ver, b[3] = type;
    memcpy(b + 4, body, (size_t)n);
    mb_post_ex(b, 4 + n, wait_ms);
}
static void note_post(uint8_t type, const uint8_t* body, int n) { note_post_ex(type, body, n, 0); }
// Host: the room is closing (the game closes next): tell players who come later, waiting at most 3 s for the post.
static void note_room_closed(void) {
    uint8_t z = 0;
    if (g_short && g_net == 1 && g_mb_on) note_post_ex(NOTE_CLOSED, &z, 1, 3000);
}
// The log was opened under the number the player started with; the host gave another: rename it.
// Player, after a restart: the host freed the place it gave us: post a JOIN note again and take the new number.
static void punch_ask_again(void) {
    g_seat_given = -1;
    g_seat_ready = 0;
    g_note_at = 0;
}
static void report_reseat(int old) {
    char a[MAX_PATH], b[MAX_PATH];
    if (!g_report || old == g_seat) return;
    fclose(g_report);
    snprintf(a, sizeof a, "%s\\autopsy-seat%d.txt", g_dir, old);
    snprintf(b, sizeof b, "%s\\autopsy-seat%d.txt", g_dir, g_seat);
    MoveFileExA(a, b, MOVEFILE_REPLACE_EXISTING);
    g_report = fopen(b, "a");
}

// ---- our own home-network addresses: the one the internet route uses first, then the PC's others ----
static void find_lan(void) {
    struct sockaddr_in me, to;
    int len = sizeof me;
    SOCKET s;
    g_me.nlan = 0;
    getsockname(g_sock, (struct sockaddr*)&me, &len);
    g_me.lan_port = me.sin_port;
    s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    to = ep_addr(0, htons(53));
    inet_pton(AF_INET, "8.8.8.8", &to.sin_addr);
    len = sizeof me;
    if (s != INVALID_SOCKET && connect(s, (struct sockaddr*)&to, sizeof to) == 0 &&
        getsockname(s, (struct sockaddr*)&me, &len) == 0 && me.sin_addr.s_addr)
        g_me.lan[g_me.nlan++] = me.sin_addr.s_addr;
    if (s != INVALID_SOCKET) closesocket(s);
    {
        char name[256];
        struct addrinfo hints, *res = NULL, *r;
        memset(&hints, 0, sizeof hints);
        hints.ai_family = AF_INET;
        if (gethostname(name, sizeof name) == 0 && getaddrinfo(name, NULL, &hints, &res) == 0) {
            for (r = res; r && g_me.nlan < CODE_MAX_LAN; r = r->ai_next) {
                uint32_t ip = ((struct sockaddr_in*)r->ai_addr)->sin_addr.s_addr;
                uint8_t a = (uint8_t)ip, b = (uint8_t)(ip >> 8);
                int dup = 0;
                if (a == 127 || (a == 169 && b == 254)) continue;  // loopback, no-network address
                for (int i = 0; i < g_me.nlan; i++) dup |= g_me.lan[i] == ip;
                if (!dup) g_me.lan[g_me.nlan++] = ip;
            }
            freeaddrinfo(res);
        }
    }
}

// ---- STUN (RFC 5389 binding request, through the game's socket) ----
static void stun_begin(void) {
    static const char* const servers[][2] = {
        {"stun.l.google.com", "19302"}, {"stun1.l.google.com", "19302"}, {"stun.cloudflare.com", "3478"}};
    struct addrinfo hints, *res;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    for (int i = 0; i < 3; i++) {
        res = NULL;
        if (getaddrinfo(servers[i][0], servers[i][1], &hints, &res) == 0 && res) {
            memcpy(&g_stun_srv[g_stun_n++], res->ai_addr, sizeof g_stun_srv[0]);
            freeaddrinfo(res);
        }
    }
    BCryptGenRandom(NULL, g_stun_tid, sizeof g_stun_tid, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    g_stun_t0 = GetTickCount();
    if (!g_stun_n) {
        g_stun_done = 2;
        say("network: can't look up the STUN servers (no internet?): codes will hold home addresses only\n");
    }
}
static void stun_send(void) {
    uint8_t req[20] = {0x00, 0x01, 0x00, 0x00, 0x21, 0x12, 0xA4, 0x42};
    memcpy(req + 8, g_stun_tid, 12);
    for (int i = 0; i < g_stun_n; i++)
        sendto(g_sock, (const char*)req, sizeof req, 0, (struct sockaddr*)&g_stun_srv[i], sizeof g_stun_srv[i]);
}
static int stun_answer(const uint8_t* p, int n) {  // 1 = it was the answer to ours (and g_me.pub is set)
    int k = 20;
    if (n < 20 || p[0] != 0x01 || p[1] != 0x01 || p[4] != 0x21 || p[5] != 0x12 || p[6] != 0xA4 || p[7] != 0x42 ||
        memcmp(p + 8, g_stun_tid, 12) != 0)
        return 0;
    while (k + 4 <= n) {
        int type = p[k] << 8 | p[k + 1], len = p[k + 2] << 8 | p[k + 3];
        const uint8_t* v = p + k + 4;
        if (k + 4 + len > n) break;
        if ((type == 0x0020 || type == 0x0001) && len >= 8 && v[1] == 1) {
            uint16_t port = (uint16_t)(v[2] << 8 | v[3]);
            uint8_t ip[4] = {v[4], v[5], v[6], v[7]};
            if (type == 0x0020) {
                port ^= 0x2112;
                ip[0] ^= 0x21, ip[1] ^= 0x12, ip[2] ^= 0xA4, ip[3] ^= 0x42;
            }
            if (!g_stun_done) {
                char t[32];
                memcpy(&g_me.pub.ip, ip, 4);
                g_me.pub.port = htons(port);
                g_stun_done = 1;
                ep_text(&g_me.pub, t, sizeof t);
                say("network: the internet sees this PC at %s (asked a STUN server, %lu ms)\n", t,
                    (unsigned long)(GetTickCount() - g_stun_t0));
            }
            return 1;
        }
        k += 4 + ((len + 3) & ~3);
    }
    return 1;
}

// ---- the codes window: shows our code with a Copy button; the host pastes replies into it ----
static HANDLE g_cw_thread;
static HWND g_cw, g_cw_code, g_cw_paste, g_cw_status;
static CRITICAL_SECTION g_cw_lock;
static char g_cw_code_text[96], g_cw_status_text[512], g_cw_pasted[MAX_SEATS * 2][96];
static int g_cw_npasted;
static int g_cw_manual;  // host, short codes: "Manual codes" clicked (show the long invite code and the paste box)
static HWND g_cw_manual_btn, g_cw_note, g_cw_paste_label, g_cw_add;
#define WM_CW_UPDATE (WM_APP + 2)

static void cw_copy(HWND w) {
    char t[96];
    HGLOBAL g;
    EnterCriticalSection(&g_cw_lock);
    memcpy(t, g_cw_code_text, sizeof t);
    LeaveCriticalSection(&g_cw_lock);
    if (g_cw_manual && t[0]) snprintf(t, sizeof t, "%s", g_long_code);
    if (!t[0] || !OpenClipboard(w)) return;
    EmptyClipboard();
    if ((g = GlobalAlloc(GMEM_MOVEABLE, strlen(t) + 1))) {
        memcpy(GlobalLock(g), t, strlen(t) + 1);
        GlobalUnlock(g);
        SetClipboardData(CF_TEXT, g);
    }
    CloseClipboard();
}
static LRESULT CALLBACK cw_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_COMMAND && LOWORD(wp) == 1) {
        cw_copy(w);
        return 0;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == 3) {  // Manual codes (short codes only)
        g_cw_manual = 1;
        ShowWindow(g_cw_manual_btn, SW_HIDE);
        ShowWindow(g_cw_note, SW_HIDE);
        ShowWindow(g_cw_paste_label, SW_SHOW);
        ShowWindow(g_cw_paste, SW_SHOW);
        ShowWindow(g_cw_add, SW_SHOW);
        PostMessageA(w, WM_CW_UPDATE, 0, 0);
        return 0;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == 2 && g_cw_paste) {  // Add
        char t[200];
        GetWindowTextA(g_cw_paste, t, sizeof t);
        SetWindowTextA(g_cw_paste, "");
        EnterCriticalSection(&g_cw_lock);
        if (t[0] && g_cw_npasted < MAX_SEATS * 2) snprintf(g_cw_pasted[g_cw_npasted++], 96, "%s", t);
        LeaveCriticalSection(&g_cw_lock);
        return 0;
    }
    if (msg == WM_CW_UPDATE) {
        char code[96], status[512];
        EnterCriticalSection(&g_cw_lock);
        memcpy(code, g_cw_code_text, sizeof code);
        memcpy(status, g_cw_status_text, sizeof status);
        LeaveCriticalSection(&g_cw_lock);
        if (!status[0] && !code[0]) {
            DestroyWindow(w);
            return 0;
        }
        if (g_cw_manual && code[0]) snprintf(code, sizeof code, "%s", g_long_code);
        SetWindowTextA(g_cw_code, code[0] ? code : "(finding your internet address ...)");
        SetWindowTextA(g_cw_status, status);
        return 0;
    }
    if (msg == WM_CLOSE) {  // closing it only hides it; the game goes on connecting
        ShowWindow(w, SW_MINIMIZE);
        return 0;
    }
    if (msg == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(w, msg, wp, lp);
}
static DWORD WINAPI cw_thread(LPVOID arg) {
    WNDCLASSA wc;
    MSG m;
    HFONT font = CreateFontA(-17, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
    HFONT mono = CreateFontA(-19, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Consolas");
    int host = (int)(intptr_t)arg, y = 12, h = host ? 300 : 210;
    HWND c;
    POINT p = {40, 120};
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = cw_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "mp3net_codes";
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    RegisterClassA(&wc);
    if (!g_game_win || !IsWindow(g_game_win)) EnumWindows(find_game_window, 0);
    if (g_game_win) ClientToScreen(g_game_win, &p);
    g_cw = CreateWindowExA(WS_EX_TOPMOST, wc.lpszClassName, g_net == 1 ? "Mario Party 3 online: invite" : "Mario Party 3 online: codes",
                           WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, p.x, p.y, 720, h, NULL, NULL,
                           wc.hInstance, NULL);
    if (!g_cw) return 0;
#define CW_CHILD(cls, text, style, x, yy, ww, hh, id, f)                                                             \
    c = CreateWindowExA(0, cls, text, WS_CHILD | WS_VISIBLE | (style), x, yy, ww, hh, g_cw, (HMENU)(intptr_t)(id),     \
                        wc.hInstance, NULL);                                                                         \
    SendMessageA(c, WM_SETFONT, (WPARAM)(f), TRUE);
    CW_CHILD("STATIC", host ? "Your INVITE code. Send it to the other players (in any chat):"
                            : "Your REPLY code. Send it back to the host (in the same chat):", 0, 14, y, 680, 22, 0, font);
    y += 26;
    CW_CHILD("EDIT", "", WS_BORDER | ES_READONLY | ES_AUTOHSCROLL, 14, y, 580, 30, 0, mono);
    g_cw_code = c;
    CW_CHILD("BUTTON", "Copy", BS_PUSHBUTTON, 604, y, 90, 30, 1, font);
    y += 44;
    if (host) {
        if (g_short && !g_cw_manual) {  // short codes: the paste box (manual reply codes) stays hidden until "Manual codes" is clicked
            CW_CHILD("BUTTON", "Manual codes", BS_PUSHBUTTON, 14, y, 150, 30, 3, font);
            g_cw_manual_btn = c;
            CW_CHILD("STATIC", "(only if a player can't join: shows a longer code for them)", 0, 176, y + 5, 510, 22, 0,
                     font);
            g_cw_note = c;
        }
        CW_CHILD("STATIC", "Paste a player's REPLY code here, then click Add (once per player):", 0, 14, y, 680, 22, 0,
                 font);
        g_cw_paste_label = c;
        y += 26;
        CW_CHILD("EDIT", "", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, 14, y, 580, 30, 0, mono);
        g_cw_paste = c;
        CW_CHILD("BUTTON", "Add", BS_DEFPUSHBUTTON, 604, y, 90, 30, 2, font);
        g_cw_add = c;
        y += 44;
        if (g_short && !g_cw_manual) {
            ShowWindow(g_cw_paste_label, SW_HIDE);
            ShowWindow(g_cw_paste, SW_HIDE);
            ShowWindow(g_cw_add, SW_HIDE);
        }
    }
    CW_CHILD("STATIC", "", 0, 14, y, 680, h - y - 50, 0, font);
    g_cw_status = c;
#undef CW_CHILD
    ShowWindow(g_cw, SW_SHOWNOACTIVATE);
    PostMessageA(g_cw, WM_CW_UPDATE, 0, 0);
    while (GetMessageA(&m, NULL, 0, 0) > 0) {
        if (!IsDialogMessageA(g_cw, &m)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
    }
    g_cw = NULL;
    DeleteObject(font);
    DeleteObject(mono);
    return 0;
}
static int g_cw_lock_ok;
static void cw_lock_init(void) {  // (the paste list uses the lock even when the window never opens: the room)
    if (!g_cw_lock_ok) {
        InitializeCriticalSection(&g_cw_lock);
        g_cw_lock_ok = 1;
    }
}
static void cw_set(const char* code, const char* status) {
    int changed;
    cw_lock_init();
    // the room is in the launcher: with a short code the window is only for "Manual codes" (long codes still need it)
    if (g_room && g_short && !g_cw_manual) return;
    if (!g_cw_thread) {
        g_cw_thread = CreateThread(NULL, 0, cw_thread, (LPVOID)(intptr_t)(g_net == 1), 0, NULL);
    }
    EnterCriticalSection(&g_cw_lock);
    changed = strcmp(g_cw_code_text, code) || strcmp(g_cw_status_text, status);
    snprintf(g_cw_code_text, sizeof g_cw_code_text, "%s", code);
    snprintf(g_cw_status_text, sizeof g_cw_status_text, "%s", status);
    LeaveCriticalSection(&g_cw_lock);
    if (changed && g_cw) PostMessageA(g_cw, WM_CW_UPDATE, 0, 0);
}

// ---- test files ----
static void code_file_write(const char* name, const char* text) {
    char path[MAX_PATH];
    FILE* f;
    if (!g_code_dir[0]) return;
    snprintf(path, sizeof path, "%s\\%s.tmp", g_code_dir, name);
    if ((f = fopen(path, "w"))) {
        fputs(text, f);
        fclose(f);
        char final[MAX_PATH];
        snprintf(final, sizeof final, "%s\\%s", g_code_dir, name);
        MoveFileExA(path, final, MOVEFILE_REPLACE_EXISTING);
    }
}

// ---- setup ----
// Host with MP3NET_CODES: a fresh random match key (the invite carries it).
static void punch_host_setup(void) {
    char buf[8];
    if (!GetEnvironmentVariableA("MP3NET_CODES", buf, sizeof buf) || atoi(buf) == 0) return;
    g_codes = 1;
    BCryptGenRandom(NULL, (PUCHAR)&g_key, sizeof g_key, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    GetEnvironmentVariableA("MP3NET_CODE_DIR", g_code_dir, sizeof g_code_dir);
    BCryptGenRandom(NULL, g_secret, SECRET_N, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    {  // MP3NET_REUSE_CODE: after a restart from the last turn (Lobby v2 group 7b) the room keeps its code
        char code[64];
        uint8_t sec[SECRET_N];
        if (GetEnvironmentVariableA("MP3NET_REUSE_CODE", code, sizeof code) && read_short(code, sec)) {
            memcpy(g_secret, sec, SECRET_N);
            say("network: the room keeps its code after the restart\n");
        }
    }
    if (mb_start(g_secret, SECRET_N)) {  // short codes: the key comes from the secret
        g_short = 1;
        g_key = secret_key();
    }
}
// Guest: MP3NET_JOIN holds an invite code (or @file, tests). 1 = it does (g_peer[0], seats and key are set).
static int punch_guest_setup(const char* join) {
    char text[300];
    Eps e;
    int seats;
    uint64_t key;
    snprintf(text, sizeof text, "%s", join);
    GetEnvironmentVariableA("MP3NET_CODE_DIR", g_code_dir, sizeof g_code_dir);
    if (join[0] == '@') {  // tests: wait up to 60 s for the host's invite file
        DWORD t0 = GetTickCount();
        text[0] = 0;
        while (!text[0] && GetTickCount() - t0 < 60000) {
            FILE* f = fopen(join + 1, "r");
            if (f) {
                if (!fgets(text, sizeof text, f)) text[0] = 0;
                fclose(f);
            }
            if (!text[0]) Sleep(100);
        }
    }
    if (read_short(text, g_secret)) {  // Phase 5: the rest comes through the mailbox
        char t[8];
        g_codes = 1;
        g_short = 1;
        g_key = secret_key();
        g_want_seat = GetEnvironmentVariableA("MP3NET_SEAT", t, sizeof t) ? atoi(t) : 0;
        g_seat_ready = 0;
        g_peer_known[0] = 0;
        if (!mb_start(g_secret, SECRET_N)) say("network: a short invite code needs the mailbox, but it is turned off\n");
        snprintf(g_join_text, sizeof g_join_text, "the host");
        return 1;
    }
    if (strchr(text, '.') || !read_invite(text, &e, &seats, &key)) return 0;
    g_codes = 1;
    g_host_eps = e;
    g_seats = seats;
    g_key = key;
    if (e.pub.ip) {
        g_peer[0] = ep_addr(e.pub.ip, e.pub.port);
    } else {
        g_peer[0] = ep_addr(e.lan[0], e.lan_port);
    }
    g_peer_known[0] = 1;
    {
        char t[32];
        ep_text(&e.pub, t, sizeof t);
        say("network: invite code: host at %s (internet)", e.pub.ip ? t : "(unknown)");
        for (int i = 0; i < e.nlan; i++) {
            Ep l = {e.lan[i], e.lan_port};
            ep_text(&l, t, sizeof t);
            say(", %s (home)", t);
        }
        say("; %d players\n", seats);
    }
    {  // tests: MP3NET_CODES_NO_LAN=1 = try only the host's internet address (as a guest elsewhere would)
        char t[8];
        if (GetEnvironmentVariableA("MP3NET_CODES_NO_LAN", t, sizeof t) && atoi(t) && e.pub.ip) {
            g_host_eps.nlan = 0;
            say("network: MP3NET_CODES_NO_LAN: trying only the host's internet address (test)\n");
        }
    }
    snprintf(g_join_text, sizeof g_join_text, "the host");
    return 1;
}
// Start of the handshake (the socket is bound): our addresses, and ask a STUN server for the internet one.
static void punch_start(void) {
    char tv[64];
    cw_lock_init();
    if (!g_codes) return;
    if (GetEnvironmentVariableA("MP3NET_TEST_NOTE_VER", tv, sizeof tv) && atoi(tv) > 0) g_note_ver = atoi(tv);
    if (g_net == 2 && GetEnvironmentVariableA("MP3NET_TEST_DEAF", tv, sizeof tv) && atoi(tv)) {
        g_test_deaf = 1;
        say("network: MP3NET_TEST_DEAF: nothing goes to or comes from the host (test)\n");
    }
    if (g_net == 2 && GetEnvironmentVariableA("MP3NET_TEST_VIA", tv, sizeof tv) && strchr(tv, ':')) {
        uint32_t ip = 0;
        *strchr(tv, ':') = 0;
        inet_pton(AF_INET, tv, &ip);
        g_test_via = ep_addr(ip, htons((u_short)atoi(tv + strlen(tv) + 1)));
        say("network: MP3NET_TEST_VIA: the host only through %s:%u (test)\n", tv, ntohs(g_test_via.sin_port));
    }
    find_lan();
    stun_begin();
    if (g_net == 1) {  // the router forward (own thread); its details kept in saves\mp3_netplay for a later cleanup
        wchar_t w[MAX_PATH];
        char path[MAX_PATH];
        swprintf(w, MAX_PATH, L"%ls\\saves", g_data_dir);
        CreateDirectoryW(w, NULL);
        swprintf(w, MAX_PATH, L"%ls\\saves\\mp3_netplay", g_data_dir);
        CreateDirectoryW(w, NULL);
        snprintf(path, sizeof path, "%ls\\saves\\mp3_netplay\\upnp.txt", g_data_dir);
        g_upnp_t0 = GetTickCount();
        upnp_open(ntohs(g_me.lan_port), path);
    }
    if (g_short && g_net == 2) {  // our id in the mailbox: the same each time this game copy joins this match
        uint8_t buf[SECRET_N + 2 * MAX_PATH + 64], h[32];
        char pc[64] = "";
        DWORD pn = sizeof pc;
        size_t k = SECRET_N, dl = wcslen(g_data_dir) * 2;
        memcpy(buf, g_secret, SECRET_N);
        memcpy(buf + k, g_data_dir, dl), k += dl;
        GetComputerNameA(pc, &pn);
        memcpy(buf + k, pc, strlen(pc)), k += strlen(pc);
        sha_mem(buf, k, h);
        memcpy(g_gid, h, 8);
    }
    if (!(g_short && g_net == 2)) cw_set("", "Finding this PC's internet address ...");  // (short: no window)
}
static void punch_stop(void) {
    if (g_codes && !(g_short && g_net == 2)) cw_set("", "");
    mb_stop();
}
// What a short-code player is waiting for (the "waiting" box over the game).
static const char* punch_guest_status(void) {
    if (g_mb_full) return "The host's game is full (all player numbers are taken).";
    if (!g_mb_connected && g_mb_failures >= 3)
        return "Joining: can't reach the room service (ntfy.sh) yet. Check your internet ...";
    if (!g_have_host_note) return "Joining: looking for the room ...";
    return "Joining: waiting for the host's game to let you in ...";
}

// A packet that isn't a normal game packet (STUN), or a PK_PUNCH: handled here. 1 = done with it.
static int punch_packet(const char* pkt, int n, const struct sockaddr_in* from) {
    NetHead h;
    if (!g_codes) return 0;
    if (n >= 20 && stun_answer((const uint8_t*)pkt, n)) return 1;
    if (n < (int)sizeof h) return 1;
    memcpy(&h, pkt, sizeof h);
    if (h.magic != NET_MAGIC || h.key_lo != (uint32_t)g_key || h.key_hi != (uint32_t)(g_key >> 32)) return 0;
    if (g_net == 2 && (g_test_deaf || (g_test_via.sin_port && (from->sin_addr.s_addr != g_test_via.sin_addr.s_addr ||
                                                                from->sin_port != g_test_via.sin_port))))
        return 1;  // (tests: not from the host's only address, or nothing from the host at all)
    if (g_net == 2 && !g_start_seen && h.type == PK_FRAME && h.ended) return 1;  // (an old match's last FRAMEs)
    if (g_net == 2 && !g_peer_locked) {  // the first host address that answers is the one to use
        char t[32];
        Ep e = {from->sin_addr.s_addr, from->sin_port};
        g_peer[0] = *from;
        g_peer_locked = 1;
        ep_text(&e, t, sizeof t);
        say("network: the host answered from %s\n", t);
    }
    if (h.type != PK_PUNCH) return 0;
    if (g_net == 1 && h.seat >= 1 && h.seat < (uint32_t)g_seats) {  // a player's punch got in: answer it
        NetHead r;
        head_init(&r, PK_PUNCH, h.seat);
        sendto(g_sock, (const char*)&r, sizeof r, 0, (const struct sockaddr*)from, sizeof *from);
    }
    return 1;
}

static void punch_send(uint32_t ip, uint16_t port, uint32_t seat) {
    NetHead h;
    struct sockaddr_in a = ep_addr(ip, port);
    if (!ip || !port || g_test_deaf) return;
    head_init(&h, PK_PUNCH, seat);
    sendto(g_sock, (const char*)&h, sizeof h, 0, (struct sockaddr*)&a, sizeof a);
}

// Every turn of the handshake loop: STUN retries, our code once known, pasted replies, punch packets, the window.
static void punch_tick(DWORD now, const uint32_t* got) {
    char status[512] = "";
    if (!g_codes) return;
    if (!g_stun_done && (!g_stun_sent || now - g_stun_sent >= 400)) {
        stun_send();
        g_stun_sent = now;
    }
    if (!g_stun_done && now - g_stun_t0 > 4000) {
        g_stun_done = 2;
        say("network: no STUN server answered: codes will hold home addresses only\n");
    }
    if (g_stun_done && !g_my_code[0] && g_net == 1 && g_upnp_state == 1 && now - g_upnp_t0 < 4000) {
        // (the router is still answering: the code waits for it, so it can hold the forwarded address)
    } else if (g_stun_done && !g_my_code[0]) {
        if (g_net == 1 && g_upnp_thread) {
            char t[32];
            Ep e = {g_upnp_ext_ip, g_upnp_ext_port};
            ep_text(&e, t, sizeof t);
            if (g_upnp_state == 1) {
                say("network: the router hasn't answered about a forward yet (UPnP); going on without it\n");
            } else if (g_upnp_state != 2) {
                say("network: no router forward (UPnP): %s; players get in by punching through\n", g_upnp_why);
            } else if (upnp_is_private(g_upnp_ext_ip)) {
                say("network: the router forwarded the port, but its internet side is %s, another home or internet "
                    "company network: no use, removed; players get in by punching through\n", t);
                upnp_close(0);
            } else if (g_stun_done == 1 && g_upnp_ext_ip != g_me.pub.ip) {
                char st[32];
                ep_text(&g_me.pub, st, sizeof st);
                say("network: the router forwarded the port at %s, but the internet sees this PC at %s (a VPN?): "
                    "removed; players get in by punching through\n", t, st);
                upnp_close(0);
            } else {
                g_me.pub = e;
                g_upnp_used = 1;
                say("network: the router (%s) forwards %s to this PC (UPnP): players get straight in\n",
                    g_upnp_router, t);
            }
        }
        if (g_net == 1) {
            make_invite(g_short ? g_long_code : g_my_code, sizeof g_my_code);
            if (g_short) {
                make_short(g_my_code, sizeof g_my_code);
                say("network: invite code %s (mailbox %hs; manual code %s)\n", g_my_code, g_mb_topic, g_long_code);
            } else {
                say("network: invite code %s\n", g_my_code);
            }
            code_file_write("invite.txt", g_my_code);
            if (g_short) code_file_write("invite-manual.txt", g_long_code);  // (tests: np_test --manual-codes)
        } else if (g_short) {
            // (no reply code: the JOIN note carries our addresses)
        } else {
            char name[32];
            make_reply(g_my_code, sizeof g_my_code);
            say("network: reply code %s\n", g_my_code);
            snprintf(name, sizeof name, "reply-%d.txt", g_seat);
            code_file_write(name, g_my_code);
        }
    }
    if (g_short && g_stun_done && g_net == 1) {  // ---- mailbox, host ----
        uint8_t b[MB_NOTE_MAX], body[64];
        int n;
        if (!g_note_at || now - g_note_at >= 60000) {  // our HOST note (again now and then: a lost post)
            body[0] = (uint8_t)g_seats;
            n = 1 + eps_put(body + 1, &g_me);
            memcpy(body + n, NETPLAY_VERSION, strlen(NETPLAY_VERSION));  // (format 2: the version ends the note)
            n += (int)strlen(NETPLAY_VERSION);
            note_post(NOTE_HOST, body, n);
            g_note_at = now;
        }
        while ((n = mb_take(b)) > 0) {
            Eps e;
            int s = -1;
            if (n >= 4 && b[0] == 'M' && b[1] == '3' && b[3] == NOTE_JOIN && b[2] != NOTE_VER) {
                if (!g_other_ver_at) say("network: a player with another netplay version (notes format %u) tried to join\n", b[2]);
                g_other_ver_at = now;
                continue;
            }
            if (n < 13 || b[0] != 'M' || b[1] != '3' || b[3] != NOTE_JOIN || eps_get(b + 13, n - 13, &e) < 0) continue;
            if (rm_is_kicked(b + 4)) {  // removed from the room: it can't take a number again
                memcpy(body, b + 4, 8);
                body[8] = 0xFE;
                note_post(NOTE_SEAT, body, 9);
                continue;
            }
            for (int i = 1; i < g_seats; i++)  // the same player again (e.g. back after getting our mods)
                if (g_seat_taken[i] && !memcmp(g_seat_gid[i], b + 4, 8)) s = i;
            if (s < 0 && b[12] >= 1 && b[12] < g_seats && !g_seat_taken[b[12]]) s = b[12];
            for (int i = 1; i < g_seats && s < 0; i++)
                if (!g_seat_taken[i]) s = i;
            memcpy(body, b + 4, 8);
            body[8] = s < 0 ? 0xFF : (uint8_t)s;
            if (s < 0) {
                note_post(NOTE_SEAT, body, 9);
                continue;
            }
            if (!g_seat_taken[s]) say("network: player %d joined through the mailbox\n", s + 1);
            g_seat_taken[s] = 1;
            memcpy(g_seat_gid[s], b + 4, 8);
            g_guest_eps[s] = e;
            g_guest_has_reply[s] = 1;
            if (!g_seat_note_at[s] || now - g_seat_note_at[s] >= 1500) {
                note_post(NOTE_SEAT, body, 9);
                g_seat_note_at[s] = now;
            }
        }
    }
    if (g_short && g_net == 2) {  // ---- mailbox, player ----
        uint8_t b[MB_NOTE_MAX], body[64];
        int n;
        if (g_stun_done && g_seat_given < 0 && !g_mb_full && !g_host_ver[0] && (!g_note_at || now - g_note_at >= 8000)) {
            memcpy(body, g_gid, 8);
            body[8] = (uint8_t)g_want_seat;
            n = 9 + eps_put(body + 9, &g_me);
            note_post(NOTE_JOIN, body, n);
            g_note_at = now;
            if (!g_join_first_at) g_join_first_at = now;
        }
        while ((n = mb_take(b)) > 0) {
            if (n < 4 || b[0] != 'M' || b[1] != '3') continue;
            if (b[2] != NOTE_VER) {  // the host's game is another version: say which (format 2+: it is in the HOST note)
                if (!g_host_ver[0]) {
                    Eps e;
                    int k = b[3] == NOTE_HOST && n >= 5 && b[2] >= 2 ? eps_get(b + 5, n - 5, &e) : -1;
                    if (k >= 0 && n - 5 - k > 0 && n - 5 - k < (int)sizeof g_host_ver)
                        memcpy(g_host_ver, b + 5 + k, (size_t)(n - 5 - k));
                    else
                        snprintf(g_host_ver, sizeof g_host_ver, "?");
                    say("network: the host's notes are format %u (ours %u): netplay %s, ours %s\n", b[2], NOTE_VER,
                        g_host_ver, NETPLAY_VERSION);
                }
                continue;
            }
            if (b[3] == NOTE_CLOSED) {
                if (!g_room_closed) say("network: the host's note: the room closed\n");
                g_room_closed = 1;
                continue;
            }
            if (b[3] == NOTE_HOST && n >= 5 && !g_have_host_note) {
                Eps e;
                if (eps_get(b + 5, n - 5, &e) < 0 || b[4] < 2 || b[4] > MAX_SEATS) continue;
                if (g_test_via.sin_port) {  // (tests: the host only through this address)
                    memset(&e, 0, sizeof e);
                    e.pub.ip = g_test_via.sin_addr.s_addr;
                    e.pub.port = g_test_via.sin_port;
                    g_peer_locked = 0;
                }
                g_host_eps = e;
                g_seats = b[4];
                // (not when the host already answered from an address: e.g. a restart, where the host's punches
                // come before the note; that address works, the note's internet one may not from here)
                if (!g_peer_locked) g_peer[0] = e.pub.ip ? ep_addr(e.pub.ip, e.pub.port) : ep_addr(e.lan[0], e.lan_port);
                g_peer_known[0] = 1;
                g_have_host_note = 1;
                {
                    char t[32], c8[8];
                    ep_text(&e.pub, t, sizeof t);
                    say("network: the host's note: at %s (internet)", e.pub.ip ? t : "(unknown)");
                    for (int i = 0; i < e.nlan; i++) {
                        Ep l = {e.lan[i], e.lan_port};
                        ep_text(&l, t, sizeof t);
                        say(", %s (home)", t);
                    }
                    say("; %d players\n", g_seats);
                    if (GetEnvironmentVariableA("MP3NET_CODES_NO_LAN", c8, sizeof c8) && atoi(c8) && e.pub.ip) {
                        g_host_eps.nlan = 0;
                        say("network: MP3NET_CODES_NO_LAN: trying only the host's internet address (test)\n");
                    }
                }
            } else if (b[3] == NOTE_SEAT && n >= 13 && !memcmp(b + 4, g_gid, 8) && g_seat_given < 0) {
                if (b[12] == 0xFE) {
                    if (!g_rm_removed) say("network: the host removed this PC from the room\n");
                    g_rm_removed = 1;
                    continue;
                }
                if (b[12] == 0xFF) {
                    if (!g_mb_full) say("network: the host's game is full\n");
                    g_mb_full = 1;
                    continue;
                }
                g_seat_given = b[12];
                g_seat_given_at = now;
            }
        }
        if (!g_seat_ready && g_have_host_note && g_seat_given >= 1 && g_seat_given < g_seats) {
            int old = g_seat;
            g_seat = g_seat_given;
            report_reseat(old);
            g_seat_ready = 1;
            say("network: the host made this PC player %d of %d\n", g_seat + 1, g_seats);
        }
    }
    if (g_net == 1) {
        // replies pasted into the window (or, in tests, files)
        char pasted[MAX_SEATS * 2][96];
        int np = 0;
        EnterCriticalSection(&g_cw_lock);
        np = g_cw_npasted;
        memcpy(pasted, g_cw_pasted, sizeof pasted);
        g_cw_npasted = 0;
        LeaveCriticalSection(&g_cw_lock);
        if (g_code_dir[0] && now - g_punch_last >= 100) {
            for (int s = 1; s < g_seats && np < MAX_SEATS * 2; s++) {
                char path[MAX_PATH];
                FILE* f;
                if (g_guest_has_reply[s]) continue;
                snprintf(path, sizeof path, "%s\\reply-%d.txt", g_code_dir, s);
                if ((f = fopen(path, "r"))) {
                    if (fgets(pasted[np], 96, f)) np++;
                    fclose(f);
                    remove(path);  // read once, like a paste
                }
            }
        }
        for (int i = 0; i < np; i++) {
            Eps e;
            const char* why;
            int s = read_reply(pasted[i], &e, &why);
            if (s < 0) {
                say("network: a pasted reply code was refused: %s\n", why);
                snprintf(g_paste_err, sizeof g_paste_err, "That code didn't work: %s.\n\n", why);
                g_paste_err_at = now;
                continue;
            }
            if (!g_guest_has_reply[s]) say("network: got player %d's reply code\n", s + 1);
            g_guest_eps[s] = e;
            g_guest_has_reply[s] = 1;
            g_seat_taken[s] = 1;  // (a manual player: the mailbox gives this number to nobody else)
        }
        // punch to every player whose reply we have, all through the wait (one that restarts after getting our mods
        // comes back on the same port and needs the path kept open)
        if (now - g_punch_last >= 100) {
            for (int s = 1; s < g_seats; s++) {
                const Eps* e = &g_guest_eps[s];
                if (!g_guest_has_reply[s]) continue;
                punch_send(e->pub.ip, e->pub.port, (uint32_t)s);
                for (int i = 0; i < e->nlan; i++) punch_send(e->lan[i], e->lan_port, (uint32_t)s);
            }
            g_punch_last = now;
        }
        if (g_paste_err[0] && now - g_paste_err_at < 15000) snprintf(status, sizeof status, "%s", g_paste_err);
        {
            char line[96];
            int here = 1;
            for (int s = 1; s < g_seats; s++) here += got[s] > 0;
            snprintf(line, sizeof line, "%d of %d players here%s\n", here, g_seats,
                     g_upnp_used ? "  (your router opened the game's port)" : "");
            strncat(status, line, sizeof status - strlen(status) - 1);
        }
        for (int s = 1; s < g_seats; s++) {
            char line[96];
            snprintf(line, sizeof line, "Player %d: %s\n", s + 1,
                     got[s] ? "connected"
                     : g_guest_has_reply[s] ? (g_short ? "joining ..." : "reply code added, connecting ...")
                     : g_short && !g_cw_manual ? "waiting for them (they paste your code and click Start)"
                                            : "waiting for their reply code");
            strncat(status, line, sizeof status - strlen(status) - 1);
        }
        cw_set(g_my_code, status);
    } else if (g_short) {
        if (g_seat_ready && !g_peer_locked && now - g_punch_last >= 50) {  // every address of the host
            const Eps* e = &g_host_eps;
            punch_send(e->pub.ip, e->pub.port, (uint32_t)g_seat);
            for (int i = 0; i < e->nlan; i++) punch_send(e->lan[i], e->lan_port, (uint32_t)g_seat);
            g_punch_last = now;
        }
    } else {
        if (!g_peer_locked && now - g_punch_last >= 50) {  // every address of the host, until one answers
            const Eps* e = &g_host_eps;
            punch_send(e->pub.ip, e->pub.port, (uint32_t)g_seat);
            for (int i = 0; i < e->nlan; i++) punch_send(e->lan[i], e->lan_port, (uint32_t)g_seat);
            g_punch_last = now;
        }
        cw_set(g_my_code, g_peer_locked ? "Connected to the host."
                          : g_my_code[0] ? "Waiting for the host to paste your reply code ...\n\n(If it takes "
                                           "long: check the host pasted the newest code, and that both of you "
                                           "allowed the game on networks when Windows asked.)"
                                         : "Finding this PC's internet address ...");
    }
}
