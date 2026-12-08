// The room (netplay UI milestone step 1): what the game's netplay DLL and the launcher share while players gather.
//
// The game window can't change while the game waits for the other players (it shows a new picture only when the game
// draws one, and the game is held at its first frame until everyone is in: probe 2026-12-07, docs/netplay-ui.md
// section 6). So the room lives in the launcher: the launcher makes a small shared memory block, names it in
// MP3NET_ROOM, and starts the game; the netplay DLL does all the connecting as before, writes the room into the block
// (players, pings, mods, ready, a sentence for the player) and reads the launcher's buttons from it (ready, start,
// kick, leave, the mods answer).
//
// Writing: the DLL bumps `seq` to odd, writes, bumps it to even; the launcher copies the block and keeps the copy only
// if `seq` was even and the same before and after. Buttons: the launcher sets a command word, the DLL takes it with
// InterlockedExchange(..., 0) (ready is a state, not a command: the DLL only reads it).
#ifndef ROOM_SHARED_H
#define ROOM_SHARED_H
#include <stdint.h>

#define ROOM_MAGIC 0x4D52334Du  // "M3RM"
#define ROOM_VERSION 8  // 2: Lobby v2 group 1 (chat, version + ports columns, kick reason, room info); 3: group 2
                        // (the game check table, the host's options for a restart); 4: group 3 (buffer, overlay);
                        // 5: group 4 (save data, replays); 6: group 5 (ports, 8 PCs); 7: group 6 (network modes)
#define ROOM_SEATS 8  // PCs in a room (Lobby v2 group 5: up to 8; 4 play, the rest watch)
#define ROOM_NAME_MAX 16  // characters a name may have
#define ROOM_CHAT_LINES 48  // the room's chat: the last this many lines
#define ROOM_CHAT_MAX 120   // characters in one chat line
#define ROOM_CHECK_ROWS 24  // the game check table: at most this many rows (program, ROM, mods, options, save)

enum {
    RP_CONNECTING = 0,  // looking for the host / the room is being made
    RP_ROOM = 1,        // in the room: players come and go, ready, start
    RP_MODS_ASK = 2,    // player: the host plays with other mods: `question`, answer with mods_answer
    RP_MODS_GET = 3,    // player: getting the host's mods
    RP_RESTART = 4,     // player: got the host's mods; the game closes, the launcher puts them in place and rejoins
    RP_PLAYING = 5,     // the match started (the launcher brings the game window to the front)
    RP_ENDED = 6,       // the room is gone: `status` says why (removed, the host closed it, couldn't connect, ...)
    RP_REOPEN = 7,      // host: restart from the last turn (group 7b): open the room again with `restart_plan`
};
enum {  // RoomPlayer.mods
    RM_UNKNOWN = 0,  // not known yet
    RM_SAME = 1,     // the same game, mods and settings as the host
    RM_DIFFER = 2,   // different: `problem` says what
    RM_GETTING = 3,  // getting the host's mods
    RM_RESTART = 4,  // got them: restarting the game
    RM_SAID_NO = 5,  // said No to the host's mods
    RM_HOST = 6,     // (the host's own row)
};
enum {  // the save everyone plays on (Lobby v2 group 4); nobody's own save file is changed during the match
    SAVE_HOST = 0,  // the host's save (default); nothing from the match is kept
    SAVE_NONE = 1,  // a new, empty save on every PC (nothing unlocked)
    SAVE_KEEP = 2,  // the host's save; afterwards the host's launcher offers to keep what the match saved
};
enum {  // RoomLine.kind
    RL_CHAT = 0,    // someone typed it (seat, name)
    RL_SYSTEM = 1,  // the room says: joined, left, settings
    RL_WARN = 2,    // the room warns: removed, a game differs
};
typedef struct {
    uint32_t kind;  // RL_*
    int32_t seat;   // who typed it (RL_CHAT), else -1
    wchar_t name[ROOM_NAME_MAX + 1];
    wchar_t text[ROOM_CHAT_MAX * 2 + 1];  // (system lines can be longer than typed ones)
} RoomLine;

enum {  // RoomCell.state: one cell of the game check table
    CK_NONE = 0,  // nobody in that seat
    CK_OK = 1,    // the same as the host's (green)
    CK_DIFF = 2,  // different from the host's (red): text says how
    CK_WAIT = 3,  // not known yet / being checked again (grey)
    CK_INFO = 4,  // the host's own column: what everyone else is compared with (white)
};
typedef struct {
    uint32_t state;   // CK_*
    wchar_t text[20]; // "OK", "1.2.0", "Fast", "Off", "Different", "Got it" ...
} RoomCell;
typedef struct {
    wchar_t name[40];  // "Game program", "ROM", "Mod: mp3_netplay", "Board Movement", "Save"
    RoomCell c[ROOM_SEATS];
} RoomCheckRow;

typedef struct {
    uint32_t here;   // 1 = in the room
    uint32_t ping;   // ms (0 = not measured yet / the host's own row on the host)
    uint32_t mods;   // RM_*
    uint32_t ready;  // 1 = pressed Ready (the host's row: always 1)
    uint32_t you;    // 1 = this PC's own row
    wchar_t name[ROOM_NAME_MAX + 1];
    wchar_t problem[160];  // RM_DIFFER: what differs (the first line)
    wchar_t ver[16];       // their Mario Party 3 Online version
    wchar_t ports[16];     // which controller ports they play ("1"; "" = none yet)
} RoomPlayer;

