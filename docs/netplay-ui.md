# Netplay UI: a real interface (step 0, research and design, 2026-12-07)

The brief asks for an interface someone who barely uses computers can follow: no console, no IP address, no router
settings. It was written before Phases 4 and 5, so part of it already exists. This doc says what is left, what the
game lets a mod draw, how players connect, and sketches every screen. **Nothing is built yet: the choices at the
end are yours.**

## 1. Where we are (launcher 0.3.0, netplay mod 0.3.0, game v0.2.59)

| Brief item | Today |
|---|---|
| No console, no .bat | **Done.** `Mario Party 3 Online.exe` (our launcher, a plain Windows window): Host / Join, Start. The .bat files and `MP3NET_*` settings still work underneath for the tests. |
| No IP address, no router settings | **Done.** One short code (`R5ACH-R87RX-3EC1Z-YRYB0`); the PCs find each other through an encrypted mailbox (ntfy.sh) and connect directly (hole punching); the host's router opens the port by itself when it allows (UPnP). |
| Player numbers automatic | **Done** (join order). The host still picks "2/3/4 players" in the launcher. |
| Mods check, download, backup | **Done**, but in a Windows message box, and afterwards the player closes the game and clicks Start again. |
| Corner note (delay/ping), "Waiting for Player N" | Corner note **done** (drawn inside the game window). Waiting is a line in that note, no buttons. |
| "Your name", lobby list with ping / mods / ready, kick, Start button | **Not built.** |
| Controller check in the lobby | **Not built.** |
| Every error as one plain sentence + what to do | **Partly.** Several messages are plain already; some still show technical words. |
| Leave online match, auto-restart after a mod download | **Not built.** |

So the work left is the **lobby** (names, slots, ready, kick, controller check, mods in the lobby), the **in-match
boxes**, **plain errors everywhere**, the **automatic restart**, and **packaging**. Connecting already works the way
the brief wanted.

## 2. How a mod can draw menus in this game

### What the game offers mods: recompui (RecompFrontend `b2c5c18`, the commit v0.2.59 pins)

The game exports 120 `recompui_*` functions to mods (`recompui/src/api/ui_api.cpp`). The netplay mod already uses
them for its corner note. They draw with the same engine as the game's own settings menus (RmlUi), on top of the
game picture, and keep drawing even while the game itself is frozen (waiting for a player).

- **Can draw:** boxes, text in any size/weight/colour, rounded corners, borders, rows and columns (flex layout),
  pictures (from a texture we make), buttons, sliders, radio choices, **text boxes** (`recompui_create_textinput`,
  `recompui_get_input_text`, `recompui_set_input_text`), password boxes. Contexts can take over keyboard, mouse and
  controller input while shown (`recompui_set_context_captures_input/_mouse`), and elements can be chained for
  controller navigation (`recompui_set_nav`).
- **Clipboard:** the text box uses RmlUi's SDL system interface, which normally pastes with Ctrl+V from Windows'
  clipboard (to confirm in step 1). For a Paste/Copy *button*, the netplay DLL can read and write the Windows
  clipboard itself (`GetClipboardData` / `SetClipboardData`) and hand the text to the mod.

### The catch: buttons can be drawn, but a mod never hears that they were clicked

