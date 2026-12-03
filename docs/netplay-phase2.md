# Netplay Phase 2: internet play with input delay (plan, 2026-12-02)

Phase 1 ended with up to 4 copies on one PC in exact step (shared memory, every copy waits for every other copy
each frame, no delay). Phase 2 makes that work over a real network, where a message takes 20-150 ms to arrive.

## The idea in plain words

Today each frame goes: every copy reads its controller, they all swap readings, then all run the frame. On one PC
the swap takes a fraction of a millisecond. Over the internet it would take a whole ping each frame, so the game
would crawl. **Input delay** fixes that: a button you press on frame 100 is used on frame 100 + D on every PC. While
the game runs frames 100..100+D-1, your press is already travelling to the others. With D = 2 (67 ms at the game's
30 frames a second) a normal ping never makes anyone wait.

## The catch found while planning: not only buttons are agreed

Netplay also agrees on a few "real-time facts" each frame (the flags word): is a sound still playing, which
sound-effect voices are free, which background picture tiles have finished loading. These are what made the game
identical in Phase 1. With input delay they also arrive D frames late, and some of them go stale on the way: e.g.
"I have 2 finished tiles" sent at frame 100 is wrong by frame 102 if one was used at 101, and taking a tile that
isn't there on one PC splits the games. Each flag has to be turned into a form that stays true when it arrives
late (for tiles: "I have finished tiles up to number 37 in total", a count that only goes up). This is step 1,
done and tested on one PC before any networking, because the desync checker there is fast and exact.

## Steps (check in after each)

1. **Delay on one PC.** Add input delay D to the shared-memory link (`MP3NET_DELAY`, `np_test.py --delay D`). Make
   every agreed flag delay-safe (sound busy, songs, voices, picture tiles). Test: 4 copies, fake pads, fast-forward,
   D = 1, 2, 4, 8: all PASS, recordings identical. Nothing networked yet.
2. **Real network between copies.** Replace the shared memory with UDP using recomp-net (MIT, its LAN transport,
   host-star: guests talk only to the host). First check it builds with our toolchain (MSYS2 clang); if it fights
   us, plan B is our own small UDP link (the lockstep part is already ours). Test: the same 4-copy runs over
   127.0.0.1, PASS. The desync checker keeps working: each copy sends a short fingerprint with its inputs, and the
   test tool still saves memory at the first difference.
3. **Fake bad internet.** Put a lag box between the copies (coop-anything's chaos relay, used where it is in
   D:\Projects\mp3-netplay-refs, not copied): 50 / 100 / 200 ms, jitter, 2-5% lost packets, a 3-second outage.
   Inputs are sent several times so a lost packet doesn't freeze anyone. Test: all PASS; report how often and how
   long the game had to wait.
   **DONE 2026-12-03:** all 7 profile runs PASS (good/bad wifi, mobile tether 2 and 4 seats, transatlantic, "hell",
   3 s outage). It found a real desync in the recomp's wide board background (tiles freed at real-time moments);
   fixed by waiting for the tile loader before each board draw (see CLAUDE.md).
4. **Feel.** Pick D from the measured ping at the start, show "Input delay: 2 frames (67 ms)" on screen, let the
   host change it; slow the fastest PC down slightly instead of freezing; a dropped player freezes everyone with a
   message, and the match ends after a timeout.
   **DONE 2026-12-03:** delay picked from the ping before the game starts and shown on screen for 10 s; "Waiting for
   Player N ... s" box after a second of waiting; the match ends after 60 s without a player ("Player N left");
   every PC keeps the board camera as for a 16:9 window, so window shapes may differ. Not done: changing the delay
   mid-match (set before the start instead), and speed evening (not needed: see CLAUDE.md).
5. **Your real test.** Two PCs (you and a friend, or two PCs at home). Direct IP: the host forwards one UDP port,
   or both use Tailscale (works with no router setup). Exact steps when we get there. Room codes and the one-click
   launcher stay Phase 4; mod checks stay Phase 3.
   **Set up 2026-12-03:** test package (tools/np_package.py, D:\Projects\mp3-online-test\package.zip): copy it to
   each PC, double-click Host / Join; steps in its "How to test.txt". Rehearsed on one PC: PASS.
   **DONE 2026-12-03: PASS.** Two PCs in the same home (home address 192.168.50.x, ping 0, delay 1), a full game
   with all four test points: 14362 frames on the host, 0 different (fingerprints compared to frame 13498); the
   guest leaving ended the match on the host as planned. Felt a little choppy on the guest in some stretches: each
   PC's short hitches (host 60-110 ms around frames 6750-9000) made the other wait, in bursts (about 9 s of
   waiting each in 8 minutes; guest's longest 141 ms). At delay 1 there is no room to soak up a hitch, so the
   smallest delay picked from the ping is now 2 frames (66 ms). Only the host's copy picks the delay.

Same rules as Phase 1: test copies only, windows on the second monitor, fast-forward, nothing from the ROM in git,
only hashes ever cross the network.

## Connecting players: decided 2026-12-02 (replaces Tailscale and recomp-net; changed the same day)

The user first chose five ways (own Cloudflare meeting point, public noticeboards, address codes, Discord, relay),
then switched the same day to this smaller set, with no server of ours:

1. **Main: the friend's two-code punch** (`D:\Old HDD stuff\Public\Downloads\mario party 3\punch p2p\punch.py`,
   used with his permission; credit him in the repo). Host gets an invite code; each guest pastes it and sends a
   reply code back; host pastes the replies; everyone hole-punches (STUN from public servers + mutual burst). The
   game does the waiting and retrying. Star through the host: one punch per guest.
2. **Discord rooms** (optional): the same punch, with the codes swapped through a Discord lobby automatically.
   Discord carries no game traffic (no confirmed relay in its Social SDK), so it doesn't help where punching fails.
3. **Direct connect / address codes**: the host's port opened (UPnP, or forwarded by hand; the friend's relay
   "front" mode); guests type the host's address (or a short code of it). This covers guests whose connection
   can't punch: in the star only the host must be reachable. Fails only when the HOST is behind a shared (CGNAT)
   address: then another player hosts.
4. **Later, if wanted**: the Cloudflare meeting point (6-letter room codes without Discord) and a relay.

Netcode: our own lockstep (Phase 1 + step 1) with our own small UDP link in the DLL; recomp-net is dropped (it was
for the link and its lobby, and needs extra build tools). Every game packet carries a session secret.
