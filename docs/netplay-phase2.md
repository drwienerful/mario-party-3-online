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
4. **Feel.** Pick D from the measured ping at the start, show "Input delay: 2 frames (67 ms)" on screen, let the
   host change it; slow the fastest PC down slightly instead of freezing; a dropped player freezes everyone with a
   message, and the match ends after a timeout.
5. **Your real test.** Two PCs (you and a friend, or two PCs at home). Direct IP: the host forwards one UDP port,
   or both use Tailscale (works with no router setup). Exact steps when we get there. Room codes and the one-click
   launcher stay Phase 4; mod checks stay Phase 3.

Same rules as Phase 1: test copies only, windows on the second monitor, fast-forward, nothing from the ROM in git,
only hashes ever cross the network.

## Connecting players: decided 2026-12-02 (replaces Tailscale and recomp-net)

The user chose all of these, so nobody needs an account to play (Discord is the one optional exception):

1. **Room codes through our own meeting point** (as Dolphin's traversal server): a small Cloudflare Worker (free
   plan, the user sets up the Cloudflare account once) swaps the host's and guests' public addresses for a short
   code; then both sides hole-punch with the user's friend's method (`D:\Old HDD stuff\Public\Downloads\mario party
   3\punch p2p\punch.py`: STUN from public servers + mutual burst; used with the friend's permission, credit him in
   the repo). The worker never carries game traffic. Free plan: over its limits requests fail (error 1027), no bill.
2. **Backup meeting point with no server of ours**: public noticeboards (Nostr relays, BitTorrent DHT, public MQTT)
   keyed by the room code, tried when the worker doesn't answer.
3. **Address codes**: the host's address packed into a ~10-letter code, for LAN and hosts reachable directly (UPnP
   or a forwarded port). Needs no internet service at all.
4. **Discord rooms** (optional): invites through Discord's developer tools; needs a Discord account.
5. **Relay** (later): for the few connections that can't punch, e.g. on a free cloud VM.

Netcode: our own lockstep (Phase 1 + step 1) with our own small UDP link in the DLL; recomp-net is dropped (it was
for the link and its lobby, and needs extra build tools). Every game packet carries a session secret.