A click on a recompui button is queued, and the game is supposed to deliver the queue to mods once a frame by
calling `recomp_run_ui_callbacks`. **Mario Party 3: Recompiled never calls it** (v0.2.59: declared in
`patches/ui_funcs.h`, called nowhere; other recomps such as Zelda's call it from their game loop), and it is not in the list of
functions a mod may call. So in this game:

- mouse clicks on mod buttons do nothing;
- what a mod *can* do is **read things itself every frame**: the text in a text box, the value of a radio choice
  or slider, and the controller and keyboard (the netplay mod already sees every controller read). So menus can be
  driven by **controller and keyboard**: D-pad/arrows move a highlight we draw, A/Enter chooses, B/Esc goes back.
  That is how the game's own menus work anyway.
- The fix is one line in the recomp (call `recomp_run_ui_callbacks` once a frame, as other recomps do). We can
  ask its authors in an issue on their GitHub (needs your OK: it's a public post). Until they do, mouse clicks
  won't work in in-game menus. Shipping our own changed game .exe is what you asked to avoid, so I left that out.

### The game's own launcher: no entry for mods

The menu before the game starts (Load ROM, Start Game, Settings, Mods) is the recomp's own C++ code; nothing in the
mod functions adds an entry to it. Mods can only have **settings in the Mods tab** (`recomp_get_config_*`: on/off,
numbers, lists, text), which could hold a player name but is clumsy to reach. So the "Play Online" door stays **our
launcher**, `Mario Party 3 Online.exe`: a separate program, not a changed game .exe. It can put a shortcut on the
desktop called "Mario Party 3 Online" on first run.

### The game's own message windows (Mario Party 3 style)

A mod can call the game's own functions to open its speech-bubble windows with Yes/No choices, which would look
fully native. But they only move while the game runs its frames: while the match waits for a player the game is
frozen, so a "Keep waiting / End match" box drawn that way could not respond. They also can't take typed text.
recompui (above) works in both cases, so it's the tool for every netplay screen; it looks like the game's settings
menus, not like the board's speech bubbles.

### A native window from mp3_netplay.dll

What the invite window is today: a normal Windows window floating over the game. Mouse, keyboard, clipboard and
text boxes all work, and it can be drawn friendlier (big font, the game's colours, no Windows-looking controls). It
does look separate from the game, and players with the game in full screen won't see it.

### The plan I recommend: launcher for the door, the game window for the room

- **Launcher** (Windows window, mouse works): first time "Your name"; **Host a game** / **Join a game**; Join =
  code box + Paste + Join. It also shows the host's room code with a Copy button while the game is open.
- **Inside the game window** (recompui, controller + keyboard): the room itself (player list, ping, mods, Ready,
  controller check, Start, kick), the mod download question, the in-match "waiting" and "leave" boxes, and the
  errors. Mouse clicks there start working if the recomp adds the one-line fix.
- The host no longer picks 2/3/4: the match is everyone in the room when the host presses Start.

## 3. Connecting without port forwarding (no server budget)

What the brief compared, and where we stand:

| | (a) Code holds the host's address; UPnP/NAT-PMP + STUN; no server | (b) Free rendezvous + hole punching | (c) Relay |
|---|---|---|---|
| Built? | Yes (Phase 4 long codes; Phase 5 UPnP) | **Yes, this is what the short code does** (Phase 5: ntfy.sh mailbox, encrypted) | No |
| Works when | the host's router allows UPnP (often on by default, **off on yours**), host not behind carrier-grade NAT | both routers keep the same outside port per game ("most home routers") | always (everything goes through a server) |
| Fails when | UPnP off; carrier-grade NAT (phone internet, some fibre, many UK/EU ISPs' newer plans); two routers in a row | both sides behind "strict"/symmetric NAT: phone hotspots, some carrier-grade NAT, work/school networks | the server is down or over its limits |
| Rough failure rate (from public numbers for games and WebRTC, not measured by us) | UPnP route alone: ~30-50% of hosts can't use it; we then fall back to (b) | ~5-10% of player pairs can't punch | ~0% |
| What the player sees today | nothing (falls back to (b) by itself) | "Can't reach the host" after ~20 s (to reword: section 5) | - |
| Server / cost | none | ntfy.sh, free, run by its author; or our own Cloudflare Worker (free tier: 100,000 requests a day, needs your Cloudflare account) | someone runs it. Bandwidth is tiny (inputs only: ~10 KB/s per 4-player match) but needs an always-on machine: e.g. an "always free" cloud VM (Oracle) or Cloudflare's TURN service (free allowance, account needed). A Cloudflare Worker can't relay UDP directly (only over WebSocket, adding delay). |

How the references do it: **recomp-net** uses its own lobby server (community-run `netplay.retcomm.net`) for
rooms, ICE hole punching, and its own UDP relay as the fallback. **gopher64** uses WebRTC through its author's
server (`wss://netplay.gopher64.com`), which also hands out the STUN/TURN servers. Both rely on a server someone
pays for; ours relies on a free public mailbox plus direct connections, and has no relay.

**Recommendation:** keep (a)+(b) as built, reword the failure messages, and add a relay only if real friends hit
the 5-10% case. When they do, the cheapest relay is a tiny UDP forwarder on a free cloud VM that only carries
packets for rooms that know their secret, with a per-room bandwidth cap.

**IP address concerns (for the later security prompt):**
- With direct connections, every player's PC sees the host's internet address, and the host sees each player's.
  Only people who have the room code get that far; anyone the host gives the code to (or who sees it on a stream)
  can join and learn the host's address. Kick (step 1) limits the damage; a relay would hide addresses.
- ntfy.sh sees every player's address, like any website; the notes themselves are encrypted.
- The logs players send us hold internet addresses (pings, punching). Fine to send to us, not to post publicly.
- The codes are 80 random bits: not guessable. A shorter, read-aloud code (e.g. 8 letters) would be guessable by
  someone trying many, so the mailbox would need more protection first.
- The UPnP forward is open only while hosting and is removed afterwards.

## 4. The screens (sketches)

Text sketches; in step 1 I'll send real screenshots of the built ones. Colours follow the game's settings menus
(dark panels, white text, a yellow highlight on the selected item).

**S1. Launcher, first time** (Windows window)
```
 +------------------------------------------------------+
 |  MARIO PARTY 3 ONLINE                                |
 |                                                      |
 |  Your name:  [ Griff____________ ]                   |
 |              (the others see this in the room)       |
 |                                                      |
 |      [   Host a game   ]     [   Join a game   ]     |
 |                                                      |
 |  Game settings   Open logs folder         v0.4.0     |
 +------------------------------------------------------+
```

**S2. Launcher, Join**
```
 +------------------------------------------------------+
 |  Join a game                                         |
 |                                                      |
 |  Room code from your host:                           |
 |  [ R5ACH-R87RX-3EC1Z-YRYB0 ]  [ Paste ]              |
 |                                                      |
 |                 [  Join  ]     [ Back ]              |
 +------------------------------------------------------+
```

**S3. In the game window, the host's room** (recompui, controller or keyboard)
```
 +----------------------------------------------------------------+
 |  YOUR ROOM                                                     |
 |  Room code:   R5ACH - R87RX - 3EC1Z - YRYB0                    |
 |  (copy it in the launcher window, or press C here)             |
 |                                                                |
 |   #  Name        Ping    Mods        Controller   Ready        |
 |   1  Griff        -      host        OK (A)       READY        |
 |   2  Sam         38 ms   match       OK (A)       READY        |
 |   3  Alex        61 ms   getting...  press A      -            |
 |   4  (free)                                                    |
 |                                                                |
 |   > START (3 players)        Kick player        Close room     |
 |     Start turns on when everyone is ready.                     |
 +----------------------------------------------------------------+
```
Up/Down picks a row or button, A chooses, on a player row the host can choose Kick (asked "Kick Alex? Yes/No").

**S4. A player's room** (the same list, read-only)
```
 |   #  Name        Ping    Mods        Controller   Ready        |
 |   1  Griff (host)38 ms   -           -            READY        |
 |   2  Sam (you)    -      match       OK (A)       READY        |
 |                                                                |
 |   > I'M READY (press A)                     Leave room          |
 |     Waiting for Griff to start.                                 |
```

**S5. Mods differ** (inside the room, instead of the Windows message box)
```
 +---------------------------------------------------------+
 |  Griff plays with mods you don't have:                  |
 |     Costume Swap 0.22.0     (has a program part: .dll)  |
 |     Unlock Everything 1.1.0                             |
 |  Get them from Griff? Your own mods are kept as a       |
 |  backup and come back after.                            |
 |                                                         |
 |   > Yes, get them          No, leave the room           |
 +---------------------------------------------------------+
   then: "Got them. The game restarts by itself and comes back to Griff's room..."
```

**S6. During a match: a player stops answering** (replaces the line in the corner note after ~3 s)
```
 +----------------------------------------------+
 |  Waiting for Alex...  (12 s)                 |
 |                                              |
 |   > Keep waiting          End match          |
 +----------------------------------------------+
```

**S7. Leave online match**: a key, **F8** (not used by the game or the recomp's menus; checked in step 3), opens:
```
 +----------------------------------------------+
 |  Leave the online match?                     |
 |  The others can't go on without you.         |
 |   > Keep playing          Leave              |
 +----------------------------------------------+
```
(The game's own pause menu can't take a new entry without changing game code, and pausing is part of the shared
game, so a key is the cleaner choice.)

**S8. Errors: one sentence + what to do** (details only in the log)
- "Couldn't find that room. Check the code with your host."
- "That room is full."
- "That room has closed. Ask your host for a new code."
- "Can't reach the host. Ask the host to check their internet, then try again."
- "Your friend's game is a different version. Both of you need to update Mario Party 3 Online."
- "Your settings differ from the host's: Board Movement (yours: Fast, host: Original). Change it in Game settings."
- "Alex left the match." / "The host ended the match." / "You were removed from the room."

**S9. Controller check**: the Controller column says "press A" until that player's controller sends A, then "OK".

## 5. Your choices

1. **Where the room lives.** Recommended: **launcher for the door (name, Host/Join, code), the room inside the
   game window** (section 2's plan). Alternatives: everything inside the game window (players type the code in the
   game); or everything in a Windows window over the game (mouse works everywhere, but looks separate and hides
   behind a full-screen game).
2. **Mouse in the in-game room.** Recommended: **controller and keyboard now, and I draft an issue asking the
   recomp's authors to call `recomp_run_ui_callbacks` each frame** (you post it, or OK me posting it).
   Alternative: controller and keyboard only, no request.
3. **Connecting.** Recommended: **keep what's built (UPnP + mailbox + direct), clearer failure messages, relay
   later only if needed.** Alternatives: add a relay now (needs a free cloud VM or Cloudflare account from you);
   or move the mailbox to our own Cloudflare Worker (more control, needs your account).
4. **Leave the match.** Recommended: **F8.** Alternative: a button combo on the controller (e.g. L+R+Start held
   2 s), which can clash with minigames.
5. **The look.** Approve or change the sketches above (wording, columns, what the host can do).

## 6. Step 1 finding: the game window does not redraw while the game is held (2026-12-07)

Probe (temporary, reverted): while seat 0 waited 30 s for a player who had dropped, the mod changed a recompui
note's text every second ("PROBE held N s"). Screenshots one per second (`D:/Projects/mp3-crashes/probe-redraw`):
the picture is frozen for the whole wait and the note never appears; it shows only once the game runs again.
So the window is presented only when the game itself draws a new frame: recompui boxes (and the game's own
windows) can't change while the game thread is held, which is how the room wait (`net_handshake` at frame 0) works
today. The approved plan "room inside the game window" therefore needs a change; options went to the user.

## 7. Step 1 built: the room in the launcher (2026-12-07; launcher 0.4.0, netplay mod 0.4.0; user chose "In the launcher")

- **Launcher, start page:** Your name (kept in launcher.ini), Host a game / Join a game, room code + Paste, the big
  button "Open my room" / "Join room". No player count any more.
- **Launcher, room page** (while the online game runs; the game window stays dark until the match): room code +
  Copy + Manual codes (host), the player list drawn as a dark panel (#, name, ping, mods, ready; "(host)", "(you)",
  "(free)"), one sentence on what's happening, and the buttons. Host: Start match (on only when it can start), Remove
  player (click a row first; asks), Close room. Player: I'm ready / Not ready, Leave room. The mods question appears
  in the room (Yes, get them / No, leave the room) instead of a Windows message box.
- **How it works:** the launcher makes a small shared memory block (`native/mp3_netplay/room_shared.h`), names it in
  `MP3NET_ROOM` and passes the name in `MP3NET_NAME`. The game's netplay DLL connects as before and writes the room
  into the block (seqlock); the launcher reads it 10 times a second and writes the buttons back. DLL side:
  `native/mp3_netplay/room.c` + net_handshake. Without `MP3NET_ROOM` (np_test, the .bat package) nothing changes.
- **Rules:** up to 4 come in join order (mailbox); the match is whoever is in the room at Start match. Start needs:
  at least one player, nobody still joining, numbers without a gap (a gap: "ask Player N to leave and join again"),
  every game the same as the host's, everyone connected and Ready. A player silent for 8 s has left (120 s while
  restarting after getting mods; 30 s for a number given out but never used). Removed players can't take a number
  again (the mailbox answers "removed"). The host's room closes by itself after 30 min with nobody in it (never waits
  forever). Players' games close themselves when they leave, are removed, the room closes, or the host stops
  answering for 30 s; the launcher then says why in one sentence.
- **Restart after a mod download is automatic now** (was step 3 in the brief): the player's game closes itself, the
  launcher puts the mods in place and joins the same room again.
- **Wire changes (not compatible with 0.3.0):** NetHead gained `seats` (FRAME/PONG: how many play); HELLO carries
  the name + Ready (RoomHello); PK_ROOM (11, host -> players every 300 ms: the list; first = 1 removed, 2 closed,
  3 lost your place) and PK_BYE (12, a player leaving).
- **Not in step 1:** the controller check (S9) and kick reasons. The game can't read controllers while it waits at
  its first frame; to add later if wanted, through the launcher.
- **Tests:** `tools/np_room_test.py TOOLS EXE [--round 1|2]` (4 launchers on this PC, buttons pressed by window
  messages, screenshots in D:\Projects\mp3-online-test\room-shots); launcher test switches `--name`, `--ready`,
  `--host N` (with --start: Start match once N are in). Test games are muted (`MP3ONLINE_TEST_MUTE=1`) and ignore the
  user's controller (`SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS=0`).

## 8. Step 2 built: room codes, connecting, failure messages (2026-12-07; launcher 0.5.0, netplay mod 0.5.0)

- **Room codes are 12 characters in 3 groups of 4** (e.g. `K7PM-4XQ2-HT9C`), from `23456789ABCDEFGHJKLMNPQRSTUVWXYZ`
  (no 0, O, 1 or I). 56 random bits (the room's secret) + a 4-bit check: about 94% of single typos are refused by the
  launcher at once; the rest find no room. Lower case, spaces and missing dashes are fine. Shared code:
  `native/mp3_netplay/roomcode.h` (DLL + launcher). The old 20-character codes are recognised only to say "another
  version". Long manual codes (Manual codes) are unchanged.
- **Connection method:** as chosen in step 0: the room code -> the ntfy mailbox -> UPnP forward if the router allows
  it, else hole punching; manual codes as the fallback. No relay.
- **Notes carry a format version** (2 now; the host's note ends with its netplay version), so another version is
  named instead of a silent wait. A host that closes its room (or whose room closes after 30 min) posts a CLOSED
  note (waits up to 3 s for it before the game closes).
- **A player gives up in about 25 s, not 3 min**, with one sentence in the launcher (details stay in the log):

| What happened | When | What the player sees |
|---|---|---|
| Code with a typo | at once (launcher) | That room code has a typo: check it with your host (codes never have 0, O, 1 or I). |
| Old 20-character code | at once | That code is from an older version of Mario Party 3 Online. Your host needs the same version as you (0.5.0): ask them to update. |
| Not a code / empty | at once | That isn't a room code. Paste the whole code your host sent, like K7PM-4XQ2-HT9C. / Paste the room code from your host first ... |
| No such room | 25 s | Couldn't find that room. Check the code with your host, and that their room is still open. |
| Room closed | ~5 s | That room has closed. Ask your host for a new code. |
| Host's game gone without closing | 25 s | The host's room isn't answering: it may have closed. Ask your host for a new code. |
| Room service (ntfy.sh) unreachable | 15 s | Can't reach the room service (ntfy.sh). Check your internet and try again. If your internet works, ask your host for a manual code ... |
| Found the room, no connection | 25 s after getting a number | Found the room, but your network and the host's can't connect to each other. Try again; if it keeps failing, one of you try another internet connection (not a phone hotspot or school or work Wi-Fi), or ask the host to turn on UPnP in their router. |
| Different version | ~5 s | The host has a different version of Mario Party 3 Online (X; yours is Y). Both of you need the same version: update the older one. |
| Room full | ~5 s | That room is full (4 players). Ask your host whether someone can leave. |
| Game crashed before the match | when it closes | The game closed unexpectedly before the match started. Try again; if it keeps happening, send us the logs ... |

  The host's room adds, for a minute: "Someone found your room but couldn't connect ..." / "Someone with another
  version ... tried to join"; and "Friends can't join right now: this PC can't reach the room service" while the
  mailbox is down and nobody is in.
- **Test switches** (np_room_test only): `MP3NET_TEST_VIA=ip:port` (player reaches the host only through that address:
  the chaos relay), `MP3NET_TEST_DEAF=1` (nothing to or from the host), `MP3NET_TEST_NOTE_VER=n` (host).
- **Tests:** `tools/np_room_test.py ... --round 3` (every failure above, launcher screenshots `fail-*.png`),
  `--round 4` (match through the chaos relay, bad_wifi + a 3 s cut), `--round 5` (the "hell" profile).
- **Chaos results (2026-12-07):** round 4 bad_wifi + 3 s cut: 896 frames, 0 differences. Round 5 "hell" (27% loss,
  ping ~600 ms, delay 20 frames) first FAILED at frame ~950 (board opening, overlay 0x53): the only real difference was
  the rumble state D_800BDA00_main, which the game counts down at every screen refresh (real time), not per game frame;
  only the rumble code reads it, so it went in the noise list. After that: 1793 frames, 0 differences. (The earlier
  hell pass on game v0.2.18 never had a long wait during a rumble.)

## 9. Step 3 built: in-match boxes (2026-12-07; launcher and netplay 0.5.0)

The game window can't redraw while the game waits for the network, so the boxes are small Win32 windows of the
netplay DLL (`native/mp3_netplay/matchbox.c`), on their own thread, centred over the game window, clickable without
taking the keyboard from the game. Only for the launcher's games (room mode); np_test and the .bat package keep the
old corner note.

| Box | When | Buttons |
|---|---|---|
| "Waiting for Luigi ... 12 s / The match ends by itself at 60 s if nobody answers." | a wait in a match passes 3 s (1-3 s: the small note as before) | **Keep waiting** (another minute each time) / **End match** |
| "Leave the online match? The others can't go on without you." | F8 while the game window is in front | **Keep playing** / **Leave** |
| "Luigi left the match." / "The host ended the match." / "You ended the match: Luigi wasn't answering." / "Luigi stopped answering, so the match ended." / "The host stopped answering, so the match ended." | the match ends | **Close the game** / **Keep playing offline** |

- **Leaving tells the others at once:** a player sends PK_BYE to the host; the host ends the match for everyone
  (frame packets' `ended`; 11 = the host ended it). Before, the others waited a minute.
- **The launcher's room page** has **Leave match** during the match (asks first), and its hint says F8. When the game
  closes from a box, the launcher shows the reason; "Keep playing offline" puts "You're playing offline now" there.
- F8 is not used by the recomp (searched its source and RecompFrontend).
- **Test:** `np_room_test.py --round 6`: a player leaves (host told at once, closes from its box); the connection is
  cut 40 s (both waiting boxes with names; host End match, player Keep waiting); the host leaves (player told,
  keeps playing offline). All pass. Box screenshots: room-shots\match-*.png. Test switches MP3NET_TEST_WAIT /
  MP3NET_TEST_ENDED (press that button 2 s after the box shows). F8 itself can't be pressed by the test (the game
  window would need focus): your test.

## 10. Step 4 built: packaging (2026-12-07)

- `python -I tools/np_package.py --online [ZIP]` makes the players' zip (default
  `D:\Projects\mp3-online-test\Mario Party 3 Online <version>.zip`, 0.1 MB): one folder "Mario Party 3 Online" with
  the launcher (the netplay mod and noise list are packed inside it), **How to play online.txt** (5 steps) and
  **More help.txt** (what each failure means, manual codes, logs, privacy). The notes live in
  `native/mp3_online/player/`. The tool refuses a zip with any game file (.z64/.n64/.v64/.dll/.nrm) in it.
  `tools/np_launcher_pack.py` now just calls it. The old two-PC .bat package (`np_package.py [OUT] [--zip]`) is
  unchanged.
- No ROM and no game files: the launcher copies each player's own game and downloads the tested game program.
- Rehearsed from scratch: the zip unzipped into an empty folder, then `np_room_test.py` rounds 1 and 6 with that
  exe: both pass, 0 differences.
- The public README (publish/mario-party-3-online/README.md) has the same steps now. Not published (user's go).

## Later: Lobby v2 (docs/netplay-lobby-v2.md)

The room and match UI grew in the Lobby v2 milestone: chat, kick reasons and room info (group 1, section 9); the game
check table (group 2, section 10); the buffer setting, live buffer changes and the in-match overlay with the F6 box
(group 3, section 11, 0.8.0); the Save setting, Keep a replay and the Replays button (group 4, section 12, 0.9.0);
the Ports button and panel, the Ports column and watchers, up to 8 PCs (group 5, section 13, 0.10.0); the
Mode setting, Take control (F7) and the host's Control list (group 6, section 14, 0.11.0).
Read those sections for the current screens.
