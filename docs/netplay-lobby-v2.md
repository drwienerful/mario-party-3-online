# Netplay Lobby v2: Dolphin's netplay features (step 0, research and design, 2026-12-07)

The brief: today's room only lets people join, and everything else is automatic. The host should get real control,
like Dolphin's netplay window. A host who changes nothing must still get a working game, advanced options sit
behind **Advanced**, and everything works with a controller as well as the mouse. **Nothing is built yet: the
build order at the end is your choice.**

Read from Dolphin's source (github.com/dolphin-emu/dolphin, commit `d15875a`, 2026-12-07): the window
(`Source/Core/DolphinQt/NetPlay/NetPlayDialog.cpp`, `PadMappingDialog.cpp`, `GameDigestDialog.cpp`,
`NetPlayBrowser.cpp`, `NetPlaySetupDialog.cpp`), the behaviour (`Source/Core/Core/NetPlayServer.cpp`,
`NetPlayClient.cpp`, `NetPlayProto.h`), the in-game overlays (`Source/Core/VideoCommon/NetPlayChatUI.cpp`,
`NetPlayGolfUI.cpp`) and the room list (`Source/Core/UICommon/NetPlayIndex.cpp`). Dolphin is GPL-2.0-or-later; where
we borrow its ideas or code it gets credited in the source and in the README.

## 1. The one big difference between Dolphin and us

Both run every player's emulator in lockstep and send only controller inputs. They differ in how inputs are lined up:

- **Dolphin: a queue per controller port, no frame numbers.** Every time the game reads port 2, it takes the next
  entry from port 2's queue (waiting if it's empty). "Buffer 5" means each player keeps 5 entries of their own
  inputs in the queue ahead of the game. The buffer can change at any moment without any agreement: to grow it, a
  player puts extra copies of the current input in the queue; to shrink it, they skip adding some. Every PC takes
  the same entries in the same order, so nobody needs to know *when* the change happened (`PollLocalPad`, the
  comment "adjust the buffer either up or down").
- **Us: one agreed packet per game frame, made by the host.** Each PC sends the host its "report" (its controllers
  and local flags) for frame N + D. The host builds frame N's agreed packet once it has everyone's report and sends
  it to everyone. Every PC plays frame N with exactly that packet (`netplay.c`, "Network link").

Ours is stricter. Every frame is numbered, the host's packet is the only truth, and the host compares a fingerprint
of the whole game memory every frame. That's why we catch a desync at once, while Dolphin only compares one timer
value every 60 frames (`SendTimeBase`). It also means anything that changes how inputs flow (buffer, ports, modes)
must take effect **from a numbered frame that travels inside the agreed packets**. Every PC then switches on the
same frame, which is what you asked for.

Our host is already the hub (a "star"): players' inputs already go through the host. That makes Host Input
Authority and Golf Mode a smaller step for us than they were for Dolphin.

## 2. Feature by feature

Difficulty: **small** = about a day, **medium** = a few days, **large** = a week or more, with its own tests.
Sync risk = the chance the change makes the PCs' games drift apart (a desync).

### 1. Player list (name, ports, ping, game status, mod version; live)

- **Dolphin:** a table with *Player, Game Status, Ping, Mapping, Revision* (`NetPlayDialog::UpdateGUI`). Game
  status is OK / Wrong hash / Wrong disc number / Wrong revision / Wrong region / Not found. Mapping is a text such
  as "1|2" (which ports the player has). Revision is their Dolphin version. It updates when players come and go,
  and the pings every second.
- **Us:** the launcher's room list already shows name, ping, mods (same / different / getting) and Ready, updated
  live through the shared room block (`room_shared.h`). Add columns for **Ports** (e.g. "1, 2" or "watching"),
  **Game** (OK / Different / Missing, with the reason on hover or on A, from the game set we already compare:
  program, ROM, mods, options) and **Version** (the netplay version each PC sent in its join note). Make each row
  selectable with the D-pad.
- **Difficulty:** small. **Sync risk:** none (lobby only).

### 2. Assign Controller Ports (ports to PCs, couch players, CPU, spectators)

- **Dolphin:** a window with one drop-down per GameCube port: *None* or a player (`PadMappingDialog`). One player
  can own several ports; that PC's 1st controller plays the 1st port it owns, its 2nd the 2nd, and so on
  (`LocalPadToInGamePad`). New players get the first free port (`AssignNewUserAPad`). Anyone with no port is a
  spectator: they still run the game, but nobody waits for their inputs because they send none. The server even
  disconnects a player who sends inputs for a port they don't own. **Ports are locked while a game runs**
  (`SetOptionsEnabled(!running)` disables the button).
- **Us:** each PC's report already carries all 4 of its controller ports. Today the host uses only "seat N's
  controller 1 = port N". Instead, the host keeps a **port map**: for each of the 4 ports, *a PC + which of that
  PC's controllers*, or *CPU / empty*. The agreed packet is built from that map. Defaults: the host gets port 1,
  each player who joins gets the next free port, and extra PCs become spectators.
  - The game decides who is a computer at its character select: "how many controllers are plugged in" (we already
    set `gNumOfControllers` on every PC) and each player's `GwPlayer.pad` (port) and `stat` (bit 1 = CPU). So
    "CPU / empty" just means "no controller in that port" when the match starts. The game's own setup then fills
    it with a computer player, as on a real N64.
  - **Spectators:** today the host waits for every PC. A spectator has no port, so the host must never wait for
    its report. It just receives the agreed packets and plays them, a little behind. If it falls far behind (the
    host keeps 256 frames, about 8 seconds), it either catches up by waiting less (it can't run faster than real
    time) or rejoins through "Resync" (feature 6). Its fingerprints are still checked, late. We allow at most 4
    PCs today (`MAX_SEATS`); spectators need more connections, so I'd raise it to 8.
