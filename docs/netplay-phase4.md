# Netplay Phase 4: easy to connect, easy to start (plan, 2026-12-03)

Phases 1-3 made the games stay in step over the internet, and made the game check and fix mods and the save by
itself. But starting a match still needs things only a tinkerer does: the host forwards a port in their router,
everyone runs .bat files from a test package and types an IP address. Phase 4 removes those.

The way players connect was decided on 2026-12-02 (docs/netplay-phase2.md, "Connecting players"): no server of
ours. Main route = the friend's two-code hole punch (punch p2p\punch.py, used with his permission; credit him in
the repo); direct connect with a forwarded port stays as the fallback; Discord rooms optional.

## The idea in plain words

Most home routers block messages from the internet that nobody asked for. That is why the host had to forward a
port. "Hole punching" gets around it: both PCs send each other messages at the same moment, so each router thinks
its own PC asked for the other's replies, and lets them in. To do that, each PC must know the other's public
address. The PCs find their own public address by asking a free public "what's my address?" server (STUN: Google
and Cloudflare run them; they see only the address, nothing about the game), and the players swap them as short
codes in any chat:

1. Host clicks Host: gets an **invite code**, pastes it to friends in chat.
2. Each friend clicks Join and pastes it: gets a **reply code**, pastes it back to the host.
3. Host pastes the reply codes in: everyone's PCs punch through, and the match starts.

The codes hold only addresses and a random match password (the secret every game packet already carries), never
anything from the game. If a friend's connection can't be punched (rare: some phone hotspots and strict work
networks), the host's forwarded port still works for that friend, as now.

## Steps (check in after each)

1. **Punching inside the game.** The netplay DLL does the STUN lookup and the punch on the same network socket the
   match then uses (so the opened path is the one the game needs), keeps it open during loading screens, and tries
   the home address too (two PCs in one home can't always reach each other's public address). For this step, the
   codes are shown in and pasted into the existing little netplay windows, and the .bat files stay. Test on one PC
   (two copies, codes swapped by the test tool), then a real test with your friend with the port forward turned
   off.
2. **The launcher.** One small program (a single .exe, nothing to install) that replaces the .bat files:
   - First run: makes the separate online copy of the game from your normal install (the game program, your stored
     ROM copy and your mods, copied on your own PC; nothing is downloaded), so online play never touches your
     normal game or save.
   - Then one window: **Host** (pick 2-4 players; shows the invite code with a Copy button and boxes for the reply
     codes) or **Join** (paste the invite code; shows the reply code with a Copy button), the connection status in
     plain words, and Start. It remembers your last game, like the Join .bat does now.
   - Opening logs for sending is one button ("Open logs folder").
3. **Three and four players.** A real test with 3-4 PCs (the star means each guest punches only to the host).
4. **Discord rooms (optional, your call).** The same punch, but Discord swaps the codes automatically inside a
   Discord voice/lobby. Needs a Discord developer app registered by you and Discord's SDK; Discord carries no game
   traffic, so it only saves the copy-paste.

Still open from Phase 3: the Mini-Game House after-minigame screen freezes in online play (games stay in step;
the menu never starts). Waiting on the offline check (normal game with Unlock All, then the package's game started
without the .bat) and, if needed, a run with the new memory-save-on-close.

## Status

- Step 1 built 2026-12-03. On this PC: two copies joined by code, through the real .bat files, with the mod download
  and rejoin, and stayed identical.
- Step 1 friend test PASSED 2026-12-03: joined over the internet with codes, no port forward (port 27016), ping 47 ms,
  4 minutes of play, the two games never differed.
- Step 2 launcher built 2026-12-03 (design below; a Paste button next to the invite box was added). On this PC: two
  launcher copies made their online copies from the normal game, joined by code, and a guest missing a mod got it,
  closed, had it put in place by the launcher and rejoined with Start; 0 differences; the normal game's mods and mod
  list unchanged. For players: tools/np_launcher_pack.py makes "Mario Party 3 Online.zip" (the .exe + Read me.txt,
  0.1 MB).
- Step 2 friend test PASSED 2026-12-03: "no issues whatsoever". Over the internet, about 4 minutes, less waiting
  than before. One 4-frame blip during the board loading step (a few colour values of something being drawn),
  which matched again by itself; to look into later. Next: step 3, a test with 3-4 players.

## Step 2 design (2026-12-03)

`Mario Party 3 Online.exe` (native/mp3_online/launcher.c): one file; the netplay mod (.nrm + .dll) and the desync
checker's list are packed inside it. Put it in any folder you like; it keeps everything next to itself:

- `MP3 Online\` : the online copy of the game (portable, so its settings, save and mods stay in that folder) and
  `launcher.ini` (your last answers and where your normal game is).
- First run: finds your normal game (the launcher's own folder or the one above it; otherwise asks you to pick the
  folder with MarioParty3Recompiled.exe), then copies the game program, your stored ROM copy, settings, save, mods
  and mod list into `MP3 Online\` on your own PC, and turns the online mod on. Your normal game is never changed.
- Every start: the packed netplay mod is written into the copy (so a new launcher updates it); mods got from a host
  are put in place (install.cmd) before the game starts and after it closes.
- The window: **Host** (number of players) or **Join** (paste the invite code, your player number), **Start**,
  **Game settings** (starts the online copy offline, with its menu, to set up controllers), **Copy my normal game
  again** (program, ROM, settings, save, mods; asks first), **Open logs folder**. A status line says what is
  happening in plain words; after a game closes it says what to do next (e.g. "Click Start to join again").
- Start skips the game's own menu (--boot): the in-game "codes" window then opens straight away. The codes stay in
  that window (not in the launcher): they only exist once the game is running, because the address lookup and the
  punch must use the game's own network connection. Tested in step 1.
- The .bat package stays for now as a fallback.

## Your choices (answered 2026-12-03: both recommended)

1. **Where the codes go.** Recommended: **step 1 in the game's own netplay windows, then the launcher (step 2)
   takes them over.** Alternative: straight to the launcher, skipping the in-game version (fewer test rounds for
   your friend, but the punch and the launcher would be tested together).
2. **Discord rooms.** Recommended: **later** (after step 3); copy-pasting two codes is fine for a group of friends.
   Alternatives: now, or never.
