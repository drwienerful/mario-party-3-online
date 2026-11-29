// Test script 11 (with quick_start_watch -Setup -SetupEvent 0; one player). Character select (about frame 1470):
// Z (guest page), A on a blank square (nothing), down + right to Wario's square, A (player 1 = Toad). A closes the
// "computers" message; the COM cursor starts on the guest page: right (Luigi's square, where Toad should now be),
// A (a computer = Toad), Z (game's page), A, A (two more computers), then A every 150 frames through the next screens.
static const Step SCRIPT[] = {
    { 0x78, BTN_A, 300, 4 }, { 0x78, BTN_A, 450, 4 }, { 0x78, BTN_A, 600, 4 }, { 0x78, BTN_A, 1400, 4 },
    { 0x78, BTN_Z, 1650, 4 }, { 0x78, BTN_A, 1750, 4 },
    { 0x78, STK_DOWN, 1850, 8 }, { 0x78, STK_RIGHT, 1950, 8 }, { 0x78, BTN_A, 2100, 4 },
    { 0x78, BTN_A, 2400, 4 }, { 0x78, STK_RIGHT, 2550, 8 }, { 0x78, BTN_A, 2700, 4 },
    { 0x78, BTN_Z, 2850, 4 }, { 0x78, BTN_A, 3000, 4 }, { 0x78, BTN_A, 3150, 4 },
    { 0x78, BTN_A, 3400, 4 }, { 0x78, BTN_A, 3550, 4 }, { 0x78, BTN_A, 3700, 4 }, { 0x78, BTN_A, 3850, 4 },
    { 0x78, BTN_A, 4000, 4 }, { 0x78, BTN_A, 4150, 4 }, { 0x78, BTN_A, 4300, 4 }, { 0x78, BTN_A, 4450, 4 },
    { 0x78, BTN_A, 4600, 4 }, { 0x78, BTN_A, 4750, 4 }, { 0x78, BTN_A, 4900, 4 }, { 0x78, BTN_A, 5050, 4 },
};
