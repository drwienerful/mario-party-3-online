// Exploration script 9 (with quick_start_watch -Setup -SetupEvent 0: Party Mode setup straight after the boot logo).
// A through the greeting, A on "1 Player and 3 Computer Characters", then on the character select (about frame 1470):
// stick right three times (Mario -> Luigi -> Peach -> Daisy), down (-> Waluigi), Z, then A every 150 frames.
static const Step SCRIPT[] = {
    { 0x78, BTN_A, 300, 4 }, { 0x78, BTN_A, 450, 4 }, { 0x78, BTN_A, 600, 4 }, { 0x78, BTN_A, 1400, 4 },
    { 0x78, STK_RIGHT, 1700, 8 }, { 0x78, STK_RIGHT, 1800, 8 }, { 0x78, STK_RIGHT, 1900, 8 },
    { 0x78, STK_DOWN, 2000, 8 }, { 0x78, BTN_Z, 2100, 4 },
    { 0x78, BTN_A, 2250, 4 }, { 0x78, BTN_A, 2400, 4 }, { 0x78, BTN_A, 2550, 4 }, { 0x78, BTN_A, 2700, 4 },
    { 0x78, BTN_A, 2850, 4 }, { 0x78, BTN_A, 3000, 4 }, { 0x78, BTN_A, 3150, 4 }, { 0x78, BTN_A, 3300, 4 },
};