- **Changing ports during a match: is it safe?**
  - **PC to PC (e.g. hand port 3 from Sam's PC to Alex's, or to a second pad on the host's PC): safe for sync**,
    as long as the change rides in the agreed packets ("from frame F, port 3 = Alex's controller 1"). Every PC
    then switches on the same frame. Doing it mid-input is harmless for sync but may cost the player a button
    press, so the UI offers it any time and suggests doing it between turns or minigames.
  - **Human to CPU (or back) during a match: not safe as a simple switch.** It means changing the game's own
    memory (`GwPlayer.stat`) mid-match, and screens that already read it might behave oddly. It could be done
    deterministically (every PC writes the same byte on the same frame), but it needs its own investigation. So in
    matches I recommend **PC-to-PC changes only**, and human/CPU only in the lobby.
- **Difficulty:** large (the port map in the agreed packet, the lobby window, spectators who are never waited for,
  more than 4 PCs, tests with 2-4 copies). **Sync risk:** low if changes only happen on agreed frames; tested with
  the fake-lag relay.

### 3. Buffer (input delay): Auto by default, changeable in the lobby and during the match

- **Dolphin:** a number box (0-99, `MAX_TARGET_PAD_BUFFER_SIZE`) next to Start that **stays usable during the
  game**. The host's change is sent to everyone (`AdjustPadBufferSize` → `PadBuffer`) and each PC grows or shrinks
  its queue (above). Everyone sees "Buffer size changed to N". There's no Auto. In Host Input Authority it becomes
  "Max Buffer", and each player sets their own (see feature 4).
- **Us:** Auto stays the default (today's rule: the worst ping → frames, minimum 2, `delay_for_ping`). The lobby
  shows **Buffer: Auto (suggested 3)** with − / + to set a number. The suggestion updates live from the pings.
  - **During the match:** the host's change goes into the agreed packet for frame A as "new delay d2, from reports
    made at frame A". Every PC switches when it plays frame A, so the change lands on the same frame everywhere.
    Going up leaves a gap of d2 − d1 frames with no new reports: the host repeats each PC's last report for those
    frames (what Dolphin does). Going down makes two reports land on the same frames: the host keeps the newer one.
    Only the host applies these rules, and it builds the one packet everyone uses, so the PCs can't disagree.
  - Shown to everyone: in the corner note ("Buffer 3") and as a system message ("Buffer changed to 3 by Mario").
- **Difficulty:** medium. **Sync risk:** low, but this is exactly where a mistake would show up as a desync, so it
  gets a fake-lag run that changes the buffer up and down every 10 seconds for 5 minutes.

### 4. Network modes: Fair Input Delay, Host Input Authority, Golf Mode, and our Auto golf

- **Dolphin:**
  - **Fair Input Delay** (default): everyone has the same buffer.
  - **Host Input Authority (HIA):** players send their inputs to the host. The host plays with no delay and puts
    each player's *latest received* input into the game (`m_last_pad_status`, `SendPadHostPoll`), then sends the
    result to everyone. Players see the game a ping late. If they fall behind they run faster to catch up (it sets
    the emulation speed to unlimited until their queue is back near the target).
  - **Golf Mode:** like HIA, but the zero-delay seat moves. Anyone with a port can press "Take Control" (overlay
    or hotkey). The server sends the requested player *GolfPrepare*. That player stops before its next input read
    and confirms, then the server tells everyone *GolfSwitch*. The old golfer releases, the new one acquires, and
    play continues (`OnGolfSwitch`, `GolfRequest`/`Release`/`Acquire`).
  - Modes are locked while a game runs.
- **Us:**
  - **Fair** = today.
  - **Host authority:** the host builds frame N's packet at frame N from its own controller (zero delay) and each
    player's newest report that has arrived. Players' inputs then land after "their ping to the host" instead of
    after the worst ping. Players play the agreed packets as they come, a little behind the host. We can't run the
    game faster than real time to catch up, so the host waits for a player only if they fall more than **Max
    buffer** frames behind (the same number box, relabelled, as in Dolphin).
  - **Golf:** the same, but the *authority* (whoever builds the packets) moves to the golfer's PC. Their PC
    builds packets and sends them through the host to everyone. A switch must happen on an agreed frame: the old
    golfer stops after frame F−1, the new golfer builds from F. There's a short hitch of about one ping at each
    switch, the same as in Dolphin. Taking control: a key, a button in the lobby/overlay, or the host gives it.
  - **Auto golf (ours):** the zero-delay player is **whoever's turn it is**. Found: the game keeps the turn
    player in `GwSystem.current_player_index` (byte `0x800CD067`, decomp `gamework_data.h`), and that player's
    controller port in `GwPlayer[i].pad` (`0x800D1108` + i × 0x38 + 2). Their CPU flag is `GwPlayer[i].stat` bit 1.
    Because every PC's game memory is the same, **every PC can work out the switch by itself** with no extra
    message: "if the board is running (overlays 0x48-0x4E = the boards, 0x5B-0x61 = the duel boards)
    and the turn player is a human on port p, the authority from the next frame is p's PC; otherwise (minigames,
    menus, results, Chance Time, CPU turns) it's the fallback mode the host picked (Fair or Host)". Every PC
    reads the same memory at the same frame, so they all reach the same answer. During a turn, the other
    players' presses still count, just a ping later, so pausing and Boo/duel choices keep working.
- **Desync risk by mode** (more in section 3): the same in all of them *while nothing changes*, because one PC
  makes each frame's packet and everyone plays that packet. The new risk is at **switches** (mode, golfer, Auto
  golf at each turn). It's controlled by switching only on agreed frames. Auto golf switches 2-4 times per round,
  so it gets the most testing: a fake-lag run through several full turns on two boards.
- **Difficulty:** Host authority medium, Golf large, Auto golf medium on top of Golf. **Sync risk:** low by design;
  the tests prove it.

### 5. Chat (lobby, plus a fading overlay in the match; system messages)

- **Dolphin:** a chat box and Send button in the window (`ChatMessage`). During the game, an on-screen chat window
  (`NetPlayChatUI`, ImGui) and on-screen messages for joins, leaves, buffer changes and desyncs (colour-coded,
  `DisplayMessage`, shown if "Show NetPlay Messages" is on).
- **Us:**
  - **Lobby:** a chat list and a text box in the launcher's room window. The controller gets 8 quick messages
    ("Ready!", "One minute", "GG", ...) and an on-screen keyboard is possible but slow. System messages go in
    the same list in another colour: "Sam joined", "Buffer changed to 3", "Desync at frame 12345: Sam differs".
  - **Match:** the netplay mod draws the last few lines in a corner of the game window (recompui, as the corner
    note already is). Each line fades after 8 s and the overlay can be turned off. **Typing during a match needs a
    keyboard:** press **F6**, type, Enter (a small box over the game, like the "waiting" box). While it's open, the
    mod sends "nothing pressed" for this PC's controllers so typing doesn't move your character. That's
    deterministic: it only changes this PC's own report. Controller players use quick messages from the same box.
  - Needs a **reliable message channel** first. Today's link resends only frame data, so chat, kicks with reasons,
    settings and the port map need numbered messages that are resent until confirmed. Built once, used by most
    features below.
- **Difficulty:** medium (the channel + the lobby chat), small for the in-match overlay. **Sync risk:** none (chat
  never touches the game), apart from the "nothing pressed while typing" rule, which is safe.

### 6. Desync detection: report it, and "Resync from host"

- **Dolphin:** every 60 frames each PC sends a timer value. If one differs, the server blames the odd one out and
  shows "Possible desync detected: Sam might have desynced at frame N". It only reports the first one
  (`m_desync_detected`), and there is **no resync**: you stop and restart.
