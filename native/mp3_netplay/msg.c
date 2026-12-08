// Reliable messages (Lobby v2 group 1): numbered messages between the host and each player, resent until the other
// side confirms them, delivered in order and once. Included by netplay.c after room.c. Used for the room's chat and its
// system lines now; later for settings that change during a match.
//
// PK_MSG: first = the number of the first message in the body, count = how many, ack_b = the next number we expect
// from the other side (everything below it arrived). Body: per message u16 length, u8 kind, u8 0, then the bytes.
// Peers: host = seats 1-3 (each player); player = 0 (the host). A sender keeps up to MSG_RING unconfirmed messages;
// while any wait, it sends them again every MSG_RESEND ms. A new arrival is confirmed within MSG_RESEND ms (an empty
// PK_MSG when there's nothing to send).
#define PK_MSG 13
#define MSG_MAX 500      // bytes in one message
#define MSG_RING 64      // unconfirmed messages kept per peer
#define MSG_RESEND 120   // ms
#define MSG_BODY 1200    // bytes of messages in one packet (fits one UDP packet on any network)
enum {
    MS_CHAT = 1,  // player -> host: a chat line (UTF-8)
    MS_LINE = 2,  // host -> player: a line for the room's chat: u8 kind (RL_*), u8 seat (255 = none), name\0 text\0
    MS_CHECK = 3,    // host -> player: a row of the game check table: u8 row, u8 rows, u8 busy, name\0, then per seat
                     // u8 state (CK_*), text\0
    MS_RECHECK = 4,  // host -> player: check your game again and send it (Check again)
};
typedef struct {
    uint16_t len;
    uint8_t kind, pad;
    uint8_t data[MSG_MAX];
} Msg;
typedef struct {
    Msg out[MSG_RING];
    uint32_t out_next;   // the number the next new message gets
    uint32_t out_acked;  // every message below this one was confirmed
    uint32_t in_next;    // the next number expected from the other side
    int need_ack;        // something arrived since our last packet: confirm it
    DWORD sent_at;
} MsgPeer;
static MsgPeer g_msg[MAX_SEATS];

static void msg_reset(int p) { memset(&g_msg[p], 0, sizeof g_msg[p]); }

// Queue a message for peer p. 0 = not queued (too long, or MSG_RING already waiting: the peer is gone or very slow).
static int msg_send(int p, int kind, const void* data, size_t len) {
    MsgPeer* m = &g_msg[p];
    Msg* o;
    if (len > MSG_MAX || m->out_next - m->out_acked >= MSG_RING) return 0;
    o = &m->out[m->out_next % MSG_RING];
    o->len = (uint16_t)len;
    o->kind = (uint8_t)kind;
    o->pad = 0;
    memcpy(o->data, data, len);
    m->out_next++;
    m->sent_at = 0;  // send soon
    return 1;
}

// Send what's waiting for peer p (and the confirmation of what came). Called every loop turn.
static void msg_flush(int p, DWORD now) {
    MsgPeer* m = &g_msg[p];
    uint8_t body[MSG_BODY];
    size_t k = 0;
    uint32_t n = 0;
    NetHead h;
    if (m->out_acked == m->out_next && !m->need_ack) return;
    if (m->sent_at && now - m->sent_at < MSG_RESEND) return;
    for (uint32_t s = m->out_acked; s != m->out_next; s++) {
        const Msg* o = &m->out[s % MSG_RING];
        if (k + 4 + o->len > sizeof body) break;
        memcpy(body + k, &o->len, 2);
        body[k + 2] = o->kind;
        body[k + 3] = 0;
        memcpy(body + k + 4, o->data, o->len);
        k += 4 + o->len;
        n++;
    }
    head_init(&h, PK_MSG, g_net == 1 ? (uint32_t)p : (uint32_t)g_seat);
    h.first = m->out_acked;
    h.count = n;
    h.ack_b = m->in_next;
    net_send(p, &h, body, k);
    m->need_ack = 0;
    m->sent_at = now ? now : 1;
}

