// qbert_dips.h -- the settings page's table (lib/dips). Port 0 is MAME's
// DIP switches, made by tools/mkdips.py from MAME 0.288's qbert (Q*bert
// (US set 1)). Ports 1 and 2 are the game's NVRAM options, added by hand:
// running the command again drops them, so put them back after.
// Its ports: 0 DSW; 1 and 2 the NVRAM's options (qbopts.h).
// Command: tools/mkdips.py qbert --title 'Q*BERT' --hide Kicker -o src/qbert/qbert_dips.h
#pragma once
#include "dips/dips.h"

// The NVRAM's options (by hand, not from MAME). Q*bert keeps its options
// in its NVRAM, set from its own operator screens, which the cart can't
// reach: $0BB3-$0BBC, with a 16-bit sum of those ten bytes at $0BB1
// (qbopts.h has the bytes). Here each is an index into the game's own list
// of its settings, packed into two ports of our own:
//   port 1: bits 0-1 LIVES (3, 4, 5: $0BB5), bits 2-4 BONUS LIFE (6000 to
//           11000: $0BB7), bits 5-7 BONUS EVERY (12000 to 17000: $0BB9)
//   port 2: bit 0 DIFFICULTY (normal, hard: $0BBB 0 or $19), bits 1-2
//           COINS (coins at $0BB3, plays at $0BB4)
// The defaults are the game's factory settings (its FACTORY PRESET). On
// the page the game's own settings come first and the coins last.
static const dips_switch_t qbert_dips_sw[] = {
    {"LIVES", 1, 0x03, 4, 3},           // NVRAM $0BB5
    {"DIFFICULTY", 2, 0x01, 7, 2},      // NVRAM $0BBB
    {"BONUS LIFE", 1, 0x1c, 9, 6},      // NVRAM $0BB7
    {"BONUS EVERY", 1, 0xe0, 15, 6},    // NVRAM $0BB9
    {"DEMO SOUNDS", 0, 0x01, 0, 2},   // DSW Demo Sounds
    {"FREE PLAY", 0, 0x10, 2, 2},   // DSW Free Play
    {"COINS", 2, 0x06, 21, 3},          // NVRAM $0BB3, $0BB4
};

static const dips_option_t qbert_dips_opt[] = {
    {0x01, DIPS_ALWAYS, 0, 0, "OFF"},
    {0x00, DIPS_ALWAYS, 0, 0, "ON"},
    {0x00, DIPS_ALWAYS, 0, 0, "OFF"},
    {0x10, DIPS_ALWAYS, 0, 0, "ON"},
    // the NVRAM's (by hand), in the game's order
    {0x00, DIPS_ALWAYS, 0, 0, "3"},
    {0x01, DIPS_ALWAYS, 0, 0, "4"},
    {0x02, DIPS_ALWAYS, 0, 0, "5"},
    {0x00, DIPS_ALWAYS, 0, 0, "NORMAL"},
    {0x01, DIPS_ALWAYS, 0, 0, "HARD"},
    {0x00, DIPS_ALWAYS, 0, 0, "6000 POINTS"},
    {0x04, DIPS_ALWAYS, 0, 0, "7000 POINTS"},
    {0x08, DIPS_ALWAYS, 0, 0, "8000 POINTS"},
    {0x0c, DIPS_ALWAYS, 0, 0, "9000 POINTS"},
    {0x10, DIPS_ALWAYS, 0, 0, "10000 POINTS"},
    {0x14, DIPS_ALWAYS, 0, 0, "11000 POINTS"},
    {0x00, DIPS_ALWAYS, 0, 0, "12000 POINTS"},
    {0x20, DIPS_ALWAYS, 0, 0, "13000 POINTS"},
    {0x40, DIPS_ALWAYS, 0, 0, "14000 POINTS"},
    {0x60, DIPS_ALWAYS, 0, 0, "15000 POINTS"},
    {0x80, DIPS_ALWAYS, 0, 0, "16000 POINTS"},
    {0xa0, DIPS_ALWAYS, 0, 0, "17000 POINTS"},
    {0x00, DIPS_ALWAYS, 0, 0, "1 COIN 1 PLAY"},
    {0x02, DIPS_ALWAYS, 0, 0, "1 COIN 2 PLAYS"},
    {0x04, DIPS_ALWAYS, 0, 0, "2 COINS 1 PLAY"},
};

static const dips_game_t qbert_dips = {
    "Q*BERT", "qbert", 3, 7, 0,
    {0x02, 0x48, 0x00},                 // MAME's DSW; 3 lives, 8000, 14000; normal, 1 coin 1 play
    {0x11, 0xff, 0x07},
    qbert_dips_sw, qbert_dips_opt,
};
