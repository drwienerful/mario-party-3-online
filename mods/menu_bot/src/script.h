// Test scripts for milestone 3 step 4 (with quick_start_watch -Setup -SetupEvent 0: Party Mode setup straight after
// the boot logo, one player, everyone a computer once the board starts). build.ps1 -Script N picks one:
//   1 = player 1 Toad on Wario's square; computers Mario, Luigi, Peach
//   2 = player 1 Wario; a computer Toad (on Luigi's square); computers Peach, Daisy   (Wario alongside Toad)
//   3 = player 1 Wario; computers Luigi, Toad (on Waluigi's square), Mario
//   5 = Duel (msetup event 1), 6 = Mini-Game House (event 5): counted from the select screen; player 1 Toad on
//       Wario's square, computers from the game's page
//   7 = from boot, A every 150 frames through title, file select, mode select (resume test, part 5)
//   9 = A every 150 frames on any msetup screen (exploring the other setup modes, part 5)
//   11 = select-screen catalogue, one player; 12 = the same with four players (Step.port picks the controller)
//   13, 14 = the costume squares of their own (select brief step 2), one player / four players
//   15, 16 = the costume pages (select brief step 4), one player / four players
//   4 = as 1, then INDIVIDUAL skill levels and (stick up between the A presses) a handicap: the setup screens that
//       show per-character pictures (Milestone 5 step 2)
// Frames count from when msetup starts (~60 a second); the character select opens at about 1470. After the picks, A
// every 150 frames goes through skill level, handicap, board, mini-games, bonuses and on to the board.
#ifndef MB_SCRIPT
#define MB_SCRIPT 1
#endif
#define AS(f) { 0x78, BTN_A, f, 4 }
#define MG_AS(f) { 0x69, BTN_A, f, 4 }
#define BA(f) { SEL_BEFORE, BTN_A, f, 4 }
#define SA(f) { SEL_AFTER, BTN_A, f, 4 }
#define BOOT_A(f) { -1, BTN_A, f, 4 }
#define LATER_AS \
    AS(3600), AS(3750), AS(3900), AS(4050), AS(4200), AS(4350), AS(4500), AS(4650), AS(4800), AS(4950), AS(5100), \
    AS(5250), AS(5400), AS(5550), AS(5700), AS(5850), AS(6000), AS(6150), AS(6300), AS(6450), AS(6600), AS(6750), \
    AS(6900), AS(7050), AS(7200), AS(7350), AS(7500)
