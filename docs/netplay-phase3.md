# Netplay Phase 3: same game, same mods, same save (plan, 2026-12-03)

Phase 2 ended with a real two-PC match in step (14362 frames, 0 different). That worked because both PCs ran the
same test package: same mods, same settings, same save, copied by hand. Phase 3 makes the game check this itself
before a match, and fix what it safely can, so players don't have to copy folders around.

## The idea in plain words

Lockstep only works if every PC runs exactly the same game. Anything that changes what the game does must be the
same on every PC:

| What | Why it matters | Where it lives |
|---|---|---|
| The game program | A different version = different code | `MarioParty3Recompiled.exe` |
| The ROM | The game already refuses anything but the US ROM, but we check anyway | the stored copy in the game's data folder |
| Which mods are on, and their order | A mod changes what the game does | `mods.json` (`enabled_mods`, `mod_order`) |
| Each mod's exact files | Two versions of one mod = two different games | `mods\*.nrm` and `mods\*.dll` |
| Mod options | Same reason | `mod_config\` |
| Game options that change play | "Board Movement" and "Map Scrolling" change how fast players walk | `general.json` |
| The save | Unlocked boards, minigames, stars and game settings live there | `saves\marioparty3.n64.us.1.0.bin` (2 KB) |

Things that don't change play (controls, sound, graphics, window shape) stay each player's own.

**How it is checked:** each PC makes a short code for every file above (a SHA-256 "fingerprint": the same file
always gives the same code, and the code can't be turned back into the file). Only these codes cross the network,
never the ROM or the game program. The host compares the codes before the match starts.

## Steps (check in after each)

1. **Compare, and say what's different.** At the start, every PC lists the items in the table with their codes
   (written to its log too). Guests send theirs to the host while connecting. If anything differs, nobody starts
   and the box says what's wrong in plain words, e.g.
   - "Can't join: you have a different version of the game (the host has v0.2.18)"
   - "Can't join: mod 'Costume Swap' is missing on Player 2"
   - "Can't join: mod 'Unlock All' is a different version on Player 2"
   - "Can't join: Board Movement is Fast on Player 2; the host has Original"
   Test: two copies, one with an extra mod, a changed mod file, a different option: each refused with the right
   words; the same copies matching: PASS as before.
   **DONE 2026-12-03:** all of the above refused with the right words on both PCs (an extra mod, a missing one, a
   mod with changed options, Board Movement, Map Scrolling); matching copies PASS. The box wraps to fit the game
   window. If nobody fixes it, after 3 minutes both play offline with a note saying the games differ.
2. **Everyone plays on the host's save.** The host sends its 2 KB save during connecting; guests use it for that
   match only, and the game never writes the match over their own save (the game's save writes go through one
   function, `WriteEeprom`, which the netplay mod can turn into "pretend it saved" while online). So the save is no
   longer something players must match. Test: two copies with different saves (one with everything unlocked, one
   new): PASS, and the guest's own save file is byte-for-byte unchanged afterwards.
   **DONE 2026-12-03:** the game reads its save 3 frames after the PCs connect, so a guest switches to the host's
   save just in time (into a separate file, saves\mp3_netplay\online.bin). Tests: a guest with no save and a host
   with one, and the other way round: PASS, the guest's own save unchanged. With the switch turned off on purpose
   the same test splits at frame 3, so the checker would have caught it.
3. **The host sends missing mods** (depends on your choice below). If a guest is missing a mod, or has another
   version of it, the guest is asked first (a Yes/No window naming each mod, its size and its code, and "only accept
   mods from people you trust"). On Yes, the host's file comes over the connection, its code is checked, and it is
   put in the guest's mods folder and turned on; the box then says "Close the game and start it again" (the game
   loads mods only at start). On No, the guest can't join. The guest's replaced files are kept in a backup folder.
   Test: a copy missing a mod gets it, its code matches, after a restart the match runs: PASS.
   **DONE 2026-12-03:** a copy missing a mod and with a changed mod option asked for the host's list, got 2 mods
   (67 KB, 3 files) with every file's code checked, and after closing the game they were put in place (old files
   in mods_backup). Started again: "the host's game set matches", PASS. Saying No: both PCs say so, nothing is
   downloaded. The installer keeps trying for up to a minute if a file is still in use, and "Join a game.bat" also
   finishes it if it was cut short.
4. **Your real test.** Same as step 5 of Phase 2, but the host turns on one extra mod (Unlock All, with the
   "Step 4 - host only - add a test mod.bat" file in the package) that the friend doesn't have, and the friend's
   save is different; the game sorts it out. **Set up 2026-12-03**, rehearsed on one PC through the real .bat files:
   the guest got the mod, closed and restarted its game, rejoined the same waiting host, 900 frames, 0 different.
   Internet tries 2026-12-03: mod download and rejoin work; window-shape false alarms fixed. Try 4 (Mini-Game
   House) stuck on the play-again screen: a mod turned on in the host's Mods menu right before Start was running
   but not yet in the game's saved mod list when netplay read it, so the friend wasn't told and the minigame
   unlocks differed. Fixed: netplay now waits (up to 4 s) for the game to save its mod list. To re-test.

Not in Phase 3: room codes and the easy launcher (Phase 4). Phase 4's launcher will keep the online game as its
own separate copy (like the test package), so syncing never touches anyone's normal game.

## Your choices (decided 2026-12-03: both Recommended)

1. **Missing or different mods.**
   - Recommended: **the host sends them, after the guest says Yes** (step 3).
   - Simpler: only compare and tell the player what to fix (no step 3; players copy mods by hand).
2. **Mods that include a program file (a `.dll`, like Costume Swap's).** A `.dll` runs as a program on the
   guest's PC, so a bad one could do anything.
   - Recommended: **send them too, but with a stronger warning in the Yes/No window** ("this mod includes a program
     file; only accept it from someone you trust").
   - Stricter: never send them; the box names the mod and the player installs it by hand.

Same rules as before: test copies only, windows on the second monitor, fast-forward, nothing from the ROM in git,
only codes ever cross the network (never the ROM or the game program).
