// qbopts.h -- Q*bert's options, kept in the board's NVRAM, as the settings
// page's ports 1 and 2 (qbert_dips.h). Portable.
//
// The game keeps its options in its NVRAM (qb_nvram), set from its own
// operator screen, which the cart can't reach. At power on it adds up
// $0BB3-$0BBC (ten bytes) and compares that with the 16 bits at $0BB1, low
// byte first ($B3EF in its ROM); wrong, or 0, and it takes its factory
// settings without a word ($B403). Each option is 16 bits, low byte first:
//
//   $0BB3  coins ($0BB3) and plays ($0BB4): 1 and 1, 1 and 2, 2 and 1
//   $0BB5  lives: 3, 4, 5
//   $0BB7  the first bonus life: 6000 to 11000, a thousand apart
//   $0BB9  a bonus life every: 12000 to 17000
//   $0BBB  difficulty: 0 normal, $19 hard (an offset into its levels' table)
//
// The values are the game's own lists ($E66D-$E698), so the page offers
// what the operator screen does. $0BBD is something else, left alone.
//
// The page's file (<set>.dip) has the page's settings, these included:
//   at the start, after qbcard_nv_load() and before qb_init():
//     dips_load() found a good file: qbopts_put(), the file's options into the NVRAM
//     else (none, or the menu's empty one): qbopts_get(), the page shows the NVRAM's
//   a change on the page: qbopts_put(), then the board starts again (qb_init()),
//   reads them, and the NVRAM saved on the way back to the menu has them
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "dips/dips.h"

// the NVRAM's options into the page's ports 1 and 2, if the sum is right
// (else, false, and the page keeps what it has: the factory's). One at a
// value the game's lists don't have keeps the page's.
bool qbopts_get(dips_t *d, const uint8_t nv[0x1000]);

// the page's ports 1 and 2 into the NVRAM, and the sum. A setting the
// game's lists don't have (a bad file) is the factory's, in the page too.
void qbopts_put(dips_t *d, uint8_t nv[0x1000]);