// A PK_MSG from peer p: confirmations, then each new message in order to deliver(p, kind, data, len).
static void msg_packet(int p, const NetHead* h, const char* pkt, int n,
                       void (*deliver)(int p, int kind, const uint8_t* data, size_t len)) {
    MsgPeer* m = &g_msg[p];
    const uint8_t* b = (const uint8_t*)pkt + sizeof(NetHead);
    size_t left = n > (int)sizeof(NetHead) ? (size_t)n - sizeof(NetHead) : 0;
    if ((int32_t)(h->ack_b - m->out_acked) > 0 && (int32_t)(m->out_next - h->ack_b) >= 0) m->out_acked = h->ack_b;
    for (uint32_t i = 0; i < h->count && i < 64; i++) {
        uint16_t len;
        uint32_t seq = h->first + i;
        if (left < 4) break;
        memcpy(&len, b, 2);
        if (len > MSG_MAX || left < 4u + len) break;
        if (seq == m->in_next) {
            m->in_next++;
            deliver(p, b[2], b + 4, len);
        }
        m->need_ack = 1;  // new or a repeat: either way, confirm
        b += 4 + len;
        left -= 4 + len;
    }
}

// ---- the room's chat (lobby) ----
// The host keeps the one true order: a player's line goes to the host (MS_CHAT), and the host sends every line,
// typed or from the room ("Sam joined"), to every player (MS_LINE) and shows it itself. A player who comes in gets
// the last RM_HIST lines first. Chat text never goes in the logs (only that a line came, and its length).
#define RM_HIST 12
typedef struct {
    uint8_t kind;
    int8_t seat;
    char name[48];
    char text[ROOM_CHAT_MAX * 6 + 1];
} RmHist;
static RmHist g_rm_hist[RM_HIST];
static uint32_t g_rm_nhist;

static void rm_append(int kind, int seat, const char* name, const char* text) {  // this PC's chat list
    RoomLine* l;
    if (!g_room) return;
    rm_begin();
    l = &g_room->chat[g_room->chat_n % ROOM_CHAT_LINES];
    l->kind = (uint32_t)kind;
    l->seat = seat;
    rm_w(l->name, ROOM_NAME_MAX + 1, name);
    rm_w(l->text, ROOM_CHAT_MAX * 2 + 1, text);
    g_room->chat_n++;
    rm_end();
    ov_line(kind, name, text);
}

static size_t rm_line_body(uint8_t* b, int kind, int seat, const char* name, const char* text) {
    size_t nl = strlen(name), tl = strlen(text);
    if (nl > 47) nl = 47;
    if (tl > MSG_MAX - 4 - nl) tl = MSG_MAX - 4 - nl;
    b[0] = (uint8_t)kind;
    b[1] = (uint8_t)(seat < 0 ? 255 : seat);
    memcpy(b + 2, name, nl);
    b[2 + nl] = 0;
    memcpy(b + 3 + nl, text, tl);
    b[3 + nl + tl] = 0;
    return 4 + nl + tl;
}

// Host: a line for everyone in the room (and this PC's list).
static void room_line(int kind, int seat, const char* name, const char* fmt, ...) {
    char text[ROOM_CHAT_MAX * 6 + 1];
    uint8_t b[MSG_MAX];
    size_t n;
    va_list ap;
    RmHist* hh;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    rm_append(kind, seat, name, text);
    if (kind != RL_CHAT) say("network: room line: %s\n", text);
    hh = &g_rm_hist[g_rm_nhist++ % RM_HIST];
    hh->kind = (uint8_t)kind;
    hh->seat = (int8_t)seat;
    snprintf(hh->name, sizeof hh->name, "%s", name);
    snprintf(hh->text, sizeof hh->text, "%s", text);
    n = rm_line_body(b, kind, seat, name, text);
    for (int s = 1; s < MAX_SEATS; s++) {
        if (g_peer_known[s]) msg_send(s, MS_LINE, b, n);
    }
}

