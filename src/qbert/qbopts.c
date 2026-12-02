// qbopts.c -- see qbopts.h.
#include "qbopts.h"

#include <string.h>

#define SUM_AT  0x0BB1                  // the sum, 16 bits
#define FIRST   0x0BB3                  // the summed bytes: $0BB3-$0BBC
#define LAST    0x0BBC

// each option: its place in the NVRAM, its bits in the page's ports, and
// the game's list of its values (in the order its operator screen has them)
static const struct {
    uint16_t at;
    uint8_t port, mask, n;
    uint16_t v[6];
} opts[] = {
    {0x0BB5, 1, 0x03, 3, {3, 4, 5}},                                     // lives
    {0x0BB7, 1, 0x1c, 6, {6000, 7000, 8000, 9000, 10000, 11000}},        // the first bonus life
    {0x0BB9, 1, 0xe0, 6, {12000, 13000, 14000, 15000, 16000, 17000}},    // a bonus life every
    {0x0BBB, 2, 0x01, 2, {0x00, 0x19}},                                  // difficulty
    {0x0BB3, 2, 0x06, 3, {0x0101, 0x0201, 0x0102}},                      // coins, plays
};
#define OPTS (sizeof opts / sizeof opts[0])

static unsigned sum(const uint8_t *nv) {
    unsigned s = 0;
    for (unsigned a = FIRST; a <= LAST; a++) s += nv[a];
    return s;
}

static unsigned shift(uint8_t mask) { return (unsigned)__builtin_ctz(mask); }

bool qbopts_get(dips_t *d, const uint8_t nv[0x1000]) {
    const unsigned s = sum(nv);
    if (!s || s != (unsigned)(nv[SUM_AT] | nv[SUM_AT + 1] << 8)) return false;
    for (unsigned k = 0; k < OPTS; k++) {
        const uint16_t v = (uint16_t)(nv[opts[k].at] | nv[opts[k].at + 1] << 8);
        for (unsigned i = 0; i < opts[k].n; i++)
            if (opts[k].v[i] == v) {
                uint8_t *p = &d->port[opts[k].port];
                *p = (uint8_t)((*p & ~opts[k].mask) | (i << shift(opts[k].mask)));
            }
    }
    memcpy(d->edit, d->port, sizeof d->edit);
    return true;
}

void qbopts_put(dips_t *d, uint8_t nv[0x1000]) {
    for (unsigned k = 0; k < OPTS; k++) {
        uint8_t *p = &d->port[opts[k].port];
        unsigned i = (*p & opts[k].mask) >> shift(opts[k].mask);
        if (i >= opts[k].n) {           // (a file the page didn't write: the factory's)
            i = (d->g->defaults[opts[k].port] & opts[k].mask) >> shift(opts[k].mask);
            *p = (uint8_t)((*p & ~opts[k].mask) | (i << shift(opts[k].mask)));
        }
        nv[opts[k].at] = (uint8_t)opts[k].v[i];
        nv[opts[k].at + 1] = (uint8_t)(opts[k].v[i] >> 8);
    }
    memcpy(d->edit, d->port, sizeof d->edit);
    const unsigned s = sum(nv);
    nv[SUM_AT] = (uint8_t)s;
    nv[SUM_AT + 1] = (uint8_t)(s >> 8);
}
