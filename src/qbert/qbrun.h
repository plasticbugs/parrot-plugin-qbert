// qbrun: the cart's loop, a list at a time, shared by the plugin and the
// Mac tests so both run the board the same way. Portable.
//
// Each list runs the board for the list's time (QBCV_LIST_T of the
// console's T: 16.77 ms, a little more than the board's 16.28 ms frame), to
// a cycle count kept from the start so nothing drifts; the picture of the
// last VBLANK in that time goes to qbcv; QBCV_PCM_N samples of the sound go
// with the list. The board runs QBRUN_LEAD cycles ahead of the samples taken,
// so a list always finds its samples made.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "qb.h"
#include "qbcv.h"

#define QBRUN_LEAD 4000                 // 8088 cycles: 0.8 ms, about 5 samples

typedef struct {
    qbcv_t *cv;
    const qb_roms_t *roms;
    uint32_t lists;                     // since the board's last start
    uint64_t target;                    // the 8088 cycle this list runs to
    uint32_t underruns;                 // samples a list had to make up
    uint32_t pictures, resets;
    uint32_t dirty[QB_BANDS];           // qb_dirty or'ed since the last picture
    uint32_t cells;                     // 8 x 8 cells converted (of 32 x QB_BANDS a picture)
    int16_t pcm[QBCV_PCM_N];
} qbrun_t;

// the board started (qb_init done) and qbcv's sound with it
void qbrun_start(qbrun_t *r, qbcv_t *cv, const qb_roms_t *roms);
// one list: the board for its time, then the list into out; returns its length
size_t qbrun_list(qbrun_t *r, uint8_t *out);