// Host: a player just came in: the last lines first, so their chat starts where everyone's is.
static void room_history_to(int s) {
    uint32_t first = g_rm_nhist > RM_HIST ? g_rm_nhist - RM_HIST : 0;
    for (uint32_t i = first; i < g_rm_nhist; i++) {
        const RmHist* hh = &g_rm_hist[i % RM_HIST];
        uint8_t b[MSG_MAX];
        msg_send(s, MS_LINE, b, rm_line_body(b, hh->kind, hh->seat, hh->name, hh->text));
    }
}

// Typed text -> one clean line (UTF-8): no control characters, no leading/trailing spaces. "" = nothing to send.
static void rm_clean(char* t) {
    char* e;
    for (char* c = t; *c; c++) {
        if ((uint8_t)*c < 32) *c = ' ';
    }
    while (*t == ' ') memmove(t, t + 1, strlen(t));
    e = t + strlen(t);
    while (e > t && e[-1] == ' ') *--e = 0;
}

// A message arrived (msg_packet's deliver).
static volatile LONG g_recheck_req;  // player: the host asked us to check our game again
static void chk_row_in(const uint8_t* d, size_t len);
static void rm_deliver(int p, int kind, const uint8_t* data, size_t len) {
    char t[MSG_MAX + 1];
    if (g_net == 2 && kind == MS_CHECK) {
        chk_row_in(data, len);
        return;
    }
    if (g_net == 2 && kind == MS_RECHECK) {
        say("network: the host asked us to check our game again\n");
        InterlockedExchange(&g_recheck_req, 1);
        return;
    }
    if (g_net == 1 && kind == MS_CHAT && p >= 1 && p < MAX_SEATS) {
        memcpy(t, data, len);
        t[len] = 0;
        rm_clean(t);
        if (!t[0]) return;
        say("network: a chat line from player %d (%u bytes)\n", p + 1, (unsigned)strlen(t));
        room_line(RL_CHAT, p, g_rm_name[p][0] ? g_rm_name[p] : "Player", "%s", t);
    } else if (g_net == 2 && kind == MS_LINE && len >= 4) {
        const char *name, *text;
        memcpy(t, data, len);
        t[len] = 0;
        name = t + 2;
        if (name + strlen(name) >= t + len) return;  // (no text after the name)
        text = name + strlen(name) + 1;
        rm_append(t[0], (uint8_t)t[1] == 255 ? -1 : (uint8_t)t[1], name, text);
    }
}

// The launcher's chat box: a line typed here (or a quick message). Host: to everyone; player: to the host.
static void room_chat_tick(void) {
    long seq;
    char t[ROOM_CHAT_MAX * 6 + 1];
    if (!g_room || (seq = g_room->chat_seq) == g_room->chat_taken) return;
    MemoryBarrier();
    {
        wchar_t w[ROOM_CHAT_MAX + 1];
        memcpy(w, (const void*)g_room->chat_out, sizeof w);
        w[ROOM_CHAT_MAX] = 0;
        if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, t, sizeof t - 1, NULL, NULL)) t[0] = 0;
        t[sizeof t - 1] = 0;
    }
    InterlockedExchange(&g_room->chat_taken, seq);
    rm_clean(t);
    if (!t[0]) return;
    if (g_net == 1) room_line(RL_CHAT, 0, g_rm_name[0], "%s", t);
    else if (g_seat_ready) msg_send(0, MS_CHAT, t, strlen(t));
}

// ---- the game check table (Lobby v2 group 2) ----
// The host makes it (gs_table) every room turn; when it changes it goes into this PC's block and, as MS_CHECK rows, to
// every player (all rows again, at most every 500 ms, and only when the player's message queue has room for them).
static GcTable g_chk;
static uint64_t g_chk_hash, g_chk_sent[MAX_SEATS];
static DWORD g_chk_sent_at[MAX_SEATS];
static int g_chk_busy;

