# Testing tools: a guide for other sessions (netplay and others)

Written 2026-12-02 for Claude sessions working in this repo on something other than the costumes (netplay first of
all). Everything here is already in the repo: **use the tools where they are, don't copy them** into another folder
or another project. If a tool needs a change for your work, change it here (keep its old options working, because
the costume work uses them too) and note the change in CLAUDE.md.

Repo: `D:\Old HDD stuff\Public\Downloads\mario party 3\MarioParty3Recompiled-v0.2.18-windows-x64\mp3-mods`
Every tool's first lines (its docstring) list all its options: read those before using one.

## The user's rules for testing (all sessions)

- **Never test in the real game** (`%LOCALAPPDATA%\MarioParty3Recompiled`). Use a test copy (below). Ask the user
  before installing anything in the real game, and before deleting anything in its mods folder.
- **Game windows go on the second monitor, unfocused.** The user works on the main one. watch.py and
  crashcatch_copy.py already do this; anything new that opens the game must too (see `to_side_monitor` in watch.py).
- **Short runs, fast-forwarded.** No hour-long recordings; ask before anything long. Use `MP3TEST_SPEED` (below).
  Test copies are muted.
- **Nothing from the ROM in git or mod source**: RDRAM dumps, screenshots, extracted files stay in
  `D:\Projects\mp3-crashes` or the test copies. Tell the user before changing anything that writes to the save.
- The user is not a programmer: explain results plainly, send pictures (SendUserFile), and give exact steps when
  they need to test something themselves.

## Test copies of the game

| Copy | Made by | Used for |
| --- | --- | --- |
| `D:\Projects\mp3-test\copy0..copyN` (copy2 used for the select work) | `testrun.py --copy DIR --refresh` / `np_testcopy.py` | costume tests, watch.py runs |
| `D:\Projects\mp3-netplay-test\A`, `B`, ... | `np_test.py` (calls `np_testcopy.py`) | netplay pairs |

A copy is portable (`portable.txt`): its own settings, saves, mods.json and mods folder. `np_testcopy.py DEST
--mods-only` refreshes just its mods. Build outputs are NOT copied for you by watch.py: copy `build\*.nrm` (and
`*.dll`) into the copy's `mods\` yourself after building.

## Building a mod

`mods\<name>\build.ps1` (calls `tools\build_mod.ps1`). From bash:
`powershell -NoProfile -ExecutionPolicy Bypass -File build.ps1 [options]`.

## Letting the game play itself

**`tools\watch.py`**: starts a copy, sets its mods.json for the run (restores it after), takes a screenshot every
`--every` ms into `OUT\frames\NNNN.png`, logs screen (overlay) changes to `OUT\log.txt`. Example (select tests):

```
MP3TEST_SPEED=2 python -I watch.py 60 --every 100 --setup --game-dir D:\Projects\mp3-test\copy2 ^
  --only mp3_costume_swap,mp3_unlock_all,mp3_test_log,mp3_menu_bot,mp3_quick_start_watch --out D:\Projects\mp3-crashes\NAME
```

`--only a,b,c` = exactly these mods on. "game exit code 1" at the end is normal (watch.py closes the game when the
time is up). `--dump-at T1,T2` saves all N64 RAM at those seconds. np_test.py runs one watch.py per netplay seat.