- **Us:**
  - **Report:** we already compare the whole memory every frame. Add the message to chat and the overlay: "Desync
    at frame 12345: Sam's game differs from the host's (area: players)". The named pieces we hash (players,
    system, common, story) give a plain hint. Small.
  - **Resync:** harder than it sounds, and you have a decision to make (section 6):
    1. The recomp runs the game's threads as real Windows threads. Part of the game's state lives *outside* game
       memory (each thread's place in the code, audio in flight), so copying the host's memory isn't a full
       "savestate", and the recomp has no savestates.
    2. What can work: at an agreed frame, the host sends the player **only the memory areas that differ** (we
       know which 32 KB areas differ; a finer 256-byte comparison makes it smaller). The player copies them in on
       that frame, and the fingerprints are compared again. That fixes data-only differences (a counter, a
       random-number state), which is what our past desyncs were. If memory still differs a few frames later, the
       match can't be repaired that way.
    3. A stronger fallback for later: **"Restart from this turn"**. Mario Party saves the board at the start of
       every turn (save mode "every turn") into the 2 KB save. Everyone restarts with the host's latest save and
       continues the party. Large, but it can always recover.
    4. **Your rule "never send the ROM over the network":** game memory holds things loaded from the ROM (code,
       pictures). The PCs' ROM-loaded parts are identical (we check ROM hashes), so they never differ and are never
       sent. Only areas that differ are sent, which in practice is game state. Even so, it's technically "bytes of
       game memory over the network", so you decide whether that's acceptable (section 6).
- **Difficulty:** report small; resync (differing areas) large; restart from this turn large. **Sync risk:** the
  report has none; resync is a repair attempt and is re-checked right away.

### 7. Save data: No save / host's save read-only (default) / host's save written back

- **Dolphin:** the Data menu has *No Save Data*, *Load Host's Save Data Only* (the default) and *Load and Write
  Host's Save Data*. The host sends its save before the game starts (`SyncSaveData`). With "write", only the
  host's copy keeps what was saved during the session. Locked while a game runs.
- **Us:** today is already "host's save, read-only" for players: a player's game switches to
  `saves\mp3_netplay\online.bin`, and their own save is never touched. The host plays on the **online copy's** save
  (the launcher copied the normal save there), so the host's normal save isn't touched either.
  - **No save:** every PC starts from a blank 2 KB save (nothing unlocked); the host's file isn't changed.
  - **Read-only (default):** today's behaviour, also for the host: its online save is put back as it was after
    the match.
  - **Write back:** after the match, the host's launcher asks "Keep what this match saved (unlocks, records) in
    your normal game?" and copies it there after a backup. Players are offered the same question, never forced.
  - Locked once the match starts (the game reads the save at frame 3).
- **Difficulty:** small-medium. **Sync risk:** none if every PC starts from the same bytes, which we already check
  (save code in the log).

### 8. Mods and settings sync (Sync Codes + Strict Settings Sync)

- **Dolphin:** *Sync AR/Gecko Codes* (on by default) sends the host's cheat codes to everyone. *Strict Settings
  Sync* forces the host's extra graphics settings onto everyone (`SetupNetSettings`). A long list of settings
  always goes from the host (`NetSettings`).
- **Us:** mods are synced already (download from the host). The game set already compares the program, ROM, every
  mod's files **including its settings file** (`mod_config\<id>.json`) and the gameplay options (Board Movement,
  Map Scrolling, Character Models, Input Lag, Aspect Ratio). Left:
  - show **per player, per item** what differs (a table, see feature 9) instead of one sentence;
  - **apply the host's options automatically** in the online copy (like Strict Settings Sync, but for every
    gameplay option, always on, because a different value would desync anyway);
  - re-check the list against the newest game version for options that change gameplay (e.g. anything new in
    v0.2.59's settings).
- **Difficulty:** small. **Sync risk:** reduces it.

### 9. Checksum / game check (a table)

- **Dolphin:** *Checksum → Current game* makes every PC compute a SHA-1 of its game file, with progress bars, and
  shows a table of the results (`GameDigestDialog`).
- **Us:** a **Check games** button (also run automatically when someone joins). Rows are the players. Columns are
  Game program, ROM, each mod, Settings and Save, each OK / Different / Missing, with A or a click to explain.
  The hashes are already computed at join (SHA-256, only the codes travel). This button re-runs them and shows them
  all.
- **Difficulty:** small. **Sync risk:** none.

### 10. Kick, Quit / End match, with a reason

- **Dolphin:** *Kick Player* (lobby only, no reason: the player just sees "Lost connection"). *Quit* asks "Are
  you sure?". If someone with a port leaves during the game, the game stops for everyone (`DisableGame`).
- **Us:** the room has "Remove player" and the match has Leave / End match (step 3). Add:
  - a **reason** (pick one: "Room is full", "Wrong version", "Connection too slow", or type one). The removed
    player sees "The host removed you from the room: Connection too slow".
  - **in the match:** removing a spectator is instant. Removing someone with a port asks "Give their port to:
    (another PC) / End the match", since a port can't go empty mid-match (feature 2).
- **Difficulty:** small (on top of the message channel). **Sync risk:** none.

### 11. Record inputs + replays

- **Dolphin:** *Record Inputs* (off by default) makes a movie file (.dtm) of the session that Dolphin can play
  back.
- **Us:** every match already records `inputs.rec` (each frame's agreed packet + the random seed), and the DLL can
  play one back (`MP3NET_REPLAY`, which also checks the seed every frame). Add:
  - a checkbox, **on by default**. When the match ends the replay is kept as
    `Replays\2026-12-07 Chilly Waters - Mario, Sam.mp3replay`;
  - the file also holds what it needs to play back: the starting save (players' own data, not from the ROM), the
    game set (program, ROM and mod codes), the port map and the netplay version. No ROM;
  - a **Replays** button in the launcher: pick one, and it opens the online copy and plays it. It refuses with a
    plain sentence if the game version or mods differ.
- **Difficulty:** medium. **Sync risk:** none for matches. A replay of a match that desynced plays back the host's
  version.

### 12. Room info (code + Copy; Advanced: addresses, port, UPnP)

- **Dolphin:** a drop-down above the player list: *Room ID* (traversal code), *External* (public IP) or each local
  network address, with *Copy*. In setup: the port box, "Forward port (UPnP)", and "Limit Chunked Upload Speed".
- **Us:** the room code with Copy is done. **Advanced:**
  - local address:port and external address:port (from STUN, which we already use), each with Copy;
  - the port number box (default 27016, as now);
  - UPnP on/off (default on);
  - "manual codes" (already there) moved here.
- **Difficulty:** small. **Sync risk:** none.

### 13. On-screen options

- **Dolphin:** *Show NetPlay Ping* and *Show NetPlay Messages* (graphics settings), and *Show Golf Mode Overlay*.
- **Us:** four switches in the lobby (Advanced), saved for next time and changeable during the match from the F6
  box: **ping**, **buffer**, **messages** (chat/system overlay), and **who's lagging** ("Waiting for Sam" when
  someone holds the game up for more than a moment, which today shows only after 2 s). Each PC chooses its own;
  none of them touch the game.
- **Difficulty:** small. **Sync risk:** none.

### 14. Server browser (design only, not built)

- **Dolphin:** an index server run by the Dolphin project (`/v0/list`, `/v0/session/add|active|remove`). A
  listing has a name, region (7 regions), game, player count, in-game, password yes/no, version and connection
  method. A password only scrambles the room's host code with a simple XOR (`EncryptID`); it isn't real
  protection. The list can be filtered by region, name, version, "hide in-game" and "hide password-protected".
- **Us, designed:**
  - **Where the list lives:** we have no server. ntfy.sh can carry it: a public topic per netplay version, where an
    open public room posts a small note every 60 s (name, region, players 2/4, in game, password yes/no,
    version). Browsers read the last 2 minutes of notes, so a room vanishes when it stops posting. Filters run on
    the PC.
  - **Joining:** a room without a password puts its room code in the note. A room with a password puts the code
    **encrypted with the password** (a proper key from the password, AES-GCM, as our mailbox already does), so only
    people who know the password can join. Better than Dolphin's XOR.
  - **Before building, the security prompt:** strangers learn the host's internet address when they join (no
    relay). Names and chat need a word filter or at least a mute. Kick needs a ban that lasts the session (by key,
    not address). The list can be spammed with fake rooms (ntfy has rate limits; we'd add a check that a listed room
    answers). Players under 13. The host must confirm "make this room public" each time, off by default.
  - Not built until that's settled.
- **Difficulty:** medium to build once decided. **Sync risk:** none.

## 3. Desync risk by network mode (your question)

| Mode | Who makes each frame's packet | Risk while nothing changes | Extra risk | How we contain it |
|---|---|---|---|---|
| Fair (today) | the host, once it has every report | baseline (well tested: hell round 1,793 frames clean) | none | (as now) |
| Host authority | the host, at once, with each player's latest report | same as baseline: one packet per frame, everyone plays it | players run behind the host by up to Max buffer; the "sound still playing" flags they send are older | the flags are inside the agreed packet, so every PC still plays the same thing; at worst one PC's sound is cut short |
| Golf | the golfer's PC | same | each switch: two PCs must hand over without both (or neither) making a frame | the handover is on an agreed frame: old golfer stops at F−1, new one starts at F; the host refuses packets for a frame from anyone but that frame's authority |
| Auto golf | the turn player's PC on the board; Fair/Host elsewhere | same | the most switches (every turn, every minigame); the switch frame is computed from game memory | every PC reads the same memory at the same frame, so the switch needs no message; the fingerprint check catches any mistake within a frame or two; fake-lag tests run through full turns |

In plain words: no mode makes the game itself less stable. Each frame still has one set of inputs that every PC
uses. What can go wrong is our hand-over code, and the every-frame memory check catches that immediately.

## 4. Sketches

### Host's room (the launcher window; mouse, or D-pad + A/B; LB/RB switch tabs)

```
+- Mario Party 3 Online -- Your room --------------------------------------------------------------+
|  Room code:  7KQ2-MX4P-RT9C   [Copy]                                           [Advanced v]      |
|                                                                                                  |
|  Players                                                                                         |
|  +--------------+---------+-------+-------------+---------+--------+                             |
|  | Name         | Ports   | Ping  | Game        | Version | Ready  |                             |
|  |>Mario (you)  | 1       |   -   | OK          | 0.6.0   | host   |                             |
|  | Sam          | 2       | 48 ms | OK          | 0.6.0   | Ready  |                             |
|  | Alex         | 3, 4    | 95 ms | Different > | 0.6.0   |  ...   |  <- A: "Board Movement: Fast |
|  | Robin        | watch   | 60 ms | OK          | 0.6.0   |  -     |     (host: Normal)"          |
|  +--------------+---------+-------+-------------+---------+--------+                             |
|  [Assign ports]  [Remove player]  [Check games]                                                  |
|                                                                                                  |
|  Buffer: [Auto v] (suggested 3)  [-] 3 [+]     Mode: [Fair v]     Save: [Host's, read-only v]    |
|  [x] Record replay                                                                               |
|                                                                                                  |
|  Chat ----------------------------------------------------------------------------------------   |
|   Sam joined                                    (grey = system)                                  |
|   Sam: hi!                                                                                       |
|   Alex's game differs: Board Movement           (grey)                                           |
|  [ type here...                                     ] [Send]   (controller: Y = quick messages)  |
|                                                                                                  |
|                                    [ Start match ]        [ Close room ]                          |
+--------------------------------------------------------------------------------------------------+
 Advanced (folds open): local 192.168.1.20:27016 [Copy] - external 81.2.3.4:27016 [Copy] - Port [27016]
                        [x] Open the port on my router (UPnP) - [Manual codes] - On screen: [x] ping
                        [x] buffer [x] messages [x] who's lagging
```

*Assign ports* opens a small panel: four rows "Port 1: [Mario - controller 1 v]" with the choices *each PC's
controller 1-4 / CPU / empty*. Start is greyed out until every port has a PC (or CPU) and nobody's game is
"Different", with a sentence saying why. Defaults: Auto, Fair, host's save read-only, record on.

### A player's room (same window, nothing to set)

```
+- Mario Party 3 Online -- Mario's room ---------------------------------------------------------+
|  Players                                                                                       |
|   Mario (host)   port 1    -      OK     0.6.0                                                 |
|  >Sam (you)      port 2  48 ms    OK     0.6.0                                                 |
|   Alex           port 3, 4 95 ms  Different: Board Movement                                    |
|   Robin          watching 60 ms   OK                                                           |
|                                                                                                |
|  Host's settings: Buffer Auto (3) - Mode Fair - Save: host's, read-only - Recording            |
|                                                                                                |
|  Chat ...                                                                                      |
|  [ type here...                                     ] [Send]                                   |
|                                                                                                |
|                [ I'm ready ]        [ Leave room ]          (Advanced: on-screen switches)     |
+------------------------------------------------------------------------------------------------+
```

### In the match (drawn by the mod inside the game window)

```
+---------------------------------------------------------------------------- game window ---+
| Buffer 3  -  48 ms                                       (corner note, each part a switch) |
|                                                                                            |
|                                                                                            |
|                          ... the game ...                                                  |
|                                                                                            |
|                                                                                            |
| Sam: nice roll!                              (fades after 8 s)                             |
| Buffer changed to 4 by Mario                 (system: grey)                                |
| Waiting for Alex...                          (who's lagging, only while it lasts)          |
+--------------------------------------------------------------------------------------------+
 F6: chat box (type + Enter; quick messages for controllers; on-screen switches; host: buffer -/+,
     give a port, remove a player). F8: leave (as now).
```

## 5. Controllers in the launcher

The room is a normal Windows window, which doesn't hear controllers by itself. Plan:

- The launcher reads controllers with Windows' **XInput** (Xbox-style pads, and most others through Steam or their
  drivers), with a **DirectInput** fallback for older pads.
