// qbrun.c -- see qbrun.h.
#include <string.h>

#include "qbrun.h"

static qbrun_t *running;

// the VBLANK the next list's picture comes from: the last before the run's end
static void vblank(void) {
    qbrun_t *r = running;
    if (!r) return;
#ifdef QBRUN_ALL_DIRTY                  // (tests: every picture converted whole)
    memset(qb_dirty, 0xff, sizeof qb_dirty);
#endif
    for (int b = 0; b < QB_BANDS; b++) r->dirty[b] |= qb_dirty[b];
    if (qb_time() + 81408 <= r->target) return;      // another frame ends before it
    qbcv_picture(r->cv, (const uint8_t (*)[256])qb_fb, qb_line_pal, (const uint16_t (*)[16])qb_pal, qb_npal, r->dirty);
    for (int b = 0; b < QB_BANDS; b++) r->cells += (uint32_t)__builtin_popcount(r->dirty[b]);
    memset(r->dirty, 0, sizeof r->dirty);
    r->pictures++;
}

void qbrun_start(qbrun_t *r, qbcv_t *cv, const qb_roms_t *roms) {
    r->cv = cv;
    r->roms = roms;
    r->lists = 0;
    r->target = 0;
    memset(r->dirty, 0xff, sizeof r->dirty);
    running = r;
    qb_on_vblank = vblank;
    qb_audio_rate_q8(QBCV_RATE_Q8);
}

size_t qbrun_list(qbrun_t *r, uint8_t *out) {
    r->lists++;
    r->target = ((uint64_t)r->lists * QBCV_LIST_CYCLES_Q16 >> 16) + QBRUN_LEAD;
    qb_run_to(r->target);
    if (qb_watchdog()) {                // MAME resets the board: so does this
        qb_init(r->roms);
        qb_audio_rate_q8(QBCV_RATE_Q8);
        r->lists = 0;
        memset(r->dirty, 0xff, sizeof r->dirty);
        r->resets++;
    }
    int n = qb_audio_take(r->pcm, QBCV_PCM_N);
    if (n < QBCV_PCM_N) r->underruns += (uint32_t)(QBCV_PCM_N - n);
    qbcv_sound(r->cv, r->pcm, n > 0 ? n : 1);
    return qbcv_tv_frame(r->cv, out);
}