typedef struct {
    uint32_t magic, version;
    volatile long seq;  // odd while the DLL writes
    // ---- written by the DLL ----
    uint32_t phase;      // RP_*
    uint32_t host;       // 1 = this PC hosts
    uint32_t my_seat;    // 0 = host, 1-3 = players 2-4
    uint32_t can_start;  // host: Start match may be pressed
    uint32_t players;    // RP_PLAYING: how many play
    wchar_t code[32];    // host: the room code (empty until made)
    wchar_t status[400];      // one or two sentences for the player
    wchar_t question[1200];   // RP_MODS_ASK
    RoomPlayer p[ROOM_SEATS];
    uint32_t chat_n;                  // lines so far; line i is chat[i % ROOM_CHAT_LINES]
    RoomLine chat[ROOM_CHAT_LINES];
    volatile long chat_taken;         // the chat_seq the DLL has taken (the launcher may write the next line)
    // host: room info (Advanced)
    wchar_t local_addr[64];           // "192.168.1.20:27016" (this PC on the home network; "" = not known)
    wchar_t ext_addr[64];             // "81.2.3.4:27016" (this PC as the internet sees it; "" = not known yet)
    uint32_t port;                    // the game's network port
    uint32_t upnp;                    // the router forward: 0 off, 1 asking, 2 open, 3 the router said no
    wchar_t upnp_why[160];            // upnp 3: why
    // the game check table (Lobby v2 group 2): rows = what must match, columns = seats; the host makes it, players get
    // a copy through the room's messages
    uint32_t check_n;                 // rows
    uint32_t check_busy;              // host: re-checking now (Check again)
    RoomCheckRow check[ROOM_CHECK_ROWS];
    // RP_RESTART: the host's game options to put in the online copy before the game starts again, one per line:
    // "general.json board_movement Fast" ("" = none; only mods)
    wchar_t host_opts[400];
    // the buffer (Lobby v2 group 3)
    uint32_t delay_host;     // the host's setting (0 = Auto, else frames); on the host the same as delay_set
    uint32_t delay_suggest;  // Auto's pick from the worst ping of those in the room now
    uint32_t delay_now;      // in the match: the buffer now (0 = not playing yet)
    uint32_t ping_now;       // in the match: ping in ms (host: the worst of the players'; player: its own)
    uint32_t save_host;      // the host's save setting (SAVE_*), for the players' rooms
    // the ports (Lobby v2 group 5): the game's 4 controller ports, a byte each: 0 = CPU (no controller), else
    // seat * 4 + controller + 1 (which PC, and which of its controllers). PCs with no port watch.
    uint32_t port_map;       // as it is now (host: the one in use; player: the host's)
    wchar_t port_why[160];   // host: why the ports picked can't be used ("" = fine)
    // the network mode (Lobby v2 group 6): 0 Fair, 1 Host, 2 Golf, 3 Auto golf (Fair between turns), 4 Auto golf
    // (Host between turns)
    uint32_t mode_host;      // the host's (on the host the same as mode_set; in the match the one in use)
    uint32_t control;        // in the match: seat + 1 of the PC that makes the frames now (0 = Fair: the host waits
                             // for everyone)
    // restart from the last turn (Lobby v2 group 7b)
    uint32_t restart_kind;   // RP_RESTART: 1 = the host restarts the match (rejoin; no mods or options to put in)
    wchar_t restart_plan[300];  // RP_REOPEN: "PCs|name/controller|..." per game port, for MP3NET_AUTO_START
    // ---- written by the launcher ----
    volatile long ready;        // player: 1 = Ready (a state)
    volatile long cmd_start;    // host: 1 = Start match
    volatile long cmd_kick;     // host: seat + 1 to remove
    volatile long cmd_leave;    // 1 = leave the room / close it (the game closes)
    volatile long mods_answer;  // player: 1 = Yes, 2 = No
    volatile long cmd_manual;   // host: 1 = show the manual codes window
    volatile long chat_seq;     // bumped after writing chat_out (one line to send)
    wchar_t chat_out[ROOM_CHAT_MAX + 1];
    wchar_t kick_reason[80];    // host: written before cmd_kick ("" = no reason)
    volatile long cmd_check;    // host: 1 = check everyone's game again (Check again)
    volatile long delay_set;    // host: the buffer: 0 = Auto, 1-20 frames; in the match a change is applied live (the
                                // game's F6 box writes it too)
    // ---- written by both (the launcher at the start, the game's F6 box in the match; the launcher saves it) ----
    volatile long save_mode;    // host: SAVE_* (until the match starts)
    volatile long ports_on;     // host: 0 = automatic ports (1, 2, 3, 4 in the order players came), 1 = ports_set
    volatile long ports_set[4]; // host: each port as in port_map (in the match: only to another PC's controller)
    volatile long mode_set;     // host: the network mode (until the match starts)
    volatile long golf_take;    // golf, in the match: 1 = this PC takes control (the launcher's button)
    volatile long golf_give;    // golf, host, in the match: seat + 1 to give control to
    volatile long cmd_restart;  // host, in the match: 1 = restart from the last turn (the launcher's button)
    volatile long overlay;      // on-screen in the match: bit 0 ping, 1 buffer, 2 messages, 3 who's lagging; bit 31 =
                                // set (0 = all on)
} RoomShm;

#endif
