// The room (netplay UI milestone step 1). Included by netplay.c after punch.c; net_handshake uses it.
//
// With MP3NET_ROOM (set by the launcher: the name of a RoomShm block it made, room_shared.h) the handshake becomes a
// room: the host's game takes up to 4 players as they come (player numbers in join order, through the mailbox) and
// starts only when the host presses Start match in the launcher, with everyone there ready; the number of players is
// whoever is in the room then. Players send their name and Ready in every HELLO; the host sends everyone the room
// (PK_ROOM) every 300 ms. A player who stops answering for 8 s has left (120 s while restarting with the host's mods).
// The host can remove a player (PK_ROOM with first = 1; the mailbox then answers that player "removed") or close the
// room (first = 2); a player who leaves sends PK_BYE. Either way that game closes itself and the launcher says why.
// Without MP3NET_ROOM (np_test, the .bat package) nothing here runs and the handshake works as before.
#define PK_ROOM 11
#define PK_BYE 12
#define ROOM_LEFT_MS 8000         // a player silent this long has left the room
#define ROOM_RESTART_MS 120000    // ... unless it said it is restarting with our mods
#define ROOM_JOINING_MS 30000     // a player number given through the mailbox, but no HELLO this long: gone
#define ROOM_IDLE_MS (30 * 60000) // host: nobody in the room for 30 min: close it (never wait forever)
#define ROOM_FIND_MS 25000        // player: the mailbox works but the room's note (or the host's answer) isn't there: gone
#define ROOM_REACH_MS 25000       // player: given a number, but nothing from the host's game this long: can't connect

typedef struct {
    char name[48];  // UTF-8
    uint32_t ready;
    char ver[16];   // our netplay version (Lobby v2)
} RoomHello;  // the body of a player's HELLO
typedef struct {
    uint8_t here, mods, ready, pad;
    uint16_t ping, pad2;
    char name[48];
    char ver[16];
} RoomWireP;
typedef struct {
    RoomWireP p[ROOM_SEATS];
    uint8_t delay_set;      // the host's buffer setting: 0 = Auto, else frames (Lobby v2 group 3)
    uint8_t delay_suggest;  // Auto's pick from the worst ping now
    uint8_t save_mode;      // the save everyone plays on (SAVE_*; Lobby v2 group 4)
    uint8_t save_gen;       // which save the host sends now (it changes when the host picks another mode)
    uint32_t pmap;          // the ports (Lobby v2 group 5; as RoomShm.port_map)
    uint8_t mode;           // the network mode (Lobby v2 group 6; MODE_*)
    uint8_t mpad[3];
} RoomWire;  // the body of PK_ROOM

static HANDLE g_room_map;
static int g_rm_playing;                  // the match started: pop_say shows the box over the game again
static char g_rm_name[MAX_SEATS][48];     // host: every player's name (UTF-8); [our seat] = ours
static uint32_t g_rm_ready[MAX_SEATS];    // host: each player's Ready
static char g_rm_ver[MAX_SEATS][16];      // host: each player's netplay version (from its HELLO)
static DWORD g_rm_heard[MAX_SEATS];       // host: when each seat was last heard from (or given out)
static DWORD g_rm_hello_t[MAX_SEATS];     // host: the send time (HELLO.ack_a) of the newest HELLO read from each seat
static RoomWire g_rm_wire;                // player: the room as the host last sent it
static int g_rm_have_wire;
static uint8_t g_rm_kicked[8][8];         // host: mailbox ids of players removed from the room
static int g_rm_nkicked;
static struct sockaddr_in g_rm_kicked_addr[8];
static DWORD g_rm_kicked_at[8];
static char g_rm_status[400];             // what pop_say would have shown (the handshake's sentence)

static void rm_w(wchar_t* out, int cap, const char* utf8) {  // (too long: cut, never dropped)
    static wchar_t tmp[2048];
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, tmp, 2048);
    if (n <= 0) tmp[0] = 0;
    tmp[2047] = 0;
    wcsncpy(out, tmp, (size_t)cap - 1);
    out[cap - 1] = 0;
}

