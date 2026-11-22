// qbroms.c -- see qbroms.h. The sizes and CRC-32s are MAME 0.288's
// (gottlieb.cpp's qbert, votrax.cpp's sc01a).
#include "qbroms.h"

#include <string.h>

qb_rom_store_t qb_rom_store;

#define S qb_rom_store
const qb_rom_file_t qb_rom_files[QB_ROM_FILES] = {
    {"qb-rom2.bin", 0x2000, 0xfe434526u, S.maincpu},
    {"qb-rom1.bin", 0x2000, 0x55635447u, S.maincpu + 0x2000},
    {"qb-rom0.bin", 0x2000, 0x8e318641u, S.maincpu + 0x4000},
    {"qb-snd1.bin", 0x0800, 0x15787c07u, S.sound},
    {"qb-snd2.bin", 0x0800, 0x58437508u, S.sound + 0x800},
    {"qb-bg0.bin", 0x1000, 0x7a9ba824u, S.bgtiles},
    {"qb-bg1.bin", 0x1000, 0x22e5b891u, S.bgtiles + 0x1000},
    {"qb-fg3.bin", 0x2000, 0xdd436d3au, S.sprites, 0x1000},
    {"qb-fg2.bin", 0x2000, 0xf69b9483u, S.sprites + 0x1000, 0x1000},
    {"qb-fg1.bin", 0x2000, 0x224e8356u, S.sprites + 0x2000, 0x1000},
    {"qb-fg0.bin", 0x2000, 0x2f695b85u, S.sprites + 0x3000, 0x1000},
    {"sc01a.bin", 0x0200, QBROMS_SC01A_CRC, S.sc01a},
};
#undef S

uint32_t qb_crc32(uint32_t crc, const uint8_t *p, uint32_t n) {
    static const uint32_t t[16] = {0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4,
                                   0x4db26158, 0x5005713c, 0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c,
                                   0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c};
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        crc = (crc >> 4) ^ t[crc & 15];
        crc = (crc >> 4) ^ t[crc & 15];
    }
    return ~crc;
}

int qbroms_wanted(uint32_t size, uint32_t crc, uint32_t found) {
    for (int i = 0; i < QB_ROM_FILES; i++)
        if (qb_rom_files[i].size == size && qb_rom_files[i].crc == crc && !(found & 1u << i)) return i;
    return -1;
}

bool qbroms_size_ok(uint32_t size) {
    for (int i = 0; i < QB_ROM_FILES; i++)
        if (qb_rom_files[i].size == size) return true;
    return false;
}

void qbroms_put(int i, const uint8_t *data) {
    const qb_rom_file_t *f = &qb_rom_files[i];
    memcpy(f->place, data + f->skip, f->size - f->skip);
}

void qbroms_roms(qb_roms_t *r, uint32_t found) {
    r->maincpu = qb_rom_store.maincpu;
    r->sound = qb_rom_store.sound;
    r->bgtiles = qb_rom_store.bgtiles;
    r->sprites = qb_rom_store.sprites;
    r->sc01a = (found & QBROMS_SC01A) ? qb_rom_store.sc01a : 0;
    r->sprites_upper = true;
}
