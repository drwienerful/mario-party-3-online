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
  4 minutes of play, the two games never differed. Next: step 2, the launcher.

## Your choices (answered 2026-12-03: both recommended)

1. **Where the codes go.** Recommended: **step 1 in the game's own netplay windows, then the launcher (step 2)
   takes them over.** Alternative: straight to the launcher, skipping the in-game version (fewer test rounds for
   your friend, but the punch and the launcher would be tested together).
2. **Discord rooms.** Recommended: **later** (after step 3); copy-pasting two codes is fine for a group of friends.
   Alternatives: now, or never.
