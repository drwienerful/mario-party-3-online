# Online netplay for Mario Party 3: Recompiled v0.2.18: design (Phase 0)

Status: research done 2026-11-29, **waiting on the user's choices** (section 9). Nothing is built yet.

Goal: 4 players over the internet, as little lag as possible, simple to install and join, and the host's mods
(unlock_all, costume_swap, ...) the same on every PC.

Sources read for this (all cloned to `D:\Projects\mp3-netplay-refs`, outside git; third-party code, read only):
N64ModernRuntime at `cdf5abbd` (the commit v0.2.18 pins), mario-party-engine at `74c65210` (the recomp's shared
engine patches), the recomp's own `patches/` and `us.toml`, the decomp at `00e1059e`, the game's code through
`tools/disasm.py` / `xref.py` / `callargs.py`, coop-anything (playbook + `tools/chaos`), MegaManXSNESRecomp
`docs/netplay.md`, recomp-net + recomp-net-server, mm-network-sync, gopher64 `src/netplay.rs`.

---

## 1. The short version

- **Sync: delay-based lockstep.** Every PC runs the whole game; only controller inputs cross the internet; each
  PC waits until it has everyone's input for a frame before running it. I agree with your guess, and go further:
  **rollback is not just hard here, it is close to impossible** in this recomp (section 2.3). Lockstep suits Mario
  Party well anyway: the game thinks at **30 frames a second**, so each frame of delay covers 33 ms of internet lag.
- **Connection: in layers.** (1) Direct IP / LAN first: always works, easiest to test, and with Tailscale or
  ZeroTier it already works over the internet with no extra code. (2) Then room codes with automatic hole punching
  (no port forwarding), with a relay as the fallback. Steam networking is out (section 4).
- **Netcode library: recomp-net** (MIT licence, C, written for exactly this: lockstep netplay for recompiled
  games, 2 to 8 seats, LAN, UPnP, hole punching, lobby). Our own small lockstep is the fallback if it fights us.
- **Where it runs:** a mod (`.nrm`) with a native DLL beside it, as the runtime allows (section 5).
- **Biggest risk found:** 5 places mix the CPU clock into random numbers; they must give the same numbers on every
  PC, and can (section 6). (The real-time screen-refresh counter first looked like a big risk too; checked again
  2026-11-30, it only rate-limits a cursor sound, section 6.2.)

---

## 2. Sync method

### 2.1 The two choices, in plain words

| | Delay-based lockstep | Rollback (GGPO / GGRS style) |
|---|---|---|
| What crosses the internet | Controller inputs only (a few bytes a frame) | Controller inputs only |
| What each PC does | Waits until it has every player's input for frame N, then runs frame N | Guesses the others' inputs and runs on at once; when the real input arrives and the guess was wrong, it **loads a saved copy of the whole game from a few frames back and replays** with the real inputs |
| How it feels | Your own button press shows up a fixed few frames late (the "input delay"), the same for everyone; a lag spike freezes everyone briefly | Your own presses feel instant; other players can "jump" a little on a wrong guess |
| What the game must allow | Same inputs in = same game out, on every PC (determinism) | Determinism **and** saving/loading the whole game state many times a second |
| Used by | recomp-net (delay-sync mode), most old PC strategy games | gopher64 (an emulator, which has save states), MegaManXSNESRecomp |

### 2.2 Why lockstep fits Mario Party 3

- The game's main loop (decomp `src/main.c`, `func_800354A0_main`) runs one game frame every **2** screen
  refreshes, so game logic runs at 30 per second. A delay of 2 frames is 67 ms: enough to hide a typical internet
  connection between friends in one country, and the same for all four players, so it's fair.
- Board turns are mostly waiting and menus; delay there is invisible. Minigames are short; a fixed small delay is
  something players adapt to in seconds. Mashing games don't care; timing games (Slot Synch, The Beat Goes On)
  feel it a little, equally for everyone.
- Bandwidth is tiny: 4 players x 30 frames x about 8 bytes. Any connection, even a relay, can carry it.

### 2.3 Why rollback is (nearly) impossible here