static void chk_row_block(int i, int n, int busy, const GcRow* r) {  // one row into this PC's block
    RoomCheckRow* o;
    if (!g_room || i < 0 || i >= ROOM_CHECK_ROWS) return;
    rm_begin();
    o = &g_room->check[i];
    rm_w(o->name, 40, r->name);
    for (int s = 0; s < ROOM_SEATS; s++) {
        o->c[s].state = s < MAX_SEATS ? r->c[s].state : CK_NONE;
        rm_w(o->c[s].text, 20, s < MAX_SEATS ? r->c[s].text : "");
    }
    g_room->check_n = (uint32_t)(n < ROOM_CHECK_ROWS ? n : ROOM_CHECK_ROWS);
    g_room->check_busy = (uint32_t)busy;
    rm_end();
}

static size_t chk_row_body(uint8_t* b, int i, int n, int busy, const GcRow* r) {
    size_t k = 3, l = strlen(r->name);
    b[0] = (uint8_t)i, b[1] = (uint8_t)n, b[2] = (uint8_t)busy;
    memcpy(b + k, r->name, l + 1);
    k += l + 1;
    for (int s = 0; s < MAX_SEATS; s++) {
        l = strlen(r->c[s].text);
        b[k++] = r->c[s].state;
        memcpy(b + k, r->c[s].text, l + 1);
        k += l + 1;
    }
    return k;
}

static int chk_str(const uint8_t* d, size_t len, size_t* k, char* dst, size_t cap) {  // a \0-ended string; 0 = cut off
    size_t l = 0;
    while (*k + l < len && d[*k + l]) l++;
    if (*k + l >= len) return 0;
    snprintf(dst, cap, "%.*s", (int)l, (const char*)d + *k);
    *k += l + 1;
    return 1;
}

static void chk_row_in(const uint8_t* d, size_t len) {  // player: a row from the host
    GcRow r;
    size_t k = 3;
    if (len < 3 || d[0] >= ROOM_CHECK_ROWS || d[1] > ROOM_CHECK_ROWS) return;
    memset(&r, 0, sizeof r);
    if (!chk_str(d, len, &k, r.name, sizeof r.name)) return;
    for (int s = 0; s < MAX_SEATS; s++) {
        if (k >= len) return;
        r.c[s].state = d[k] <= CK_INFO ? d[k] : CK_NONE;
        k++;
        if (!chk_str(d, len, &k, r.c[s].text, sizeof r.c[s].text)) return;
    }
    chk_row_block(d[0], d[1], d[2], &r);
}

// Host: the table now (made by the caller into g_chk), to the block and to the players.
static void chk_publish(DWORD now) {
    uint64_t hh = key_hash("chk");
    for (size_t k = 0; k < sizeof g_chk; k++) hh = (hh ^ ((const uint8_t*)&g_chk)[k]) * 0x100000001B3ull;
    hh ^= (uint64_t)g_chk_busy;
    if (hh != g_chk_hash) {
        g_chk_hash = hh;
        for (uint32_t i = 0; i < g_chk.n; i++) chk_row_block((int)i, (int)g_chk.n, g_chk_busy, &g_chk.r[i]);
    }
    for (int s = 1; s < MAX_SEATS; s++) {
        MsgPeer* m = &g_msg[s];
        if (!g_peer_known[s] || g_chk_sent[s] == hh || now - g_chk_sent_at[s] < 500) continue;
        if (MSG_RING - (m->out_next - m->out_acked) < g_chk.n + 8) continue;  // (room for the rows and some chat)
        for (uint32_t i = 0; i < g_chk.n; i++) {
            uint8_t b[MSG_MAX];
            msg_send(s, MS_CHECK, b, chk_row_body(b, (int)i, (int)g_chk.n, g_chk_busy, &g_chk.r[i]));
        }
        g_chk_sent[s] = hh;
        g_chk_sent_at[s] = now;
    }
}
