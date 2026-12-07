# Keeping up with Mario Party 3: Recompiled versions (2026-12-07)

The recomp (github n64hub/mario-party-3-recomp) puts out new versions very often: v0.2.18 to v0.2.59 in about a week,
often several a day. The user's choice (2026-12-07): **online play uses a tested version**. The launcher gets that
exact version for every player; we move it forward only after testing.

## How it works

- `native/mp3_online/gamever.c`: `GAME_VERSION`, the zip's folder name, its URL on the recomp's GitHub release and its
  SHA-256. On the first Start (or the first Start after a launcher update with a newer `GAME_VERSION`), the launcher
  downloads the Windows zip (about 27 MB, no game data in it), checks the SHA-256, unpacks it with Windows' own
  tar.exe and puts the program files in the online copy. `MP3 Online\game_version.txt` says which version is there.
  The ROM copy, settings, save and mods still come from the player's normal game, which can be any version.
- Players get a newer tested version through the launcher's Update button (a launcher release).
- The game set check already compares the game program's SHA-256, so two different versions can never play together.

## Moving to a newer version

1. Download the new Windows zip into its own folder and unpack it, e.g. `D:\Projects\mp3-recomp-releases\vX\`.
2. Read what changed (`git diff vOLD vNEW` in `D:\Projects\mario-party-3-recomp`, and `lib/mario-party-engine`),
   especially:
   - `patches/*.c`: any function our mods hook or patch (a base patch can call another base patch directly,
     skipping a mod's patch of it, as the board and duel background draws do);
   - new settings (`src/game/config.cpp`, the engine's `*_option`): anything that changes game memory must be in the
     game set (`native/mp3_netplay/gameset.c`), with its default for when the file doesn't hold it;
   - anything that reads the window's shape (`mp_aspect_ratio`, `picture_aspect`) or the PC's controllers.
3. Test with `MP3_GAME_DIR=<the unpacked folder>` (np_testcopy.py, np_test.py, testrun.py and sweep.py then use it;
   a test copy whose exe differs gets the program files again):
   - `np_test.py ... --seats 3 --net --codes --auto-seats --speed 4 --aspect Original --window 1:854x480,2:1120x480`
     and a longer 4-player run;
   - a trimmed costume sweep per costume (`sweep.py --costume K --minigames 01,0a,14,1e,2a,3a --turns 3`);
   - the launcher rehearsal (`np_launcher_test.py`: serves the zip from this PC; set its `GAME_ZIPS`/`GAME_ZIP`).
4. Set `GAME_VERSION`, `GAME_ZIP_DIR`, `GAME_ZIP_URL`, `GAME_ZIP_SHA256` (`certutil -hashfile <zip> SHA256`) and
   `GAME_ZIP_MB` in gamever.c, the netplay mod's `minimum_recomp_version`, bump the launcher version, build, release.

## v0.2.18 -> v0.2.59 (2026-12-07)

- Duel boards got a widescreen background (`patches/duel_background.c`) like boards': its draw calls its own tile
  drain directly (our forced patch of `func_800E59B0_name_81` no longer runs there), so the netplay mod now waits
  for every sent tile before that draw too (`netplay_duel_tiles_settle`, hooked on `func_800E77D8_name_81`), and keeps
  the duel camera's limits as for 16:9 on every PC (`MBDBackPosClamp_000CD22C`, forced patch).
- The HUD (engine `src/hud.cpp`, us.toml hooks on `func_800579E4_main`) now lays out sprites by the window's shape,
  and with Aspect Ratio Expand that reaches game memory (sprite corner scratch, swap-chain messages, and on boards
  heap blocks that kept differing: 4721 of 7296 frames with 4:3 / 16:9 / 21:9 windows). Two drawing-only areas went
  into noise.txt; the rest is avoided by playing at Aspect Ratio **Original** (4:3, `picture_aspect` ignores the
  window then): the launcher sets it in the online copy before every start, and the game set compares it.
- New settings in the game set: Character Models (general.json; swaps model files: memory differs), Input Lag
  (graphics.json; the frame loop's waits), Aspect Ratio. Since v0.2.59 the game saves a setting only once it is
  changed, so a missing one counts as its default.
- New program file `recomplauncher.json` (copied with the program).
- Rumble Pak now reported in every connected port (`get_connected_device_info`): no difference seen in the tests.