Helper mods it turns on (in `mods\`):
- **quick_start** (watch build): `build.ps1 -Watch` = Quick Start with every player a computer;
  `-Watch -Setup -SetupEvent N` = straight to the setup screens after the boot logo (0 Party, 1 Duel,
  5/6 Mini-Game House). Other options in its build.ps1 (`-Save`, `-Chars`, `-Turns`, `-Direct` minigame lists).
- **menu_bot**: scripted button presses. Scripts are in `mods\menu_bot\src\script.h`, picked with
  `build.ps1 -Script N`. Steps can count frames from the screen start or from when the character select opens
  (`SEL_BEFORE` / `SEL_AFTER`, because its timing varies), and can press on any controller (port field). Add a new
  script number for new tests rather than changing an old one.
- **unlock_all**: everything unlocked.
- **test_log** (+ `native\mp3_test_log` DLL): event log and fast-forward, below.

## Fast-forward and the event log

`mp3_test_log` (mod + DLL) must be on in the copy. Environment variables:
- `MP3TEST_SPEED=K`: the game's clock runs K times faster (2-16; how it works: `speed_install` in
  `native\mp3_test_log\test_log.c`). To check that a fast run did the same as a normal one, use `testcompare.py`.
- `MP3TEST_DIR=<folder>`: write `events.jsonl` there (screens, text shown, files loaded, sounds...). Without it the
  mod does nothing.

## Batch runs and HTML reports

- **`tools\testrun.py`**: plays minigames or boards unattended and ends with one HTML report. `--speed 16
  --parallel 3` (3-4 copies at speed 16 is the best on this PC), `--record` / `--replay` / `--fake-pad` for inputs.
- **`tools\testcheck.py RUN_DIR --out REPORT_DIR`**: (re)makes the HTML report from a run's events.jsonl.
- **`tools\testcompare.py RUN_A RUN_B`**: where two runs part ways (by game frame, not clock time).
- **`tools\sweep.py`**: full check of one costume (costume-specific).

## Reading screenshots

**`tools\framesheet.py DIR START END`** (run with `py -3.13`, which has Pillow): sheets of 16 labelled frames.
- `--changed` keeps only frames where the top of the screen changed: quick to read, but it **skips small changes
  like the message box text**. Before reporting a bug from a `--changed` sheet, look at the raw frames.
- `--step N` = every Nth frame, for exact timing.

## Crashes

- **`tools\crashcatch_copy.py GAME_DIR OUT_DIR SECONDS`**: a test copy under a small debugger; reports the recomp's
  C++ exceptions (exit code 0xE06D7363) and access violations with exe addresses from the stack. Timing-sensitive
  crashes may not happen under it.
- **`tools\crashcatch.py`**: same idea for the real install, saves `rdram.bin` and registers on a crash.
- **`tools\exefunc.py EXE_OFFSET`**: which game function an exe address belongs to.
- **`tools\heapwalk.py DUMP_DIR`**: broken game heap blocks in a dump.
- **`tools\rdiff.py A.bin B.bin [--noise mods\netplay\noise.txt]`**: what differs between two RAM dumps, by name
  (heap block, data symbol, screen buffer, known noise).
- **`tools\memwatch.py`**: which screen is running in a game the user plays; saves the game state when a board starts.

Lessons that cost a day (2026-12-01, CLAUDE.md "B back-out crash"):
- The recomp ends a killed game process by throwing a C++ exception up its thread. Mod code has no unwind info, so
  if the process is inside mod code at that moment the whole game exits with 0xE06D7363 and an empty game.log.
  **Never leave a mod function waiting forever on a game process the game may kill**: return from it instead.
- A mod with a native DLL doesn't load at all without its DLL, so a black screen in a no-DLL test means nothing.
- `watch.py --help` and `crashcatch.py --help` start the game: read the docstring instead.

## Netplay's own tools (already netplay's)

`tools\np_test.py` (paired determinism test, report.txt), `tools\np_testcopy.py`, `tools\digest_cmp.py`,
`tools\rdiff.py`, `mods\netplay\noise.txt`, `docs\netplay-design.md`. The tools above add to them: menu_bot scripts to
drive menus on several controllers (the character select with 4 players: menu_bot scripts 12, 14, 16),
quick_start `-Setup` to start at setup, framesheet.py to read a seat's screenshots, crashcatch_copy.py when a seat
exits with 0xE06D7363.

## ROM readers (if you need to look inside the game)

`disasm.py NAME` (one function), `xref.py`, `callargs.py`, `romsym.py`, `flagscan.py`, `mainfs.py` (game files),
`formskel.py` / `formtex.py` / `charmodels.py` (models), `animgif.py` / `modelshot.py` (pictures). Paths to the ROM
and symbols: `tools\paths.py` (override with MP3_ROM / MP3_SYMS / MP3_DATASYMS). Output from these is ROM-derived:
never into git.
