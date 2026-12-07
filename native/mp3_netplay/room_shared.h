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
#define ROOM_VERSION 1
#define ROOM_SEATS 4
#define ROOM_NAME_MAX 16  // characters a name may have

enum {
    RP_CONNECTING = 0,  // looking for the host / the room is being made
    RP_ROOM = 1,        // in the room: players come and go, ready, start
    RP_MODS_ASK = 2,    // player: the host plays with other mods: `question`, answer with mods_answer
    RP_MODS_GET = 3,    // player: getting the host's mods
    RP_RESTART = 4,     // player: got the host's mods; the game closes, the launcher puts them in place and rejoins
    RP_PLAYING = 5,     // the match started (the launcher brings the game window to the front)
    RP_ENDED = 6,       // the room is gone: `status` says why (removed, the host closed it, couldn't connect, ...)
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

typedef struct {
    uint32_t here;   // 1 = in the room
    uint32_t ping;   // ms (0 = not measured yet / the host's own row on the host)
    uint32_t mods;   // RM_*
    uint32_t ready;  // 1 = pressed Ready (the host's row: always 1)
    uint32_t you;    // 1 = this PC's own row
    wchar_t name[ROOM_NAME_MAX + 1];
    wchar_t problem[160];  // RM_DIFFER: what differs (the first line)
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
    // ---- written by the launcher ----
    volatile long ready;        // player: 1 = Ready (a state)
    volatile long cmd_start;    // host: 1 = Start match
    volatile long cmd_kick;     // host: seat + 1 to remove
    volatile long cmd_leave;    // 1 = leave the room / close it (the game closes)
    volatile long mods_answer;  // player: 1 = Yes, 2 = No
    volatile long cmd_manual;   // host: 1 = show the manual codes window
} RoomShm;

#endif