// The launcher's block, if it made one. The name comes from MP3NET_NAME (what the player typed in the launcher).
static void room_open(void) {
    wchar_t name[128];
    if (!GetEnvironmentVariableW(L"MP3NET_ROOM", name, 128)) return;
    g_room_map = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name);
    if (g_room_map) g_room = (RoomShm*)MapViewOfFile(g_room_map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(RoomShm));
    if (g_room && (g_room->magic != ROOM_MAGIC || g_room->version != ROOM_VERSION)) {
        say("network: the launcher's room block is from another version: not used\n");
        UnmapViewOfFile(g_room);
        g_room = NULL;
    }
    if (!g_room) return;
    {
        wchar_t w[64];
        char u[48];
        int k = 0;
        if (!GetEnvironmentVariableW(L"MP3NET_NAME", w, 64)) w[0] = 0;
        w[ROOM_NAME_MAX] = 0;
        for (wchar_t* c = w; *c; c++) {  // printable only
            if (*c < 32) *c = L' ';
        }
        if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, u, sizeof u, NULL, NULL)) u[0] = 0;
        while (u[k] == ' ') k++;
        snprintf(g_rm_name[0], sizeof g_rm_name[0], "%s", u[k] ? u + k : "Player");
    }
    say("network: the room is shown in the launcher (name \"%s\")\n", g_rm_name[0]);
}

static void rm_begin(void) {
    InterlockedIncrement(&g_room->seq);
    MemoryBarrier();
}
static void rm_end(void) {
    MemoryBarrier();
    InterlockedIncrement(&g_room->seq);
}

// The sentence the handshake would show in its box over the game: in room mode it goes to the launcher instead.
static void room_status(const char* text) { snprintf(g_rm_status, sizeof g_rm_status, "%s", text); }

// Host: is a mailbox id one the host removed?
static int rm_is_kicked(const uint8_t* gid) {
    for (int i = 0; i < g_rm_nkicked; i++) {
        if (!memcmp(g_rm_kicked[i], gid, 8)) return 1;
    }
    return 0;
}
// Host: a packet from a removed player's address (for 15 s after): ignored, so it can't come back by itself.
static int rm_from_kicked(const struct sockaddr_in* a) {
    for (int i = 0; i < g_rm_nkicked && i < 8; i++) {
        if (GetTickCount() - g_rm_kicked_at[i] < 15000 && g_rm_kicked_addr[i].sin_addr.s_addr == a->sin_addr.s_addr &&
            g_rm_kicked_addr[i].sin_port == a->sin_port)
            return 1;
    }
    return 0;
}

// The game closes now (left / removed / the room closed / restarting with the host's mods): the launcher takes over.
// TerminateProcess, not ExitProcess: nothing in the game has started yet, and DLLs' shutdown code can wait on threads.
static void room_quit(const char* why) {
    say("network: %s: closing the game\n", why);
    if (g_report) fflush(g_report);
    TerminateProcess(GetCurrentProcess(), 0);
}

// Guest: the HELLO body (our name, Ready).
static void room_hello_body(RoomHello* b) {
    memset(b, 0, sizeof *b);
    snprintf(b->name, sizeof b->name, "%s", g_rm_name[0]);
    if (g_rejoin && g_room && !g_room->ready) InterlockedExchange(&g_room->ready, 1);  // (after a restart: Ready)
    b->ready = g_room ? (g_room->ready != 0) : 1;
    snprintf(b->ver, sizeof b->ver, "%s", NETPLAY_VERSION);
}

// The room is over for this PC (the game closes next): why, for the launcher.
static void room_end_say(const char* why) {
    if (!g_room) return;
    rm_begin();
    g_room->phase = RP_ENDED;
    rm_w(g_room->status, 400, why);
    rm_end();
}