Rollback needs a save state: a copy of *everything* that decides what happens next, taken and restored in under a
millisecond. On an emulator that is easy (gopher64 does it). Here it isn't:

- RDRAM (the 8 MB of game memory) can be copied. But this recomp runs each of the game's "processes" (the small
  routines Hudson's engine runs once a frame: every board event, every minigame object) **on a native PC thread of
  its own** (mario-party-engine `docs/processes.md`, `src/process_threads.cpp`). Where each process is paused, and
  its local variables, live on those threads' PC stacks, not in RDRAM. Copying RDRAM back does not rewind them, and
  there is no way to copy a paused PC thread.
- The game's own N64 threads (audio, scheduler, file loading) are the same: their state sits in the runtime, not in
  RDRAM. The renderer (RT64) and audio keep their own state too.
- MegaManXSNESRecomp can roll back because its engine (snesrecomp) was designed for it: one frame is one function
  call that returns, with all state in emulated memory. N64Recomp games are not built that way.

So: rollback would need changes to the recomp's own engine (turning processes into something that can be copied),
far beyond a mod. Lockstep first, and very likely lockstep only. (If the recomp's authors ever change how processes
run, this can be looked at again.)

### 2.4 Making lockstep feel as good as possible

These are all standard and all in recomp-net or easy to add:

1. **Send every input several times** (each packet carries the last few frames' inputs), so one lost packet never
   causes a freeze.
2. **Pick the delay from the measured ping** at the start (and show it: "Input delay: 2 frames (67 ms)"). Allow the
   host to change it.
3. **Even out speed instead of freezing**: when one PC keeps waiting on another, the faster one slows down very
   slightly so nobody stalls (recomp-net has a scheduler for this).
4. **Later, maybe**: a bigger delay on the board and a smaller one in minigames (the delay can only change at a
   frame everyone agrees on).

Rough guide (to be measured in Phase 2; host-relayed star, so a guest's input to another guest goes through the
host):

| Players' ping to the host | Likely delay | Extra feel |
|---|---|---|
| Same house (LAN) | 1 frame | 33 ms |
| Same city, under 30 ms | 1-2 frames | 33-67 ms |
| Same country, 30-70 ms | 2-3 frames | 67-100 ms |
| Across a continent, 70-120 ms | 3-5 frames | 100-167 ms |

---

## 3. Connecting players (no server budget)

| Option | How it works | Good | Bad |
|---|---|---|---|
| **Direct IP / LAN** | Host shares IP and port; guests type it | No servers, simplest, always testable on one PC | Over the internet the host must forward a UDP port in their router (or use UPnP, below) |
| **UPnP / NAT-PMP** (automatic port forward) | The host's PC asks the router to open the port | No settings for the player when it works; recomp-net has it | Many routers have it off; useless behind CGNAT (some mobile and cheap ISPs) |
| **Tailscale / ZeroTier** (virtual LAN) | Everyone installs the app and joins the host's network; then it's "LAN" | Works through almost anything, zero code for us; free for small groups (Tailscale's free plan allows a handful of users, ZeroTier has a free tier) | Every player installs and signs in to a VPN app: not "simple to install" |
| **Room codes + hole punching (STUN/ICE)** | A small "meeting point" server swaps the players' public addresses, then the PCs talk directly. STUN servers (free public ones exist) tell each PC its public address | No port forwarding, no VPN, feels like a normal game; recomp-net does this with libjuice (MPL-2.0) | Needs a meeting-point (signaling) server; fails for a few strict NATs, which then need a relay |
| **Relay / TURN fallback** | Traffic goes through a public server | Always connects | Someone must run it; free TURN is scarce. Our traffic is tiny, so any relay will do |
| **Steam networking** | Valve relays | Excellent NAT handling | Needs our own Steam app id; app 480 "Spacewar" is a development sample only. Not for a release. **Ruled out** |

Free meeting points we could use:

- **recomp-net-server's community instance** (`netplay.retcomm.net`, the default in recomp-net): lobby, room
  hand-off, hole punching, and a UDP relay as the fallback, already used by other recomp games. Free, but run by
  someone else: it could change or go away, and it sees players' IP addresses (it has a privacy doc). The server
  code is MIT, so we (or anyone) can run our own copy later.
- **Our own free-tier server** (e.g. a Cloudflare Worker for signaling). Possible, but more to build and keep up;
  not needed for a first version.

Topology: **star through the host** (every guest talks only to the host; the host forwards inputs). Only the host
must be reachable, which makes hole punching and UPnP far more likely to work, and recomp-net's "hub" mode does
this. Cost: guest-to-guest input goes two hops. A full mesh (everyone to everyone) is lower lag but needs 6 working
connections instead of 3; possible later.

---

## 4. Prior art: what each project teaches us

| Project | What it is | What we take |
|---|---|---|
| **coop-anything** (MIT) playbook | Guides for co-op mods | Its networking guide warns that lockstep needs exact determinism and is "rarely realistic" for big modern games; that warning is about engines with floating physics and unpredictable timing. Here every PC runs the *same compiled program* on the same inputs, which is the good case, but the timing traps in section 6 are exactly its warning. Desync hunting: record digests, **bucketed digests** (hash memory in many pieces so one difference points at one piece), find the first frame they differ. Chaos tool (`tools/chaos/chaos.py`, Python, standard library only): a UDP relay that adds delay, jitter, loss, reordering, outages, scriptable and repeatable by seed: our Phase 2 fake-lag test. One PC, two instances: give each its own copy of the install. |
| **MegaManXSNESRecomp** `docs/netplay.md` (game: PolyForm Noncommercial) | Netplay in a SNES recomp, via recomp-net | Each player brings their own ROM, never sent. Matches start from a **cold boot** on every PC. The room adopts the **host's mods and options** and refuses missing or mismatched ones. Saves made online are kept apart from offline saves. Boot digest compared at start. Diagnostics file per match. |
| **recomp-net** (MIT, C11, 31k lines, updated 2026-11-27, 3 stars) | Shared netplay library for recomp games | The core we'd use: delay-sync with fixed input delay, 2-8 seats, input redundancy, LAN UDP, LAN hub (star), UPnP/NAT-PMP/STUN host port, ICE hole punching (libjuice), lobby client, hash-confirm, canonical mod-set text and **peer-to-peer mod transfer** (fits Phase 3). Its notes for N64 recomps match ours: hook the pad read, keep random numbers, timers and frame pacing identical. Young project, few users: we pin a commit. |
| **mm-network-sync** (CC0) | Majora's Mask Recompiled mod with a Rust DLL | Proof the native-library route works in this runtime: DLL exports `recomp_api_version = 1` and functions taking `(rdram, ctx)`; mod calls them through `RECOMP_IMPORT(".", ...)`. Its syncing is different (positions through a WebSocket server, not lockstep). |
| **gopher64** (GPL-3, so we read, never copy) | N64 emulator with GGRS rollback over WebRTC | Settings: up to 16 frames of prediction, desync check every 60 frames, host sends its **save file, RNG seed and clock** to everyone at the start. We'll do the same for the save and the clock. |

---

## 5. How the pieces fit in this runtime (verified)

Checked in N64ModernRuntime `librecomp/src/mods.cpp` and `mod_manifest.cpp` at `cdf5abbd`, and RecompModTool
(`RecompModTool/main.cpp`) at `81213c18`:

- `mod.toml`: `native_libraries = [{ name = "mp3_netplay", funcs = ["NetInit", "NetFrame", ...] }]`.
  RecompModTool writes it into the mod's manifest as `{ "mp3_netplay": [ ...funcs ] }`.
- The runtime loads `mp3_netplay.dll` from **the folder the `.nrm` is in** (the mods folder), with
  `LoadLibraryExW`; DLLs it depends on are searched in that folder too.
- The DLL must export `uint32_t recomp_api_version = 1` (only version 1 is accepted; missing = refused).
- Each listed function must exist in the DLL, signature `void f(uint8_t* rdram, recomp_context* ctx)`. Mod code
  declares them with `RECOMP_IMPORT(".", ...)` and calls them like normal functions.
- Quirk: the runtime clears its list of DLL exports for each library, so **one DLL per mod**.

Plan:

```
 mods folder
 ├─ mp3_netplay.nrm   game-side: hooks the controller read, the clock-seeded randoms,
 │                    saves; calls the DLL once per game frame
 └─ mp3_netplay.dll   PC-side: recomp-net (sockets, lockstep, lobby), desync digests, mod/ROM checks, logs
```

The DLL runs inside the game process and is given RDRAM, so it can hash game memory itself, fast.

---

## 6. Determinism: what must be identical, and what I found

Lockstep only works if four PCs given the same inputs end up in exactly the same state. Findings:

### 6.1 Where inputs enter (good news)

- Every game frame the main loop calls `FlushController` (0x800094E4, not decompiled; 2 calls, both in the main
  loop) then `ContDataUpdate`. `FlushController` calls `UpdateController` **as many times as there are queued pad
  reads** (the 8-slot queue the SI thread fills at each refresh), keeping the last state and OR-ing "just pressed"
  bits. How many reads are queued depends on real time, and `UpdateController`'s auto-repeat counters
  (`D_800ABF86_main`) step once per read, so **even with identical controllers the derived values can differ**.
- Fix: patch `FlushController` (nothing else patches it; the recomp doesn't) so that in netplay it drains the real
  queue only to learn *this* PC's controller, swaps in the four agreed pads for this frame, and runs the
  `UpdateController` maths **exactly once**. `ContDataUpdate` after it is plain arithmetic on those values. One
  clean point, once a frame, on the main thread. (menu_bot's `UpdateController` hook shows injection works.)
- Each PC's player uses their own controller 1; the DLL maps it to their seat (port 1-4).

### 6.2 The refresh counter (corrected 2026-11-30: nearly harmless)

- `D_800D2094_main` counts screen refreshes (60 a second, real time), so it differs between PCs.
- Phase 0 said 188 functions read it. **Wrong**: `xref.py` also matched anything up to 0x40 bytes past an address
  (the stick arrays next to it). With `xref.py --exact`: 7 functions. 4 are the scheduler, graphics wait and main
  loop (timing, not game logic). The other 3 (`func_80105A8C_koopa`, `func_800DD9A0_name_81`,
  `MBMgCallCursorFXPlay`) are one routine: play the cursor sound 0x104 unless it played very recently, then note the
  counter. That can change whether a click sound plays, never gameplay.
- So: no fix needed for sync. The digest checker will see the noted counter differ (one word in each of those
  overlays' data); if it gets in the way, patch those 3 to use the game-frame count.

### 6.3 Random numbers

- `rand8` (0x8000B16C) is a plain formula on `rnd_seed` (0x80097650): deterministic if every PC runs the same
  frames with the same inputs.
- **5 private random helpers seed themselves from the CPU clock** (`osGetCount`) when their seed is 0:
  `func_800E5D40_minigame`, `func_8010610C_msetup`, `func_80111B34_opening`, `func_80105F48_staff`,
  `func_80105F7C_storyresult` (same code each: `rand8() ^ osGetCount() ^ 0xD826BC89`). Fix: patch those five to use
  a value from the frame counter instead. (`osGetTime` is only read by the profiler and `osContInit`: harmless.)

### 6.4 Other risks (to watch with the desync checker)

| Risk | Why | Plan |
|---|---|---|
| Skipped frames | The main loop skips a game frame when 3 frames are still waiting for the GPU (`D_800A12A0_main`). | Harmless for lockstep: a skipped frame isn't run anywhere, the slow PC just runs late and the others wait. |
| Board background loading | The recomp loads board map tiles on background threads, and its widescreen patch loads **more tiles at wider windows**, taking heap memory at times that depend on real time. | Probably changes only memory layout, not gameplay. Make the desync checker hash game state, not raw heap; if it does matter, require the same aspect ratio setting. |
| Audio timing | Sound runs on its own thread in real time. If game logic waits for a sound to finish, frame timing would differ. | Unknown; the desync checker will show it. Fix per case. |
| Save file | Unlocks, board/minigame availability and game settings live in the save (EEPROM). | Host sends its save at the start; guests run the match on that copy and **never write it over their own** (gopher64 and MMX do the same). |
| Game options | "Board Movement" and "Map Scrolling" (General tab) change how fast players walk: game logic. | Host's values sent and used; refused if a guest can't apply them. |
| Mods and mod options | A different mod or build = different game. | Phase 3: exact match of mod list, versions, file hashes and mod config. `menu_bot` must be off. |
| Starting point | Menus before the match change `rnd_seed`. | Every match starts from a cold boot with lockstep from the first frame (as MMX does). |
| Floating point | Same compiled exe on every PC; the game uses its own recompiled maths library. | Low risk on 64-bit Windows; watched by the checker. |
| Game version | Different recomp builds = different code. | Compare the exe's SHA-256 and game version as well as the ROM hash. The runtime already refuses any ROM but the US one (XXH3 `39f865d6ec68e629`), so a wrong ROM mostly can't happen, but we still check. |

### 6.5 The desync checker (Phase 1)

- In the DLL, after every game frame: hash RDRAM in 256 pieces of 32 KB (fast: well under a millisecond), plus
  named pieces (players `GwPlayer`, `GwSystem`, `GwCommon`, `rnd_seed`, current screen). Every PC logs its digests;
  peers exchange them every second.
- First pass on one PC: two instances, same inputs; pieces that differ *without* any visible difference
  (framebuffers, audio buffers, maybe heap) go on an ignore list; the rest must match.
- On a mismatch: log the frame, the piece, the screen; save both RDRAMs (`D:\Projects\mp3-crashes`, never git).
  coop-anything's rule: prove the checker can fail (change one byte on purpose, it must catch it).
- Lockstep can't repair a desync (no save states). Later idea: resume from the game's own board save (what "save and
  quit" writes) to restart a broken match, or to let a dropped player back in.

---

## 7. Phases, as planned (for reference; only Phase 0 is done)

1. **Local proof**: two instances on one PC, each a full copy of the game folder with `portable.txt` (so each
   keeps its own saves and mods.json). Order: (a) refresh counter + clock-seeded randoms fixed, checked by running
   one instance twice with menu_bot inputs and comparing digests; (b) the DLL and the `FlushController` patch; (c)
   two instances, P2's controller drives port 2 on both, a full board turn and one minigame in sync; (d) 4 ports.
   Hands-free with `watch.py`, `--boot`, quick_start and menu_bot.
2. **Internet**: the chosen connection; chaos relay for fake lag; delay shown in frames.
3. **Mod and ROM sync**: host sends mod list (id, version, SHA-256 of each `.nrm` and `.dll`), mod options, game
   options, exe and ROM hash. Wrong ROM/version refused in plain words. Missing mods: list with names, sizes and
   hashes, "only accept from people you trust", consent, download, verify, enable in mods.json. Never auto-install a
   DLL.
4. **Easy install**: one-click installer/launcher: Host, or Join with a room code.

Disconnects (any phase): everyone freezes with a message; after a timeout the match ends. Later idea: hand a
dropped player's seat to a computer player at an agreed frame.

---

## 8. What I could not check yet

- Whether recomp-net builds cleanly in our Windows toolchain (it has Windows code paths; not built yet).
- How the community lobby server behaves under 4 players for our game (it is used by other recomp games).
- Whether audio or tile loading actually affects game logic (the desync checker will tell).
- Whether hooks on functions the recomp patches (`HuPrcCall`) work; the plan above avoids needing them.

---

## 9. Your choices

1. **Sync method.** Recommended: **lockstep**, and drop rollback from the plan (section 2.3).
2. **Connection.** Recommended: **direct IP/LAN first (works with Tailscale/ZeroTier for the first internet
   tests), then room codes through recomp-net's lobby and hole punching, with its relay as the fallback**, using the
   community server at first and our own copy only if needed. Alternatives: direct IP only (simplest, players forward
   a port or use Tailscale), or our own free-tier signaling server from the start.
3. **Netcode library.** Recommended: **recomp-net** (pinned commit), with our own small lockstep as plan B.
4. **Topology.** Recommended: **star through the host** first; mesh only if lag between guests turns out to matter.
5. **Where the code lives.** Recommended: in this repo (`mp3-mods/mods/netplay` + `mp3-mods/native/mp3_netplay`), so
   it shares the symbols, build script and test tools. A separate repo is also fine.
