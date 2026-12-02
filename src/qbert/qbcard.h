// qbcard.h -- the plugin's files on the card, through fsro: the ROMs (MAME's
// qbert.zip as it is, or its files loose, where the menu found it, NEEDS,
// firmware 1.11, or in /ARCADE, /QBERT or /QBERT.ZIP, and the Votrax's
// sc01a.bin loose or in votrsc01a.zip beside it, or /VOTRSC01A.ZIP) and
// the game's NVRAM in qbert.nv next to the set. Portable: the plugin and
// the Mac test (test/card.sh, on disk images) share it.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "../sdplayer/fsro.h"
#include "qbroms.h"

#define QBCARD_HOME  "/QBERT"
#define QBCARD_ZIP   "/QBERT.ZIP"
#define QBCARD_VZIP  "/VOTRSC01A.ZIP"
#define QBCARD_NV    "qbert.nv"

// Every file in QBCARD_HOME, then QBCARD_ZIP and QBCARD_VZIP, until all
// are found: each ROM to its place in qb_rom_store. A zip is never read
// whole: its directory, then each wanted entry's packed bytes into buf and
// unpacked after them. buf: max bytes (the directory, and a packed ROM with
// the ROM after it, must fit); tick: called between sectors (the plugin
// serves the console), or NULL. Returns qbroms' found bits.
uint32_t qbcard_load_roms(fs_t *fs, uint8_t *buf, uint32_t max, void (*tick)(void));

// The set from the plugin's need (cvplugin's NEEDS: /ARCADE/qbert.zip):
// path and f as the menu found it (cvsd_need), that file first, then the
// other files in its folder (f left out by its first cluster; the
// speech's votrsc01a.zip beside it), until all are found. path NULL (an
// older menu): dflt (CVPLUGIN_NEED0) and its folder if it's there, then
// QBCARD_HOME and QBCARD_ZIP as qbcard_load_roms has them. Then
// QBCARD_VZIP if any is still missing. No ROM is taken twice.
// *set: the file the set was read from (path; without it, dflt,
// QBCARD_HOME "/" or QBCARD_ZIP, where the game's ROMs were all found;
// NULL if they weren't), for the save beside it. Returns qbroms' found
// bits.
uint32_t qbcard_load_need(fs_t *fs, const char *path, const fs_file_t *f, const char *dflt, uint8_t *buf, uint32_t max,
                          void (*tick)(void), const char **set);

// The NVRAM (qb_nvram, 4K) from its file, QBCARD_NV in the folder of set
// (qbcard_load_need's), before qb_init: false, and
// qb_nvram untouched, if there is no file of that size (or all 0xFF, MAME's
// start without one, if the read fails part way). The file is MAME's
// nvram/qbert/nvram, byte for byte, so it can be copied either way.
bool qbcard_nv_load(fs_t *fs, const char *set);
// qb_nvram to the file, made if it isn't there (fs needs its writer; a
// file there of another size is left alone)
bool qbcard_nv_save(fs_t *fs, const char *set);
