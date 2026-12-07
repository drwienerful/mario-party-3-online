# Netplay Phase 5: one code from the host, nothing back (plan, 2026-12-04)

Phase 4 made online play work without router settings, but joining still takes two codes: the host sends an
invite code, and every player sends a reply code back, which the host pastes in one by one. With 3 or 4 players
that is a lot of copying. Phase 5 makes it: **the host shares one code, everyone pastes it, done.**

## Why the reply code exists today

Most home routers block messages from the internet that nobody asked for. To get through, the host's PC has to
send to each player first ("hole punching"), so it must know each player's internet address, and the reply code is
how it learns it. To drop the reply code, either the host's door must already be open, or each player's address
must reach the host some other way. Phase 5 does both, automatically, and keeps the reply code only as a hidden
fallback.

## Route 1: the host's router opens the door (UPnP)

Most home routers let a program on the PC ask for a port to be opened ("UPnP"; many games and Xbox/PlayStation do
this). The host's game asks the router to forward its game port while it is open, and closes it again when the
game closes. Then players connect straight to the host with just the invite code, which is also more reliable than
punching.

It doesn't work when UPnP is switched off in the router, or when the internet company shares one address between
many homes (common on phone and some fibre connections: "carrier-grade NAT"). The game tells these apart by
comparing the address the router reports with the one a STUN server sees (Phase 4), and then uses route 2.

## Route 2: an automatic mailbox for the reply

The player's game drops its address into a free public message service, the host's game picks it up there, and
both punch through as now. Nobody sees a reply code; it takes a second or two.

- **The service:** [ntfy.sh](https://ntfy.sh) (free, open source, no accounts; can be run by anyone, so it can be
  swapped for another copy, or one of ours, later). The games talk to it over HTTPS.
- **Locked notes:** every note is encrypted with the match secret that is inside the invite code (AES-256-GCM, the
  same Windows crypto the game already uses for its random key), and the mailbox's name is a scramble of that
  secret, so the service only ever holds unreadable data under a meaningless name. The service does see the
  internet addresses of the PCs connecting to it, like any website. Notes expire by themselves (ntfy keeps them 12
  hours at most); the host also posts a "match closed" note at the end.
- **What goes in the notes:** the host's addresses and the number of players (so the invite code doesn't need
  them), each player's addresses, and which player number the host gave them. Nothing from the game.
- **Shorter codes:** the invite code then only carries the secret, so it shrinks from today's long code to about
  `K7QM-X2PD-9RTA-W4` (with a check letter, so a typo is caught).
- **Never stuck:** all mailbox traffic runs on its own thread with timeouts; the game is never left waiting on it.

## Also simpler: player numbers are given out automatically

With the mailbox, the host's game hands out player 2, 3 and 4 in the order players join, so nobody has to agree
on numbers first. The launcher's Join side becomes: paste the code, click Start.

## Fallback: manual codes, hidden

If both routes fail (rare: some strict work or school networks), the launcher's **Advanced** button still offers
the Phase 4 way (long invite code with addresses, reply codes). Direct connect with a forwarded port stays too.

## Status

- 2026-12-04: choices made (all three recommended: ntfy.sh, automatic player numbers, UPnP with the mailbox as
  backup). **Step 1 done**: the netplay DLL has the mailbox, short codes (e.g. `R5ACH-R87RX-3EC1Z-YRYB0`) and
  automatic player numbers. Tested on this PC: 2 players, 4 players (one asking for a number, a third of the notes
  lost on purpose), 3 players with one getting the host's mods and restarting (same number back), the real ntfy.sh,
  mailbox off (Phase 4 codes) and the "Manual codes" fallback. The launcher still has the old Join screen until
  step 3.
- 2026-12-04: **Step 2 done**: the host asks its router for the forward (UPnP). The user's router has UPnP off (no
  answer to a search; Windows' own UPnP check agrees), so nothing was changed on it; the code was tested against a
  pretend router on this PC (tools/fake_igd.py): forward used, port already taken (the next port is used), only
  permanent forwards allowed, a router behind another router (forward removed, not used), a VPN (removed, not used),
  a forward left by a crash (removed at the next start), and no router at all (the game goes on as before). A real
  router gets its first try in the friend test, if the friend's has UPnP on.
  Removing the forward: it ends by itself an hour after the game closes (renewed every 20 minutes while it runs);
  the next host start removes a leftover; step 3's launcher removes it as soon as the game closes.
- 2026-12-05: **Step 3 done**: launcher 0.2.0 (netplay mod 0.2.0). Join = paste the code + Start; the player-number
  box only appears for a long manual code. The host's window is titled "invite" and shows "N of M players here"
  (and when the router opened the port). After a hosted game closes, the launcher removes the router forward.
  Fixed on the way: a player restarting after getting the host's mods could be sent to the host's internet address
  (the mailbox note replaced the address the host had already answered from). Rehearsed with two launcher copies
  (tools/np_launcher_test.py: short code, automatic number, pretend router, mod download + restart, forward
  removed): all ok. The player Read me and the GitHub README (not published yet) describe the one-code way and
  say plainly that ntfy.sh is used.
- 2026-12-06: **a 4-player online game** (about 2 hours 20 minutes, on the GitHub 0.1.0) stayed identical in all
  game data on every PC from start to end. The host's large "different" count came from one number only: how many
  controllers each PC had plugged in when the game started (the host 2, the players 1), which the character select
  looks at. Fixed: online, every PC now counts one controller per player. The 0.2.0 zip was remade with the fix.

## Steps (check in after each)

1. **The mailbox (route 2) and short codes.** In the netplay DLL: post and read encrypted notes, short invite
   codes, automatic player numbers; the reply-code path kept behind a setting. Tested fully on this PC with two,
   then three and four copies (np_test), including a player leaving and rejoining after getting the host's mods.
2. **UPnP on the host (route 1).** Find the router, ask for the port, check the address against STUN, remove the
   forward when the game closes (and at the next start, if the game crashed). Tested on your router only with your
   OK: it adds one temporary port forward and removes it again.
3. **Launcher.** Join = paste the code + Start. The codes window becomes a status window ("Players: 2 of 4 joined",
   "Connected through: router / mailbox"); Advanced holds the manual codes. Version 0.2.0.
4. **Test with your friend**, then with 3-4 players (this is also Phase 4 step 3).
5. **Release 0.2.0**: publish, and everyone's launcher offers the Update button.

## Discord lobbies (still optional, later)

Discord's lobby SDK could replace the mailbox ("join" from a Discord invite instead of a code), but it needs a
Discord developer app registered by you, Discord's add-on files shipped with the launcher under their terms, and
everyone signed in to Discord while playing. Same result as the mailbox, with more to depend on; worth it only if
you want the Discord invite button itself.

## Your choices

1. **The mailbox service.** Recommended: **ntfy.sh**. Alternatives: a public MQTT test server (made for testing,
   less dependable), or our own tiny mailbox on Cloudflare's free tier (most control, but needs a Cloudflare account
   from you and is "a server of ours" after all).
2. **Player numbers.** Recommended: **given out automatically in join order**. Alternative: players still pick.
3. **UPnP on the host.** Recommended: **yes**, with the mailbox as backup. Alternative: mailbox only (one less
   thing, but every match then depends on the mailbox service).