static const Step SCRIPT[] = {
#if MB_SCRIPT != 5 && MB_SCRIPT != 6 && MB_SCRIPT != 7 && MB_SCRIPT < 18 || MB_SCRIPT == 21 || MB_SCRIPT == 22
    AS(300), AS(450), AS(600), AS(1400),  // greeting, "1 Player and 3 Computer Characters"
#endif
#if MB_SCRIPT == 1
    { 0x78, BTN_Z, 1650, 4 }, { 0x78, STK_DOWN, 1850, 8 }, { 0x78, STK_RIGHT, 1950, 8 }, AS(2100),  // Toad
    AS(2400), { 0x78, BTN_Z, 2550, 4 }, AS(2700), AS(2850), AS(3000),  // computers: Mario, Luigi, Peach
#elif MB_SCRIPT == 2
    { 0x78, STK_DOWN, 1850, 8 }, { 0x78, STK_RIGHT, 1950, 8 }, AS(2100),  // Wario
    AS(2400), { 0x78, BTN_Z, 2550, 4 }, { 0x78, STK_RIGHT, 2650, 8 }, AS(2800),  // computer: Toad (Luigi's square)
    { 0x78, BTN_Z, 2950, 4 }, AS(3100), AS(3250),  // computers: Peach, Daisy
#elif MB_SCRIPT == 4
    { 0x78, BTN_Z, 1650, 4 }, { 0x78, STK_DOWN, 1850, 8 }, { 0x78, STK_RIGHT, 1950, 8 }, AS(2100),  // Toad
    AS(2400), { 0x78, BTN_Z, 2550, 4 }, AS(2700), AS(2850), AS(3000),  // computers: Mario, Luigi, Peach
    { 0x78, STK_DOWN, 3680, 8 },  // INDIVIDUAL (after the A at 3600 ends the message)
    { 0x78, STK_UP, 4125, 8 }, { 0x78, STK_UP, 4275, 8 }, { 0x78, STK_UP, 4425, 8 }, { 0x78, STK_UP, 4575, 8 },
    { 0x78, STK_UP, 4725, 8 },  // "use a handicap?": Yes (whichever A it falls before)
#elif MB_SCRIPT == 5 || MB_SCRIPT == 6
    // Duel (msetup event 1) or Mini-Game House (event 5): A every 150 frames until the select opens, then counted
    // from the select (its timing varies): Toad on Wario's square for player 1, then the game's page for the
    // computers (script 6: three computer picks), then A every 150 frames.
    BA(300), BA(450), BA(600), BA(750), BA(900), BA(1050), BA(1200), BA(1350), BA(1500), BA(1650), BA(1800), BA(1950),
    BA(2100), BA(2250), BA(2400), BA(2550), BA(2700), BA(2850), BA(3000),
    { SEL_AFTER, BTN_Z, 250, 4 }, { SEL_AFTER, STK_DOWN, 400, 8 }, { SEL_AFTER, STK_RIGHT, 500, 8 }, SA(650),  // Toad
    SA(800), { SEL_AFTER, BTN_Z, 950, 4 }, SA(1100), SA(1250), SA(1400), SA(1550), SA(1700), SA(1850), SA(2000),
    SA(2150), SA(2300), SA(2450), SA(2600), SA(2750), SA(2900), SA(3050), SA(3200), SA(3350), SA(3500), SA(3650),
    SA(3800), SA(3950), SA(4100), SA(4250), SA(4400), SA(4550), SA(4700), SA(4850), SA(5000),
#elif MB_SCRIPT == 7
    // Resume test (part 5): from boot, Start then A every 150 frames (title, file select, mode select).
    { -1, BTN_START, 600, 4 }, { -1, BTN_A, 750, 4 }, { -1, BTN_START, 900, 4 }, { -1, BTN_A, 1050, 4 },
    { -1, BTN_START, 1200, 4 }, { -1, BTN_A, 1350, 4 }, { -1, BTN_START, 1500, 4 }, { -1, BTN_A, 1650, 4 },
    { -1, BTN_START, 1800, 4 }, { -1, BTN_A, 1950, 4 }, { -1, BTN_START, 2100, 4 }, { -1, BTN_A, 2250, 4 },
    { -1, BTN_START, 2400, 4 }, { -1, BTN_A, 2550, 4 }, { -1, BTN_START, 2700, 4 }, { -1, BTN_A, 2850, 4 },
    { -1, BTN_START, 3000, 4 }, { -1, BTN_A, 3150, 4 }, { -1, BTN_START, 3300, 4 }, { -1, BTN_A, 3450, 4 },
    { -1, BTN_START, 3600, 4 }, { -1, BTN_A, 3750, 4 }, { -1, BTN_START, 3900, 4 }, { -1, BTN_A, 4050, 4 },
    { -1, BTN_START, 4200, 4 }, { -1, BTN_A, 4350, 4 }, { -1, BTN_START, 4500, 4 }, { -1, BTN_A, 4650, 4 },
    { -1, BTN_START, 4800, 4 }, { -1, BTN_A, 4950, 4 }, { -1, BTN_START, 5100, 4 }, { -1, BTN_A, 5250, 4 },
    { -1, BTN_START, 5400, 4 }, { -1, BTN_A, 5550, 4 }, { -1, BTN_START, 5700, 4 }, { -1, BTN_A, 5850, 4 },
    { -1, BTN_START, 6000, 4 }, { -1, BTN_A, 6150, 4 }, { -1, BTN_START, 6300, 4 }, { -1, BTN_A, 6450, 4 },
    { -1, BTN_START, 6600, 4 }, { -1, BTN_A, 6750, 4 }, { -1, BTN_START, 6900, 4 }, { -1, BTN_A, 7050, 4 },
    { -1, BTN_START, 7200, 4 }, { -1, BTN_A, 7350, 4 }, { -1, BTN_START, 7500, 4 }, { -1, BTN_A, 7650, 4 },
    { -1, BTN_START, 7800, 4 }, { -1, BTN_A, 7950, 4 }, { -1, BTN_START, 8100, 4 }, { -1, BTN_A, 8250, 4 },
    { -1, BTN_START, 8400, 4 }, { -1, BTN_A, 8550, 4 }, { -1, BTN_START, 8700, 4 }, { -1, BTN_A, 8850, 4 },
    { -1, BTN_START, 9000, 4 }, { -1, BTN_A, 9150, 4 }, { -1, BTN_START, 9300, 4 }, { -1, BTN_A, 9450, 4 },
    { -1, BTN_START, 9600, 4 }, { -1, BTN_A, 9750, 4 }, { -1, BTN_START, 9900, 4 }, { -1, BTN_A, 10050, 4 },
    { -1, BTN_START, 10200, 4 }, { -1, BTN_A, 10350, 4 }, { -1, BTN_START, 10500, 4 }, { -1, BTN_A, 10650, 4 },
    { -1, BTN_START, 10800, 4 }, { -1, BTN_A, 10950, 4 }, { -1, BTN_START, 11100, 4 }, { -1, BTN_A, 11250, 4 },
    { -1, BTN_START, 11400, 4 }, { -1, BTN_A, 11550, 4 }, { -1, BTN_START, 11700, 4 }, { -1, BTN_A, 11850, 4 },
    { -1, BTN_START, 12000, 4 }, { -1, BTN_A, 12150, 4 }, { -1, BTN_START, 12300, 4 }, { -1, BTN_A, 12450, 4 },
    { -1, BTN_START, 12600, 4 }, { -1, BTN_A, 12750, 4 }, { -1, BTN_START, 12900, 4 }, { -1, BTN_A, 13050, 4 },
    { -1, BTN_START, 13200, 4 }, { -1, BTN_A, 13350, 4 }, { -1, BTN_START, 13500, 4 }, { -1, BTN_A, 13650, 4 },
    { -1, BTN_START, 13800, 4 }, { -1, BTN_A, 13950, 4 }, { -1, BTN_START, 14100, 4 }, { -1, BTN_A, 14250, 4 },
    { -1, BTN_START, 14400, 4 }, { -1, BTN_A, 14550, 4 }, { -1, BTN_START, 14700, 4 }, { -1, BTN_A, 14850, 4 },
    { -1, BTN_START, 15000, 4 }, { -1, BTN_A, 15150, 4 }, { -1, BTN_START, 15300, 4 }, { -1, BTN_A, 15450, 4 },
#elif MB_SCRIPT == 10
    // Koopa Kid step 4: player 1 Wario; the guest page (Toad on Luigi's square, Koopa Kid on Waluigi's), the cursor
    // rests on each so its description shows, then picks the second; back for Peach and Daisy.
    { 0x78, STK_DOWN, 1850, 8 }, { 0x78, STK_RIGHT, 1950, 8 }, AS(2100),  // Wario
    // Grid: top Mario Luigi Peach Daisy, bottom Yoshi Wario DK Waluigi. Toad (Luigi's square), then right, right,
    // down to Koopa Kid (Waluigi's square), a rest for his description, A at 3550; LATER_AS picks the rest.
    AS(2400), { 0x78, BTN_Z, 2550, 4 }, { 0x78, STK_RIGHT, 2650, 8 }, { 0x78, STK_RIGHT, 2950, 8 },
    { 0x78, STK_RIGHT, 3050, 8 }, { 0x78, STK_DOWN, 3150, 8 }, AS(3550),
#elif MB_SCRIPT == 11
    // Select-screen catalogue, one player (2026-12-01). Counted from the select opening. Player 1: Z to the guest
    // page, A on a blank square, down/right to Toad (Wario's square), up to Koopa Kid (Luigi's) and back, pick Toad,
    // B, pick again, Z twice to see both pages; then A for the computer picks: right x4 (wrapping?), Z, up, picks.
    { SEL_AFTER, BTN_Z, 180, 4 }, SA(300), { SEL_AFTER, STK_DOWN, 420, 8 }, { SEL_AFTER, STK_RIGHT, 540, 8 },
    { SEL_AFTER, STK_UP, 660, 8 }, { SEL_AFTER, STK_DOWN, 780, 8 }, SA(900), { SEL_AFTER, BTN_B, 1050, 4 }, SA(1200),
    { SEL_AFTER, BTN_Z, 1350, 4 }, { SEL_AFTER, BTN_Z, 1500, 4 }, { SEL_AFTER, BTN_Z, 1650, 4 }, SA(1800),
    { SEL_AFTER, STK_RIGHT, 1950, 8 }, { SEL_AFTER, STK_RIGHT, 2050, 8 }, { SEL_AFTER, STK_RIGHT, 2150, 8 },
    { SEL_AFTER, STK_RIGHT, 2250, 8 }, { SEL_AFTER, STK_LEFT, 2350, 8 }, { SEL_AFTER, STK_UP, 2450, 8 },
    { SEL_AFTER, BTN_Z, 2600, 4 }, { SEL_AFTER, STK_UP, 2750, 8 }, SA(2900), { SEL_AFTER, BTN_Z, 3050, 4 }, SA(3200),
    { SEL_AFTER, BTN_B, 3350, 4 }, SA(3500), SA(3650), SA(3800), SA(3950), SA(4100), SA(4250), SA(4400), SA(4550),
    SA(4700), SA(4850), SA(5000), SA(5150), SA(5300), SA(5450),
#elif MB_SCRIPT == 12
    // Select-screen catalogue, four players (2026-12-01): stick right three times on "how many will play", then all
    // four cursors at once (counted from the select opening). P1: Z, Toad (Wario's square). P2: Koopa Kid (Luigi's
    // square on the guest page). P3: Z back, tries Wario's square, then DK. P4: Peach. P1: B, picks Toad again.
    { 0x78, STK_RIGHT, 1100, 8 }, { 0x78, STK_RIGHT, 1200, 8 }, { 0x78, STK_RIGHT, 1300, 8 },
    { SEL_AFTER, BTN_Z, 150, 4, 0 }, { SEL_AFTER, STK_DOWN, 300, 8, 0 }, { SEL_AFTER, STK_RIGHT, 400, 8, 0 },
    { SEL_AFTER, BTN_A, 500, 4, 0 },
    { SEL_AFTER, STK_RIGHT, 300, 8, 1 }, { SEL_AFTER, BTN_A, 600, 4, 1 },
    { SEL_AFTER, BTN_Z, 700, 4, 2 }, { SEL_AFTER, STK_DOWN, 800, 8, 2 }, { SEL_AFTER, STK_RIGHT, 900, 8, 2 },
    { SEL_AFTER, BTN_A, 1000, 4, 2 }, { SEL_AFTER, STK_RIGHT, 1100, 8, 2 }, { SEL_AFTER, BTN_A, 1200, 4, 2 },
    { SEL_AFTER, STK_RIGHT, 800, 8, 3 }, { SEL_AFTER, STK_RIGHT, 900, 8, 3 }, { SEL_AFTER, BTN_A, 1000, 4, 3 },
    { SEL_AFTER, BTN_B, 1400, 4, 0 }, { SEL_AFTER, BTN_Z, 1550, 4, 0 }, { SEL_AFTER, BTN_A, 1700, 4, 0 },
    SA(1900), SA(2050), SA(2200), SA(2350), SA(2500), SA(2650), SA(2800), SA(2950), SA(3100), SA(3250), SA(3400),
    SA(3550), SA(3700), SA(3850), SA(4000),
#elif MB_SCRIPT == 13
    // Step 2 test, one player (2026-12-01). Counted from the select opening. Player 1: Z, Toad. Computers: Z back,
    // Wario, Luigi (Koopa Kid and Waluigi should now be greyed: one base left, Toad needs it), A on nothing, B (undo
    // Luigi), Z, Koopa Kid (Luigi and Waluigi greyed now), Z, Peach. Lent: Toad -> Luigi, Koopa Kid -> Waluigi.
    { SEL_AFTER, BTN_Z, 150, 4 }, SA(300), SA(450), { SEL_AFTER, BTN_Z, 600, 4 }, { SEL_AFTER, STK_DOWN, 700, 8 },
    { SEL_AFTER, STK_RIGHT, 800, 8 }, SA(900), { SEL_AFTER, STK_UP, 1000, 8 }, { SEL_AFTER, STK_LEFT, 1100, 8 },
    SA(1200), { SEL_AFTER, BTN_Z, 1350, 4 }, { SEL_AFTER, STK_LEFT, 1450, 8 }, SA(1550), { SEL_AFTER, BTN_Z, 1700, 4 },
    { SEL_AFTER, BTN_B, 1850, 4 }, { SEL_AFTER, BTN_Z, 2000, 4 }, { SEL_AFTER, STK_LEFT, 2100, 8 }, SA(2200),
    { SEL_AFTER, BTN_Z, 2350, 4 }, { SEL_AFTER, STK_RIGHT, 2450, 8 }, SA(2550),
    SA(2750), SA(2900), SA(3050), SA(3200), SA(3350), SA(3500), SA(3650), SA(3800), SA(3950), SA(4100),
#elif MB_SCRIPT == 14
    // Step 2 test, four players (2026-12-01). P1: Z, Toad. P2: Koopa Kid (on his square at the start). P3: Z back,
    // down, left, Wario (Luigi and Waluigi greyed now). P4: down (Waluigi is greyed: should not go there), A. P1: B,
    // Z, Toad again. Lent: Toad -> Luigi, Koopa Kid -> Waluigi.
    { 0x78, STK_RIGHT, 1100, 8 }, { 0x78, STK_RIGHT, 1200, 8 }, { 0x78, STK_RIGHT, 1300, 8 },
    { SEL_AFTER, BTN_Z, 150, 4, 0 }, { SEL_AFTER, BTN_A, 300, 4, 0 }, { SEL_AFTER, BTN_A, 450, 4, 1 },
    { SEL_AFTER, BTN_Z, 600, 4, 2 }, { SEL_AFTER, STK_DOWN, 700, 8, 2 }, { SEL_AFTER, STK_LEFT, 800, 8, 2 },
    { SEL_AFTER, BTN_A, 900, 4, 2 }, { SEL_AFTER, STK_DOWN, 1050, 8, 3 }, { SEL_AFTER, BTN_A, 1750, 4, 3 },
    { SEL_AFTER, BTN_B, 1300, 4, 0 }, { SEL_AFTER, BTN_Z, 1450, 4, 0 }, { SEL_AFTER, BTN_A, 1600, 4, 0 },
    SA(1950), SA(2100), SA(2250), SA(2400), SA(2550), SA(2700), SA(2850), SA(3000), SA(3150), SA(3300),
    SA(3450),
#elif MB_SCRIPT == 15
    // Step 4 pages, one player (2026-12-01). Counted from the select opening. Player 1: right x3 to Daisy, right again
    // (past the edge: page 2, comes in on Toad), A. A for the host's text. Computers (start on Koopa Kid, the free
    // one): L (page 1), R (page 2), Z (page 1), left to Mario, left past the edge (page 2 from the right: Koopa Kid),
    // A (nothing free left on page 2: turns to page 1 by itself), A, A.
    { SEL_AFTER, STK_RIGHT, 150, 8 }, { SEL_AFTER, STK_RIGHT, 250, 8 }, { SEL_AFTER, STK_RIGHT, 350, 8 },
    { SEL_AFTER, STK_RIGHT, 450, 8 }, SA(600), SA(800),
    { SEL_AFTER, 0x0020, 1050, 4 }, { SEL_AFTER, 0x0010, 1200, 4 }, { SEL_AFTER, BTN_Z, 1350, 4 },
    { SEL_AFTER, STK_LEFT, 1500, 8 }, { SEL_AFTER, STK_LEFT, 1600, 8 }, SA(1750), SA(1900), SA(2050),
    SA(2250), SA(2400), SA(2550), SA(2700), SA(2850), SA(3000), SA(3150), SA(3300), SA(3450), SA(3600), SA(3750),
#elif MB_SCRIPT == 16
    // Step 4 pages, four players (2026-12-01). P4: right past the edge (page 2, Toad), A. P2: Z (page 1). P1: L
    // (page 2), A. P3: Z (page 1), A. P2: A.
    { 0x78, STK_RIGHT, 1100, 8 }, { 0x78, STK_RIGHT, 1200, 8 }, { 0x78, STK_RIGHT, 1300, 8 },
    { SEL_AFTER, STK_RIGHT, 300, 8, 3 }, { SEL_AFTER, BTN_A, 450, 4, 3 }, { SEL_AFTER, BTN_Z, 600, 4, 1 },
    { SEL_AFTER, 0x0020, 750, 4, 0 }, { SEL_AFTER, BTN_A, 900, 4, 0 }, { SEL_AFTER, BTN_Z, 1050, 4, 2 },
    { SEL_AFTER, BTN_A, 1200, 4, 2 }, { SEL_AFTER, BTN_A, 1350, 4, 1 },
    SA(1950), SA(2100), SA(2250), SA(2400), SA(2550), SA(2700), SA(2850), SA(3000), SA(3150), SA(3300), SA(3450),
#elif MB_SCRIPT == 17
    // Step 4: backing out (2026-12-01). One player: right x4 (page 2), left (page 1), B (back to "how many will
    // play"), then A every 150 frames (in again, Mario, computers, on to the board).
    { SEL_AFTER, STK_RIGHT, 150, 8 }, { SEL_AFTER, STK_RIGHT, 220, 8 }, { SEL_AFTER, STK_RIGHT, 290, 8 },
    { SEL_AFTER, STK_RIGHT, 360, 8 }, { SEL_AFTER, STK_LEFT, 500, 8 }, { SEL_AFTER, BTN_B, 650, 4 },
    SA(900), SA(1050), SA(1200), SA(1350), SA(1500), SA(1650), SA(1800), SA(1950), SA(2100), SA(2250), SA(2400),
#elif MB_SCRIPT == 18 || MB_SCRIPT == 19 || MB_SCRIPT == 20
    // Step 5 (2026-12-02): Duel (msetup event 1) / Mini-Game House (event 5) / Mini-Game House event 6, with pages.
    // A every 150 frames until the select opens; then counted from the select: player 1 right x4 (past the edge:
    // page 2, Toad), A; the computer: R (page 2 / or turns), A; then A every 150 frames (and Start on the rules).
    BA(300), BA(450), BA(600), BA(750), BA(900), BA(1050), BA(1200), BA(1350), BA(1500), BA(1650), BA(1800), BA(1950),
    BA(2100), BA(2250), BA(2400), BA(2550), BA(2700), BA(2850), BA(3000),
    { SEL_AFTER, STK_RIGHT, 150, 8 }, { SEL_AFTER, STK_RIGHT, 250, 8 }, { SEL_AFTER, STK_RIGHT, 350, 8 },
    { SEL_AFTER, STK_RIGHT, 450, 8 }, SA(600), SA(800), { SEL_AFTER, 0x0010, 1000, 4 }, SA(1150),
    SA(1300), SA(1450), SA(1600), SA(1750), SA(1900), SA(2050), SA(2200), SA(2350), SA(2500), SA(2650), SA(2800),
    SA(2950), SA(3100), SA(3250), SA(3400), SA(3550), SA(3700), SA(3850), SA(4000),
#elif MB_SCRIPT == 21
    // Step 5 pick/undo orders, one player (2026-12-02). Player 1: right x4 (page 2, Toad), right (Koopa Kid), A, B
    // (undo), left (Toad), A. Host text A. Computers: L (page 1), A (first free), right, A, B (undo), R (page 2:
    // Koopa Kid), A, A (page turns by itself: page 1), A.
    { SEL_AFTER, STK_RIGHT, 150, 8 }, { SEL_AFTER, STK_RIGHT, 250, 8 }, { SEL_AFTER, STK_RIGHT, 350, 8 },
    { SEL_AFTER, STK_RIGHT, 450, 8 }, { SEL_AFTER, STK_RIGHT, 550, 8 }, SA(650), { SEL_AFTER, BTN_B, 800, 4 },
    { SEL_AFTER, STK_LEFT, 900, 8 }, SA(1000), SA(1200),
    { SEL_AFTER, 0x0020, 1400, 4 }, SA(1550), { SEL_AFTER, STK_RIGHT, 1650, 8 }, SA(1750),
    { SEL_AFTER, BTN_B, 1900, 4 }, { SEL_AFTER, 0x0010, 2050, 4 }, SA(2200), SA(2400), SA(2600),
    SA(2800), SA(2950), SA(3100), SA(3250), SA(3400), SA(3550), SA(3700), SA(3850), SA(4000), SA(4150),
#elif MB_SCRIPT == 22
    // Step 5 undo, one player, slow (2026-12-02). Player 1: A (Mario). Host text A. Computers: A (first free), B (undo
    // it), R (page 2), A (Toad), B (undo Toad), A (Toad again), L (page 1), B (undo Toad while page 2 is away), Z (page
    // 2: Toad free again?), A (Toad), A (Koopa Kid: page 2 full, turns to page 1), A (first free there).
    SA(300), SA(500), SA(900), { SEL_AFTER, BTN_B, 1200, 4 }, { SEL_AFTER, 0x0010, 1500, 4 }, SA(1800),
    { SEL_AFTER, BTN_B, 2100, 4 }, SA(2400), { SEL_AFTER, 0x0020, 2700, 4 }, { SEL_AFTER, BTN_B, 3000, 4 },
    { SEL_AFTER, BTN_Z, 3300, 4 }, SA(3600), SA(3900), SA(4200),
    SA(4500), SA(4650), SA(4800), SA(4950), SA(5100), SA(5250), SA(5400), SA(5550), SA(5700), SA(5850), SA(6000),
#elif MB_SCRIPT == 9
    // Exploring the other setup modes (Toad's remaining work, part 5): A every 150 frames on whatever msetup shows.
    AS(1550), AS(1700), AS(1850), AS(2000), AS(2150), AS(2300), AS(2450), AS(2600), AS(2750), AS(2900), AS(3050),
    AS(3200), AS(3350), AS(3500),
#else
    { 0x78, STK_DOWN, 1850, 8 }, { 0x78, STK_RIGHT, 1950, 8 }, AS(2100),  // Wario
    AS(2400), { 0x78, STK_RIGHT, 2550, 8 }, AS(2700),  // computer: Luigi (cursor then moves on to Peach)
    { 0x78, BTN_Z, 2850, 4 }, { 0x78, STK_DOWN, 2950, 8 }, { 0x78, STK_RIGHT, 3050, 8 }, AS(3200),  // Toad (Waluigi's)
    { 0x78, BTN_Z, 3350, 4 }, AS(3450),  // computer: the next free square (Mario)
#endif
#if MB_SCRIPT != 5 && MB_SCRIPT != 6 && MB_SCRIPT != 7 && MB_SCRIPT != 11 && MB_SCRIPT != 12 && MB_SCRIPT != 13 && MB_SCRIPT != 14 && MB_SCRIPT != 15 && MB_SCRIPT != 16 && MB_SCRIPT < 15
    LATER_AS,
#endif
#if MB_SCRIPT == 1 || MB_SCRIPT == 6 || MB_SCRIPT == 19 || MB_SCRIPT == 20
    // Mini-Game House (msetup event 5/6 goes on to mgmode, 0x69): A every 150 frames there too (part 5).
    MG_AS(300), MG_AS(450), MG_AS(600), MG_AS(750), MG_AS(900), MG_AS(1050), MG_AS(1200), MG_AS(1350), MG_AS(1500),
    MG_AS(1650), MG_AS(1800), MG_AS(1950), MG_AS(2100), MG_AS(2250), MG_AS(2400), MG_AS(2550), MG_AS(2700),
#endif
#if MB_SCRIPT == 6 || MB_SCRIPT == 19 || MB_SCRIPT == 20
    // Its rules screen (inst, 0x70) starts the mini-game with Start.
    { 0x70, BTN_START, 300, 4 }, { 0x70, BTN_START, 450, 4 }, { 0x70, BTN_START, 600, 4 }, { 0x70, BTN_START, 750, 4 },
#endif
};
