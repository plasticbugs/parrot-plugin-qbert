// qbroms.h -- where the ROMs go: MAME's "qbert" set and the Votrax's
// sc01a.bin (MAME's votrsc01a), each known by its size and CRC-32, never by
// its name. Portable: the plugin and the Mac tests share it.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "qb.h"

typedef struct {
    const char *name;                   // MAME's name, for messages
    uint32_t size, crc;
    uint8_t *place;                     // where its bytes from skip on go
    uint16_t skip;                      // the sprite ROMs' lower halves, which aren't kept (qb.h)
} qb_rom_file_t;

#define QB_ROM_FILES  12
#define QBROMS_GAME   ((1u << 11) - 1)  // the 11 the game can't do without
#define QBROMS_SC01A  (1u << 11)        // the speech chip's (no speech without it)
#ifndef QBROMS_SC01A_CRC                // (the tests' stand-in has another)
#define QBROMS_SC01A_CRC 0xfc416227u
#endif
extern const qb_rom_file_t qb_rom_files[QB_ROM_FILES];

// the board's ROMs, in the order qb.h's qb_roms_t has them (the sprites'
// upper halves only)
typedef struct {
    uint8_t maincpu[0x6000], sound[0x1000], bgtiles[0x2000], sprites[0x4000], sc01a[0x200];
} qb_rom_store_t;

// a file's bytes (size of them, its CRC-32 right) to its place
void qbroms_put(int i, const uint8_t *data);
extern qb_rom_store_t qb_rom_store;

uint32_t qb_crc32(uint32_t crc, const uint8_t *p, uint32_t n);
// which of the files still to find (not in found) has this size and CRC-32 (-1: none)
int qbroms_wanted(uint32_t size, uint32_t crc, uint32_t found);
bool qbroms_size_ok(uint32_t size);     // one of the files' sizes
// the board's ROMs from the store (no speech ROM unless found has it)
void qbroms_roms(qb_roms_t *r, uint32_t found);
