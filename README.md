# Mario Party 3 Online

Online play for [Mario Party 3: Recompiled](https://github.com/n64hub/mario-party-3-recomp) (Windows): up to four
players on their own PCs, each with their own controller, as if they were sitting at one N64.

- **One code, no accounts, no router settings.** The host sends one short code in any chat (Discord, a text
  message...); the others paste it and click Start. Players connect directly to the host's PC.
- **The games stay identical.** Every PC runs the whole game; only the controller inputs travel over the internet,
  and every frame is checked, so a difference would be caught at once.
- **Mods are matched for you.** If the host plays with mods you don't have, your game offers to download them from
  the host (checked piece by piece) and puts them in place. You also play on the host's save while connected; your
  own save is never touched.
- **Your normal game is never changed.** The launcher makes a separate online copy of it on your own PC.
- **Everyone plays the same game version.** Mario Party 3: Recompiled gets new versions often; the online copy uses
  the version this launcher was tested with, downloaded from the recomp's own
  [GitHub releases](https://github.com/n64hub/mario-party-3-recomp/releases) (and checked), whatever version your
  normal game is. A newer tested version comes with a launcher update.

Mods to play with: see [mario-party-3-mods](https://github.com/drwienerful/mario-party-3-mods).

## What you need

- Windows 10 or 11.
- Mario Party 3: Recompiled (any version), installed and working, with your own Mario Party 3 (US) ROM. Nothing from
  the game or the ROM is in this project, and the game never sends the ROM to anyone (PCs only compare a fingerprint
  of it to check everyone has the same one).
- Everyone in a match needs the same version of this launcher (it tells you when there is a new one).

## How to play

1. Download **Mario Party 3 Online.zip** from the [latest release](../../releases/latest), unzip it anywhere (for
   example a new folder on your Desktop) and double-click **Mario Party 3 Online.exe**.
   Windows may say "Windows protected your PC" the first time, because the program isn't signed by a paid
   certificate: click **More info**, then **Run anyway**.
2. The first time, click **Start** (or **Game settings**): the launcher makes the online copy of your game (your
   ROM copy, settings, save and mods from your normal game; the game program, 27 MB, from the recomp's GitHub
   release). If it can't find your game by itself, it asks you to pick `MarioParty3Recompiled.exe`. Click **Game
   settings** once to check your controller in the game's own menu, then close the game.
3. **Host:** pick *Host a game*, the number of players, and click **Start**. A window with your **invite code**
   opens over the game: click **Copy** and send it to the others. The match starts on every PC once everyone is in.
4. **Join:** copy the host's invite code, pick *Join a game*, click **Paste** and **Start**. The host's game gives
   you your player number.
   If someone can't get in, the host clicks **Manual codes** in the invite window and sends that longer code
   instead; the player pastes it, picks a player number (each player a different one) and sends back the **reply
   code** their game shows, which the host pastes in and clicks **Add**.
5. Play. The host (player 1) goes through the menus; on the character screen each player picks with their own
   controller.

If Windows asks whether to let the game use networks, allow it (Private networks).

## Known limits

- Tested over the internet with **2 players**. 3 and 4 players are built in but not tested over the internet yet.
- Mini-Game House: the screen after a minigame can freeze in online play (being looked into).
- If a player's network can't be reached (rare: some phone hotspots and strict work or school networks), they
  can't join that host yet.
- Joining with the short code needs [ntfy.sh](https://ntfy.sh) to be up (see below); if it isn't, use Manual codes.
- Online play is in 4:3 (Aspect Ratio "Original"): the game's widescreen lays out part of its memory by each window's
  shape, so players with differently shaped windows would drift apart.

## Reporting a problem

Click **Open logs folder** in the launcher and keep the newest folder from every PC in the match. **Send them
privately** (to a maintainer on Discord, for example), not in a public issue: logs contain your internet address,
and the `.bin` files are copies of the game's memory, which hold game data that must not be shared publicly. In a
public issue, describe what happened and paste only the text of `autopsy-seat*.txt` with the addresses removed.

## How it works

- `native/mp3_online/`: the launcher (one `.exe`, with the online mod packed inside it).
- `mods/netplay/` + `native/mp3_netplay/`: the online mod and its native library. Lockstep netplay: every PC runs
  the game, controller inputs are exchanged each frame with a short input delay picked from the ping, and a
  fingerprint of the game's memory is compared every frame. `punch.c` does the connecting: each PC asks a public
  STUN server (Google or Cloudflare) which internet address it has, the players swap those as codes, and both sides
  send to each other at once so each router lets the other in (UDP hole punching).
- Finding each other (`mailbox.c`): the short invite code holds only a random secret. The PCs swap their
  addresses as notes on [ntfy.sh](https://ntfy.sh), a free public message service: the notes are encrypted with
  the secret (AES-256-GCM) under a name made from it, so the service only stores unreadable data, and it deletes
  notes within 12 hours. Like any website, it does see the internet addresses of the PCs that connect to it.
  Players then connect directly to the host as above; ntfy.sh is not used during play.
- `upnp.c`: the host's game asks its router to open the game's port while hosting (UPnP, if the router allows it)
  and closes it again afterwards.
- `docs/netplay-*.md`: the design and the step-by-step plans, as they were written.
- `tools/`: building, packaging and the test tools (two game copies on one PC, playing against each other).

## Building

Windows, with [MSYS2](https://www.msys2.org/) (`clang64`: clang, lld, windres) and N64Recomp's `RecompModTool`.
Put this repo inside your Mario Party 3: Recompiled folder (the test tools find the game there), then:

```powershell
native\mp3_online\build.ps1        # builds the online mod, then the launcher with the mod inside it
python -I tools\np_launcher_pack.py  # the player zip
```

Tool locations can be changed with `MP3_CLANG_BIN` and `RECOMP_MOD_TOOL`.

## Credits

- The connection method (two codes and a hole punch, no server) comes from a friend's `punch.py`, used with
  permission.
- `syms/` (the game's symbol files) come from the v0.2.18 release of
  [n64hub/mario-party-3-recomp](https://github.com/n64hub/mario-party-3-recomp), which makes all of this possible.
- Built with [N64Recomp](https://github.com/N64Recomp/N64Recomp)'s mod tools.

## Licence

GPL-3.0, the same as Mario Party 3: Recompiled. See [LICENSE](LICENSE).