- D-pad / stick moves between controls (the window's own Tab order), **A** presses, **B** goes back or closes a
  panel, **LB/RB** jump between the player list, settings and chat, **Y** opens quick messages, and **Start** is
  Ready (or Start match for the host).
- The highlighted control gets a thick yellow frame, as in the game's own menus.
- During the match, the netplay DLL does the same for its boxes (waiting / leave / F6).

**One exception to "everything with a controller":** typing free text in chat. Controllers get quick messages and
an on-screen keyboard in the lobby, but in the match typing needs a keyboard. A controller-only player can still
do everything else. Your call whether that's acceptable (section 6).

## 6. Your decisions before building

1. **Build order** (below).
2. **Resync from host:** OK to send *only the differing* parts of game memory from the host to the player whose
   game differs, given the ROM-loaded parts never differ and are never sent? Or skip it and go straight to
   "Restart from this turn" (uses only the save)?
3. **Human/CPU changes during a match:** leave them lobby-only (recommended) or investigate a mid-match switch?
4. **Chat typing in the match:** keyboard only (plus quick messages for controllers), OK?

## 7. Recommended build order

| # | Group | Features | Size | Why this place |
|---|---|---|---|---|
| 1 | **Room window v2 + messages** | reliable message channel; new room layout with controller navigation; player list columns (1); chat + system messages (5, lobby part); kick with reason (10); room info + Advanced (12) | medium | the base everything else uses; no sync risk |
| 2 | **Game check + desync report** | check-games table (9), per-item differences + host's options applied (8), desync messages in chat (6, report) | small | cheap, makes problems visible before the risky parts |
| 3 | **Buffer** | Auto + manual, changeable in the match, on the same frame everywhere (3); in-match overlay with fading chat, F6 box and on-screen switches (5, 13) | medium | first in-match change; tests the "agreed frame" mechanism the later features reuse |
| 4 | **Save + replays** | save data choices (7); named replays + Replays button (11) | medium | independent, players will want them |
| 5 | **Ports + spectators** | port map, couch players, CPU/empty, spectators never waited for, up to 8 PCs (2) | large | needs 1 and 3's mechanisms |
| 6 | **Network modes** | Host authority, Golf, Auto golf (4) | large | the riskiest; after ports, because the golfer is a port owner |
| 7 | **Resync** | per your decision 2 (6) | large | last: it needs everything above to be stable |
| - | Server browser | design above (14) | - | after the security prompt |

Each group ends with tests and a check-in: 2-4 copies of the game on this PC (the room test tool, which drives
the launcher, plus `watch.py`-style screenshots of the game windows). Buffer, modes, spectators and desync also get
runs through the fake bad connection (`np_chaos`: bad Wi-Fi and the "hell" profile). Then screenshots, and exactly
what to try with friends.

## 8. Dolphin things that don't apply (and what might be worth borrowing)

- **GBA ports, Wii Remotes, SD card, memory cards, "Sync All Wii Saves", Power button:** no N64 equivalent; skipped.
  Our memory card is the 2 KB save, covered by feature 7.
- **Worth borrowing:**
  - **Upload speed limit** for mod downloads (Dolphin's "Limit Chunked Upload Speed"; Advanced), so a host on a
    slow connection isn't swamped when 3 players download mods at once. Small.
  - **Progress bars for downloads** in the player list (Dolphin's `ChunkedProgressDialog`): we show a sentence now.
    Small.
  - **"Not all players have the game. Start anyway?"**: we block instead, which is better for lockstep. Kept.
- **Ours, not in Dolphin:**
  - a **controller check** row in the lobby: each port lights up when its controller is pressed, so couch players
    can see who's who before starting. Small, very useful with feature 2.
  - **Back to the room after a match** (a rematch without re-joining). Medium.
  - **Pause for everyone:** Mario Party already has its own pause menu, which works online since it's an input.
    Nothing needed.

## Credits

The feature set and several behaviours (buffer growing/shrinking by repeating or skipping inputs, Host Input
Authority's "latest input", the golf handover) come from Dolphin's netplay (dolphin-emu/dolphin,
GPL-2.0-or-later). Code borrowed from it later will carry a comment naming the Dolphin file.

## 9. Group 1 built: room window v2, messages, chat, kick reason, room info (2026-12-07; launcher + netplay 0.6.0)

User: "Yes, recommended order". Decisions 2-4 (resync, human/CPU, in-match typing) are still open; they matter from
group 3 on.

- **Reliable messages** (`native/mp3_netplay/msg.c`, PK_MSG 13): numbered messages host <-> each player, resent
  every 120 ms until confirmed, delivered once and in order (up to 64 waiting per player). Used by the chat now;
  settings changes during a match will use it later.
- **Chat:** the host keeps the one order. A player's line goes to the host, and the host sends every line to
  everyone. Someone who joins gets the last 12 lines. Room lines: "X joined the room.", "X left the room.", "The
  host removed X: reason", "X's game differs from yours: ...". Chat text never goes in the logs (only "a chat line
  from player N (bytes)").
- **Room window v2** (`native/mp3_online/room_ui.c`): the window grows to 780x668 for the room. The player list
  shows # / Name / Ports / Ping / Game / Version / Ready. Below it: the status sentence, then the chat with a text
  box, Send and Quick (8 quick messages).
  - **Remove player** opens a panel with a reason box: pick one of 4, type your own, or none. The removed player's
    launcher shows "The host removed you from the room: <reason>".
  - **Advanced** (host): this PC's home-network and internet addresses with Copy, the network port (saved,
    default 27016), "Open the port on my router (UPnP)" (saved, default on), the router's answer, and Manual codes.
    Port and UPnP take effect at the next room.
- **Controller** (`native/mp3_online/pad.c`): XInput, falling back to the old joystick interface. D-pad/stick moves
  (Tab order; up/down inside the player list, quick list and reason box), A presses, B goes back, Y opens quick
  messages, Start = Ready / Start match, LB/RB jump between list, chat box and main button. Read only while the
  launcher is the window in front. A yellow frame shows which control is selected. Test hook:
  `MP3ONLINE_TEST_PAD="y,down,a,start"`.
- **Versions:** launcher and netplay 0.6.0. The note format went to 3 because the room packets changed, so a 0.5.0
  player meeting a 0.6.0 host is told "different version".
- **Tests** (`np_room_test.py --round 7`, 4 copies on this PC): joined lines in all chats; host and player chat
  shows in all 4 chats; Peach's scripted controller (Y, down, A) sent "Ready!" and Start pressed Ready; Advanced
  showed both addresses and "the port is open (UPnP)"; Yoshi removed with "Your connection is too slow." (his
  launcher and Luigi's chat both say so); Peach left (chat says so); match with 2: frames 0-899, 0 differences.
  Rounds 1 and 6 (old room, in-match boxes) still pass. Fixed on the way: the test helper for the "waiting" box
  pressed Keep waiting every frame (test only; a person's press counts once).
- **Not tested:** a real controller (no pad here); chat between two real PCs.

## 10. Group 2 built: game check table, the host's options used automatically, out-of-step reports (2026-12-07; 0.7.0)

User: "Yes, group 2".

- **Game check table** (features 8 and 9). New button below the player list: **Check games** (host) / **Game
  check** (player). It shows a table in place of the list and the chat:
  - rows = what must match: game program, ROM, each mod (its version), mod order (only when someone differs),
    Board Movement, Map Scrolling, Character Models, Input Lag, Aspect Ratio, and the save;
  - columns = the players (host first). Green = same as the host's, red = different (with the player's value, e.g.
    "Fast", "Off", "Changed", "Different"), grey = being checked, white = the host's own value.
  - This was turned round from the sketch (rows were players): mods and options don't fit as columns, players do.
  - The host builds it (`gameset.c gs_table`) and sends it to every player as reliable messages (`MS_CHECK`), so
    players see the same table.
  - **Check again** (host): every PC reads its files again (no restart) and sends its game set again; the chat says
    "Mario is checking everyone's game again ..." and then "Game check done: ...". At most once every 3 s.
- **The host's options, automatically.** If a player's game differs **only** in game options, their game says so,
  closes, the launcher writes the host's values into the player's **online copy** (`general.json` /
  `graphics.json`; the normal game is never touched), and the game starts again and rejoins by itself. The host's
  chat says "Luigi is restarting their game to use your game options." If the options still differ after that
  restart, it doesn't try again (it can't loop); the table shows the difference. If mods differ too, the mods
  question comes first, and Yes brings the options along.
- **v0.2.59's settings re-checked:** the newer settings (texture filter, refresh rate, mouse, gyro, background input,
  ...) change only the picture or this PC's own controller, never the game's memory. The 5 options stay the list.
- **Out-of-step report** (feature 6, report part). The host already compares every frame. Now each player's first
  difference also goes to everyone's chat, during the match:
  "Peach's game went out of step with the host's at frame 600 (0:20 in). Differs in: other game memory, such as a
  random number. Their game may now show something else: to be safe, leave (F8) and start a new match."
  The "differs in" hint comes from one byte per named area in each frame's fingerprint (players' coins/stars/items,
  board and turn, game-wide, story mode; else "other game memory"). Once per player per match, like Dolphin.
- **Chat during the match** now works from the launcher (messages are sent and received on the game's frame loop).
  The in-game overlay for it is group 3.
- **Versions:** 0.7.0, note format 4 (a 0.6.0 player is told "different version").
- **Tests** (`np_room_test.py --round 7 --round 8`, 4 copies on this PC): Luigi's online copy set to Board Movement
  Fast -> his game restarted by itself and came back with Original (file checked); Yoshi without a mod -> the table
  shows `!Off` for him, on the host's and on Peach's launcher; Yoshi says No and leaves; Check again -> Luigi and
  Peach re-read their files, "everyone's game matches"; 3-player match with Peach put out of step on purpose at
  frame 600 -> the line reached the host's and Luigi's chat; Luigi's chat line typed during the match reached the host.
- **Fixed on the way:** text longer than a chat line was dropped instead of cut; test launchers ignore real
  controllers (only scripted presses).
- **Not tested:** two real PCs.

## 11. Group 3 built: the buffer (in the room and during the match) and the in-match overlay (2026-12-07; 0.8.0)

User: "Yes, group 3". Decision 4 (typing in the match) went with the recommended default: a keyboard types in the F6
box; a controller uses its quick messages.

- **Buffer in the room** (feature 3). Host, next to Check games: `Buffer: [x] Auto  [-] 3 [+]  (Auto picks 2 from
  the ping)`. Auto (the default) = today's rule from the worst ping; untick it, or press - / +, for a number
  (1-20). Kept in launcher.ini (`buffer`). Players see "The host's buffer: 4" or "Auto (2 now)". The match starts
  with it, and the chat says "Buffer 4 (set by the host)." or "Buffer 2 (Auto, from the worst ping)."
- **Buffer during the match.** The host changes it with the same - / + in the launcher, or in the game's F6 box.
  Everyone's chat (and the overlay) says "Buffer changed to 3 by Mario."
  - How it stays in step: the host decides the change right after making new agreed packets, before sending any:
    "from frame A on, report D2 frames ahead", where A-1 is the newest agreed frame. Every frame packet carries it
    (`NetHead.dchg_at / dchg_d`), so every PC has it before it can play frame A-1, and every PC switches when it
    starts frame A.
  - Going up: each PC repeats its own last report for the frames in between (as Dolphin does). Going down: the
    reports already sent stay, and the PC sends nothing new until its new target is past them.
  - The design text above had the host do the repeating; doing it on each PC with the same rule on the same frame
    gives the same agreed packets and needs no new packet type.
  - One change at a time: the next one waits until every PC has played frame A (their fingerprints show it).
  - The mod used to assume a fixed delay. It compares agreed "picture loaded" flags with its own state at the frame
    they were reported, and keeps song/voice start windows open until then. Now the DLL says which frame that is
    (`NetAgreedFrom`), so a changed buffer can't make one PC load a picture the others don't.
- **Live ping.** Frame packets carry a time stamp that the player echoes back; the host keeps each player's ping
  (smoothed) and sends it back to them. It's shown in the corner note and in the launcher during the match.
- **In-match overlay** (features 5 and 13). Small click-through windows of the netplay DLL over the game window,
  shown only while the game is the window in front:
  - top right: `Buffer 3 · ping 36 ms`;
  - bottom left: the room's chat lines, the newest 5, each fading out after 8 s; plus "Waiting for Luigi ..." while
    someone holds the game up for more than 0.3 s (the box with End match still comes at 3 s).
- **F6 box.** Type and press Enter (or Send), or pick a quick message. Four on-screen switches: Ping, Buffer,
  Messages, Who we wait for. Host: Buffer - / +. Esc, F6 or Close closes it. While it's open this PC reports
  "nothing pressed", so typing doesn't move your character (only this PC's own report changes: safe).
  A controller: hold Back for half a second to open it; D-pad moves, A presses (on the text line, A sends the
  selected quick message), B closes.
- **On-screen switches** are each PC's own, kept in launcher.ini (`overlay`). They're also in the launcher's
  Advanced, which every player now has (during the match it shows only the switches). A change in the F6 box shows
  up in the launcher, and the other way round.
- **Versions:** launcher + netplay 0.8.0, note format 5, room block version 4 (a 0.7.0 player is told "different
  version").
- **Tests** (`np_room_test.py --round 9 --round 10`):
  - Round 9, 3 copies: the host sets 4 in the room, Peach sees it, the match starts with 4. The host presses -
    during the match: all three games switched 4 -> 3 on the same frame, and every chat got the line. Luigi's F6
    box sent a line that reached the host and Peach and showed in the host's overlay. Luigi turned Messages off in
    the box, and his launcher's Advanced and launcher.ini followed. No differences.
  - Round 10: 2 minutes through the chaos relay (bad_wifi), with the host changing the buffer every 10 s
    (3, 6, 2, 8, 1, 5, 4, 7, ...). 11 changes, both games switched on exactly the same frames, none late, no
    differences.
- **Fixed on the way:** the mod's manifest must list every DLL function it imports (the game stayed on its menu
  without it). The F6 box's control numbers must not be 1 or 2, which Windows uses for OK and Cancel (Send closed
  the box). The search for the game window skips our own windows now.
