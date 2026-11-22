// qbcard.h -- the plugin's files on the card, through fsro: the ROMs (loose
// or zipped in /QBERT, or /QBERT.ZIP, and the Votrax's sc01a.bin loose or
// in votrsc01a.zip there, or /VOTRSC01A.ZIP) and the game's NVRAM in
// /QBERT/QBERT.NV. Portable: the plugin and the Mac test (test/card.sh, on
// disk images) share it.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "../sdplayer/fsro.h"
#include "qbroms.h"

#define QBCARD_HOME  "/QBERT"
#define QBCARD_ZIP   "/QBERT.ZIP"
#define QBCARD_VZIP  "/VOTRSC01A.ZIP"
#define QBCARD_NV    "QBERT.NV"

// Every file in QBCARD_HOME, then QBCARD_ZIP and QBCARD_VZIP, until all
// are found: each ROM to its place in qb_rom_store. A zip is never read
// whole: its directory, then each wanted entry's packed bytes into buf and
// unpacked after them. buf: max bytes (the directory, and a packed ROM with
// the ROM after it, must fit); tick: called between sectors (the plugin
// serves the console), or NULL. Returns qbroms' found bits.
uint32_t qbcard_load_roms(fs_t *fs, uint8_t *buf, uint32_t max, void (*tick)(void));

// The NVRAM (qb_nvram, 4K) from its file, before qb_init: false, and
// qb_nvram untouched, if there is no file of that size (or all 0xFF, MAME's
// start without one, if the read fails part way). The file is MAME's
// nvram/qbert/nvram, byte for byte, so it can be copied either way.
bool qbcard_nv_load(fs_t *fs);
// qb_nvram to the file, made if it isn't there (fs needs its writer, and
// the card the /QBERT folder; a file there of another size is left alone)
bool qbcard_nv_save(fs_t *fs);
