// Test scripts for milestone 3 step 4 (with quick_start_watch -Setup -SetupEvent 0: Party Mode setup straight after
// the boot logo, one player, everyone a computer once the board starts). build.ps1 -Script N picks one:
//   1 = player 1 Toad on Wario's square; computers Mario, Luigi, Peach
//   2 = player 1 Wario; a computer Toad (on Luigi's square); computers Peach, Daisy   (Wario alongside Toad)
//   3 = player 1 Wario; computers Luigi, Toad (on Waluigi's square), Mario
//   4 = as 1, then INDIVIDUAL skill levels and (stick up between the A presses) a handicap: the setup screens that
//       show per-character pictures (Milestone 5 step 2)
// Frames count from when msetup starts (~60 a second); the character select opens at about 1470. After the picks, A
// every 150 frames goes through skill level, handicap, board, mini-games, bonuses and on to the board.
#ifndef MB_SCRIPT
#define MB_SCRIPT 1
#endif
#define AS(f) { 0x78, BTN_A, f, 4 }
#define LATER_AS \
    AS(3600), AS(3750), AS(3900), AS(4050), AS(4200), AS(4350), AS(4500), AS(4650), AS(4800), AS(4950), AS(5100), \
    AS(5250), AS(5400), AS(5550), AS(5700), AS(5850), AS(6000), AS(6150), AS(6300), AS(6450), AS(6600), AS(6750), \
    AS(6900), AS(7050), AS(7200), AS(7350), AS(7500)
static const Step SCRIPT[] = {
    AS(300), AS(450), AS(600), AS(1400),  // greeting, "1 Player and 3 Computer Characters"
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
#else
    { 0x78, STK_DOWN, 1850, 8 }, { 0x78, STK_RIGHT, 1950, 8 }, AS(2100),  // Wario
    AS(2400), { 0x78, STK_RIGHT, 2550, 8 }, AS(2700),  // computer: Luigi (cursor then moves on to Peach)
    { 0x78, BTN_Z, 2850, 4 }, { 0x78, STK_DOWN, 2950, 8 }, { 0x78, STK_RIGHT, 3050, 8 }, AS(3200),  // Toad (Waluigi's)
    { 0x78, BTN_Z, 3350, 4 }, AS(3450),  // computer: the next free square (Mario)
#endif
    LATER_AS,
};