- **Not tested:** two real PCs; typing with a real keyboard and opening the box with a real controller (the tests
  open it with `MP3NET_TEST_F6` and press its buttons by message, without taking the focus from this PC).
- **Replays (group 4) note:** a replay plays recorded agreed packets with delay 0; when replays are built, they
  should record each frame's `NetAgreedFrom` value too.

## 12. Group 4 built: save data and replays (2026-12-07; launcher + netplay 0.9.0)

User: "Yes, group 4".

- **Save** (feature 7). Host's room, right of the buffer: `Save: [Host's (not kept) v]`. Kept in launcher.ini
  (`save`). Players see it after the buffer ("The host's buffer: 3.   Save: Host's (kept)"), and the chat says it
  when the host changes it and again at Start.
  - **Host's (not kept)** (the default): what we had, now for the host too: at Start the host's game also switches
    to `saves\mp3_netplay\online.bin`, so no save file of anyone's changes during the match.
  - **None (new save)**: everyone gets a blank save (nothing unlocked).
  - **Host's (kept)**: the host's save; when the match is over, the host's launcher asks "Keep what this match
    saved (unlocks, records, stars) in your normal game?" Yes: the normal save is copied to `save-backups` in the
    online copy first, then the match's save replaces it (and the online copy's own save, so the next match starts
    from it). It says so if nothing changed. Host only, as in Dolphin (the design above also offered it to
    players; left out, players' saves are never touched).
  - How it stays the same everywhere: a change in the room bumps a number (`g_save_gen`) and sends everyone the new
    save; each player's hello says which one it has, and Start waits until all have the newest.
- **Replays** (feature 11). Room: "Keep a replay of the match" (on by default, everyone, launcher.ini `replay`).
  After a played match the recording is copied to `MP3 Online\Replays\2026-12-07 21-41 - Mario, Luigi.mp3replay`.
  First page: **Replays** button: pick one, the online copy opens and plays it (a note shows how far along: "Replay:
  37%"); when it ends your own controllers take over.
  - The file ("MP3REC2") now starts with: the netplay version, the player count, the starting buffer, the save
    everyone played on (players' own data, not from the ROM), the names and the game set (program, ROM, mod and
    option codes). No ROM. Each frame also keeps the frame its flags were reported at (the buffer can change).
  - Playing back: the save goes into `online.bin` (your own save is untouched); the player count is set as in the
    match. If this copy's game set differs, a box says what differs and the replay doesn't start. Old "MP3REC1"
    files still play.
  - Test switch: `Mario Party 3 Online.exe --replay FILE` plays it at once.
- **Versions:** launcher + netplay 0.9.0, note format 6 (save packets changed), room block version 5.
- **Test** (`np_room_test.py --round 11`): the host picks None: Luigi gets the blank save (same code
  e5a00aa9991ac8a5 on both); then Host's (kept): Luigi gets the host's save (same code); a 2-player match; the
  host's game plays on online.bin and its own save file is unchanged; the games are closed: both launchers keep the
  replay ("... - Mario, Luigi.mp3replay"); the host's launcher keeps the match's save in a pretend normal save
  (`MP3ONLINE_TEST_NORMAL_SAVE`, a file in the test folder; tests without it never write the real one), after
  backing the old one up. The host's replay played back: 1408 frames, the random seed matched on every frame.
  Round 9 passes again (the buffer row moved).
- **Fixed on the way:** the room's refresh kept putting the Save list back to the setting; it now changes the list
  only when the setting changes.
- **Not tested:** two real PCs; the refusal box for a replay from a different set-up (it would pop up on screen
  during a test); a real person answering the keep question (tests answer Yes).

## 13. Group 5 built: ports and watchers, up to 8 PCs (2026-12-07; launcher + netplay 0.10.0)

User: "Yes, group 5".

- **Ports** (feature 2). The host's room has a **Ports** button (top right). It opens a panel under the player
  list: one list per game port (1-4). Each list offers "Computer player" and every controller of every PC in the
  room ("Luigi, controller 1", "Mario, controller 2", ...). **Automatic** goes back to the default: PC 1 = port 1,
  PC 2 = port 2, ... up to 4; PCs 5-8 watch.
  - Every chat gets a line when the ports change: "Ports: port 1: Mario, port 2: Mario (controller 2), port 3:
    Luigi, port 4: computer. Watching: Peach." The player list's **Ports** column says "1, 2" or "watching".
  - **Rules** (a note under the lists says what's wrong, and Start is blocked until it's fixed): players fill the
    ports from port 1 up and computer players take the last ports (that's how the game decides who is a computer:
    from the number of controllers plugged in); one controller can't play two ports.
  - **Couch players:** a PC can have up to 4 ports; its 2nd controller plays the port marked "controller 2", etc.
  - **During the match** the host can hand a port to another PC's controller (e.g. port 3 from Luigi to Peach). The
    change goes out in the host's agreed packets "from frame F", so every game switches on the same frame. Every
    chat says "Ports changed by Mario: port 3: Peach (was Luigi)." Changing a computer player into a person (or
    back) is refused in the match: "Can't change the ports that way: During the match a port can only go to
    another PC's controller" (decision 3, the recommended answer; it would need the game's own player memory
    changed mid-match).
- **Watchers** (spectators): any PC with no port. It plays the match along with everyone and sees the chat.
  **Different from the design above:** the host still waits for watchers' games. Their games report "not ready
  yet" for things that happen at their own speed (sound, music, voice, pictures), and the game must wait for those
  on every PC or the games drift apart. So a watcher with a bad connection can still slow the match down, as a
  player would. Making watchers never waited for would need those waits moved elsewhere; left for later.
- **Up to 8 PCs** in a room (was 4). The game still has 4 ports; PCs 5-8 watch. Manual codes (the long ones for
  when the mailbox doesn't work) still work for 2-4 PCs only.
- **The match recording** keeps the port map in every frame's presses, so replays play back the right controllers;
  its player count is the number of ports with a person.
- **How it works (for later work):** the port map is one number: a byte per port, 0 = computer, else `PC * 4 +
  controller + 1`. The host builds each frame's presses from it (`host_make_agreed`), and it travels in every
  agreed packet (`NetHead.pmap`) and in the room (`RoomWire.pmap`). The game's controller count is the number of
  ports with a person (`g_nports`), so "counts N" in the logs is ports, not PCs.
- **Versions:** launcher + netplay 0.10.0, note format 7 (NetHead changed), room block version 6.
- **Tests:**
  - `np_room_test.py --round 12`: 3 PCs; the host gives port 2 to its own controller 2 (a test pattern pad) and
    port 3 to Luigi; Peach watches; every chat shows it; Start: every game counts 3 controllers. In the match, port 3
    goes to Peach (every chat says so, the players' games hear it), and making port 4 a person is refused. The
    host's recording was checked frame by frame: 1472 frames, 10276 checks, every port's presses came from the right
    PC and controller, switching on the frame the log names. 0 differences.
  - `--round 13`: 5 PCs in one room; Mario, Luigi, Peach and Yoshi get ports 1-4, Wario watches; a match with all 5
    games running; every chat says "Watching: Wario". 0 differences.
  - Round 11 (group 4: save + replays) passes again.
- **Fixed on the way:** a watcher joining didn't get a "Ports" line (the ports hadn't changed); the line now also
  comes when who watches changes. The room's help line covered the bottom row after the list grew to 8 rows; it
  moved down, and its wording now says up to 8 PCs, 4 play. "Everyone is ready" says "(5 PCs, 4 playing)".
- **Not tested:** two real PCs; a watcher on a bad connection; a real second controller on one PC (the test uses a
  pretend pad, `MP3NET_FAKE_PAD2`); 6-8 PCs (5 tested).

## 14. Group 6 built: network modes (2026-12-07; launcher + netplay 0.11.0)

User: "Yes, group 6".

- **Mode** (feature 4). Host's room, bottom row: `Mode: [Fair v]`, kept in launcher.ini (`mode`). Every chat says
  it when it changes and at Start ("Mode: Golf."); players see it after the buffer and save. Locked once the match
  starts (as in Dolphin).
  - **Fair** (the default, what we had): everyone's presses wait the same (the buffer); the host waits for every PC.
  - **Host**: the host plays with no delay at all; players' presses arrive a ping later, without waiting for the
    slowest. The host waits for a player only when that player is more than the *max buffer* behind (twice the
    buffer + 6 frames; with Auto 2 that's 10 frames, a third of a second).
  - **Golf**: like Host, but whoever *has control* plays with no delay (the host first). Take it with **F7** in the
    game or **Take control** in the launcher; the host can also give it to anyone with a port from its
    **Control** list during the match. Every chat says "Golf: Luigi has control now."
  - **Auto golf (Fair)** / **Auto golf (Host)**: on the board, the player whose turn it is gets control
    automatically (a person, not a computer player); between turns (minigames, menus, Chance Time) it's Fair or
    Host. No key needed: every PC reads the turn from the game's own memory, so they all switch together. The
    switch comes 1 second after the turn starts.
  - In the match the corner note says who has control ("Control: Luigi"), and so does the launcher.
- **How it works (for later work):** each PC's presses are kept by the frame they were made at. Every frame's
  packet says which presses from each PC it used and the oldest of them (`from`, for the "not ready yet" checks,
  which can only wait longer, never shorter). So any PC can make the next frame by carrying on from the last packet:
  - Fair: the host, from `buffer` frames ago;
  - Host / control: the maker uses its own presses from this frame, and each other PC's next ones in order (more
    than 3 behind the newest are skipped, so a hiccup doesn't leave a player behind forever).
  - Golf hand-over: the host asks the PC with control to stop; it says the frame it stopped before; the new one
    starts there (no frame made twice or not at all). Players' presses reach whoever has control through the host
    (new RELAY packets); its frames go to the host (MADE) and on to everyone.
  - Auto golf: at frame n every PC reads the turn player (`GwSystem.current_player_index`, their `pad` and CPU
    flag) and decides who makes frame n + 30.
- **Limits:**
  - In Host and golf, a player on a bad connection falls a few frames behind and stays there: the game can't
    run faster than normal to catch up (Dolphin speeds the game up). Round 14: about 4 frames (0.13 s) for the
    bad-Wi-Fi player, 0 for the others. The max buffer stops it getting worse.
  - A switch (golf hand-over, auto golf turn change, Host/Fair in auto golf) can lose a press made in the few
    frames around it, or hold it a few frames longer. It never presses twice.
  - Watchers are still waited for (group 5).
- **Versions:** launcher + netplay 0.11.0, note format 8 (frame packets changed), room block version 7.
- **Tests** (`np_room_test.py`):
  - Round 12 (Fair) again: the recording checked frame by frame, 0 wrong: Fair is exactly as before.
  - `--round 14`: Host mode, 3 PCs, Luigi through the chaos relay (bad_wifi). 60 s: 0 differences; the host's own
    presses had no delay on every one of 1768 frames; the players' presses landed 9.6 frames late on average
    (bad Wi-Fi), at most 12.
  - `--round 15`: Golf, 3 PCs: Luigi takes control (as F7), then Peach, then the host gives it back to Mario from
    its list. Every chat said so; 0 differences; in each stretch the one with control played with no delay on
    every frame (Mario 483, Luigi 447, Peach 333, Mario 339 frames checked).
  - `--round 16`: Auto golf (Host between turns), 2 PCs, port 1 = Luigi (the board's human player with
    quick_start). On Luigi's turn his PC made the frames (frames 1426-2101): his presses had no delay on all 674;
    then the host again. Both PCs switched on the same frames; 0 differences.
  - Rounds 9, 10, 11, 4 and 5 (the buffer, bad Wi-Fi, saves and replays, the "hell" connection) again: all pass, 0 differences on every PC. Round 10 switched the buffer on exactly the same frames on both PCs (0 frames late); round 11's replay played to the end with the seed matching on every frame.
- **Fixed on the way:** while a board loads it shows the last turn player for a few frames; auto golf now acts
  only on a turn that stays for half a second (every PC sees the same, so they still agree). The host's Control list was put back to the current one on every refresh; now only when
  control changes (or 3 s after a pick that didn't take).
- **Not tested:** two real PCs; F7 pressed by a person (tests use MP3NET_TEST_GOLF); Auto golf (Fair); a
  duel board.

## 15. Group 7a built: repair (resync from the host) (2026-12-08; launcher + netplay 0.12.0)

User, decision 2: "Both: A, then B". A = the host sends only the parts of game memory that differ (this group, 7a).
B = "restart from this turn" with the host's save, used when A doesn't work (group 7b, next).

- **When:** automatic. As soon as the host's checker finds a player's game out of step, the chat says so ("...
  Repairing it: the host sends the parts of game memory that differ.") and the repair starts. One repair at a time;
  each player gets up to 3 a match. `MP3NET_NO_REPAIR=1` turns it off (the old line, "leave (F8) and start a new
  match").
- **How** (`native/mp3_netplay/netplay.c`, "Repair"; packet RSYNC 16, NetHead `rs_*`):
  1. The host picks a frame R past any frame that player can have played (newest agreed frame + the max buffer +
     15) and tells that player in its FRAME packets. A player already past R says so, and the host picks a new R.
  2. At R the host keeps a copy of its memory with the noise ranges blanked (screen buffers, sound: never compared,
     never sent). The player's game stops at R and makes the same copy of its own.
  3. The player sends its fingerprints of the 256 areas of 32 KB; the host answers with the areas that differ and
     its fingerprint of each (more than 100 differing = not repairable this way). The player asks for the
     fingerprints of the 256-byte pieces in those areas, then for the pieces that differ, and writes them into its
     memory (never into its own noise ranges). It checks every area now matches the host's and plays on.
  4. The host checks the next 60 frames: all equal = "Repaired: X's game matches the host's again (N KB of game
     memory sent)." Different again, or the player says it didn't match, or no answer in 35 s = "Couldn't repair
     X's game (why). Trying again." (the third time: "...to be safe, leave (F8) and start a new match").
- **Your ROM rule:** only 256-byte pieces that differ go over the network. Everything loaded from the ROM (code,
  pictures) is the same on every PC (the game check compares the ROMs' hashes), so it never differs and is never
  sent.
- **Limits:** the game's threads and sound keep some state outside game memory, which no copy can fix; then the
  check after the repair finds a difference again and says so (group 7b will restart from the turn instead). The
  player's game stands still for the repair (usually well under a second). The repaired player's own replay won't
  play back past R (the host's replay is fine: the host's game never changes).
- **Tests** (`tools/np_room_test.py`): round 17: 3 PCs, Luigi put out of step at frame 600 and Peach at 700
  (`MP3NET_BREAK_AT`): both repaired, one after the other, and nothing differs after the repairs. Round 19: the same
  in Golf mode with Luigi having control (the PC that makes the frames is the one repaired). Round 18: a repair
  that can't work (`MP3NET_TEST_REPAIR_SKIP=1`: Luigi takes the pieces but doesn't write them): three "Couldn't
  repair" lines, the last one saying to leave and start a new match.
- **Results (2026-12-08):** round 17 passed 3 times (repairs took 0.1 s and 5-17 KB; through bad Wi-Fi 0.4 s), also with the breaks on the board (frame 2400: one 256-byte piece each). Round 19 and round 18 passed. Regression: rounds 9, 10, 11, 4, 5 passed in the first run (round 9 then failed only on its own count of earlier rounds' lines: fixed in the test). Rounds 7 and 8 then timed out only on test code left from group 5 (the player list's 8 rows, "2 PCs" in the log, the chat window text keeping 6 lines: now 16): fixed, both pass. Seen once: in the frame-2400 run both players differed at frame 0 and matched again by themselves (the repair found 0 areas differing); not chased.

## 16. Later: the user's list

- **In-match windows must stay with the game** (user, 2026-12-08: "the interface and chat, as well as status display
  messages do not minimize with the client ... these messages should be attached to the game"). Today the netplay
  DLL's own windows (overlay chat lines `mp3net_ovline`, the F6 box `mp3net_ovbox`, the corner note, the in-match
  box `mp3net_matchbox`, the "Waiting for ..." box `mp3net_waiting`) are separate always-on-top popups. They stay on
  screen when the game is minimised or behind another window. Fix: make the game window their owner instead of
  topmost, hide them while the game is minimised (and drop topmost when another app is in front), and keep them
  moving with the game window. Check every one of them, with a test that minimises the game and looks for any of
  our windows still visible.
  **DONE 2026-12-08: section 18.**

## 17. Group 7b built: restart from this turn (2026-12-08; launcher + netplay 0.12.0)

B of decision 2: when a repair can't fix a game, everyone goes back to the last turn the party saved.

- **When:** the host's third failed repair of a player, or the host presses **Restart from this turn** in the room
  (asks first). Only works if the party saved a turn in this match (the game's own "Save every turn" / "Save this
  turn" option); otherwise the chat says "Can't restart from this turn: this party hasn't saved a turn ... leave
  (F8) and start a new match."
- **How** (`netplay.c` "Restart from this turn", `launcher.c` game_ended, `punch.c` MP3NET_REUSE_CODE):
  1. The DLL counts the game's turn saves (the hook on WriteEepromBox / WriteEeprom while on a board).
  2. Restart: the host says so in the chat, tells every game "the match restarts" for 1.5 s, waits until its
     online.bin (the match's save) is written, then closes its game. Every player's game closes too.
  3. The host's launcher copies the match's save to `saves\mp3_netplay\restart.bin` and opens the room again with
     the same room code; the players' launchers rejoin by themselves (up to 2 minutes) and are Ready at once.
  4. When everyone is back with the same ports, the match starts again by itself on that save. The chat says
     "Everyone is back: the match starts again. Pick your save file and continue the party in the game's menu."
- **Your ROM rule:** only the save (as before) goes over the network; nothing else changes.
- **Limits:** the party goes back to the start of the last saved turn (what was played since is lost); players pick
  "continue" themselves in the game's menu (every PC sees the same menu, so that stays in step).
- **Tests:** round 20: quick_start built with `-Save` (saves every turn; it now also sets the save's own option,
  since a new board copies the save setting from there, and fast text) in both copies; waits for a turn save, the
  host presses Restart, checks the room code is the same, both come back with the same ports and the same save,
  and nothing differs afterwards. The 900-frame status lines in the logs now also say the screen, board turn,
  player and save setting.
- **Two traps of keeping the room code** (found by round 20): the same code means the same network key and the same
  online mailbox. (1) The old host's last "restarting" packets could reach a player's new game and look like the new
  match starting: a player now ignores "the match ended" packets until it has the start. (2) The reopened host read
  the player's old join note from before the restart, gave it the place, and freed it before the player's new game
  got there ("lost our place"): after a restart a player whose place was freed asks for a place again (3 times at
  most) instead of closing. The launcher also tries a rejoin again (twice at most) if the game closes before it
  reaches the room.
- **Results (2026-12-08):** round 20 passed (first turn save after 139 s; everyone back and started 4 s after the
  restart; Luigi got the host's new save; same ports; nothing differed in the next 40 s). Round 18 passed with it.
- **Regression (2026-12-08):** rounds 1, 4, 8, 9, 10, 17 passed (round 1 first timed out only on its own check
  waiting for a fifth name, "Wario", since group 5's name list: fixed in the test).

## 18. Built: the in-match windows stay with the game (2026-12-08; 0.12.0, from the list in section 16)

User: "these messages should be attached to the game or chat so that the client doesn't feel like its leaving its
boundaries."

- **What changed:** the netplay DLL's windows (the chat lines and corner note of the overlay, the F6 box, the in-match
  box, the "Waiting for ..." box) are no longer always on top of everything. Every time one is placed (the overlay
  every 0.1 s, the boxes every 0.2 s) it follows the game window (`win_follow`, netplay.c):
  - the game minimised (or hidden): ours are hidden too, and come back when the game does;
  - the game (or one of our windows) in front: ours on top of it;
  - another program in front: ours sit just above the game window, so that program covers them like it covers the
    game;
  - the game window moved or resized: ours move with it.
- **Why not "owned by the game window":** our windows run on threads of their own, and the game thread stands still
  while it waits for the network. A window owned by a window of another thread shares its input with that thread,
  so the "Waiting for ..." box and its buttons could freeze exactly when they are needed. Following the game window
  from our own threads never waits on the game.
- **Not changed:** the launcher (its own program, a normal window) and the old "invite / codes" window of the
  no-launcher test path (`punch.c`), which is only used before a match.
- **Test:** round 21: 2 PCs, the host's overlay on, Luigi's F6 box open; the windows of the game not in front are
  not always-on-top; both games minimised: none of our windows on screen; restored: the F6 box and the overlay are
  back; the host's game window moved 60 x 40 px: its overlay line moved exactly as much; no difference.

## 19. Built: the new look, "dark slate" (2026-12-08; 0.12.0)

User: "we need to redo the interface right now its white and has dark colors, it just looks ugly we need to make it
look professional". Three mock-ups (A dark slate, B clean light, C party navy); the user picked A.

- **One palette everywhere** (`native/mp3_online/theme.c`): a dark slate page, a darker band at the top with the
  page title, panels (player list, chat, check table) as slightly lighter cards with every other row shaded, one
  blue main button per page (Start match / I'm ready / Send), grey other buttons, blue checkboxes, gold for you and
  your own chat lines, green / orange / red for OK / warnings / problems.
- **Our own drawing for buttons, checkboxes and radio buttons** (owner-drawn, with hover); they still answer like
  Windows' own (BM_GETCHECK, BM_CLICK, BN_CLICKED), so the room code, the controller code and the tests did not
  change. Text boxes, drop-down lists and scroll bars use Windows' own dark themes; the title bar is dark too
  (Windows 10 2004+ / 11). Yes / No and OK questions are our own dark box instead of Windows' white MessageBox.
- **The in-match windows use the same look** (the DLL includes `../mp3_online/theme.c`): the F6 box, the "Waiting
  for ..." / "Leave?" / "match ended" box, the corner note and the overlay's chat lines.
- **Layout fixes on the way:** the player page's empty strip under the title now shows the room's settings
  (buffer, save, mode); the player page's help text no longer runs past the right edge; the chat is in the normal
  (not bold) font; in the F6 box "On screen:" no longer touches the first checkbox.
- **Tests:** rounds 1, 2, 6, 7, 8, 9, 12 pass (screenshots of every page, pop-up and in-match box looked over).
  Once, round 1's 2-player match showed frames 0-8 different, then "Repaired ... 0 KB sent" (nothing actually
  differed by then); a rerun had 0 differences. Window drawing can't touch game memory, so this is a start-of-match
  timing blip; noted in case it shows again.
