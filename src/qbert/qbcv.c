// qbcv.c -- see qbcv.h. The lists are swcv.c's (../starwars), the picture
// and the colors are new.
#include "qbcv.h"

#include <math.h>
#include <string.h>

#include "qbdac3.h"

// ---- lists (swcv.c's, from gbkernel.asm's costs) ---------------------------------
#define FRAME_T    (262 * 228)
#define VBLANK_T   (70 * 228)
#define C_START    480
#define C_RUN_VB   106
#define C_BYTE_VB  23
#define C_RUN_ACT  106
#define C_BYTE_ACT 31
#define C_PSG      75
#define C_PSG_BYTE 52
#define C_END_VB   54
#define C_END      52
#define VB_LIMIT   (VBLANK_T - 600)
#define LIST_LIMIT (FRAME_T - 1200)

// The console goes from one list straight into the next (it finds the
// vertical blank already past), so a list's length is the sample clock.
// C_FRAME: the kernel from a list's end mark to the next list's first
// command, not waiting. PCM_L: the whole of it, a little over a TV frame,
// so the console is always a little late and never waits.
#define C_FRAME    357
#define PCM_L      QBCV_LIST_T
#define PCM_FIRST  (C_FRAME + C_END_VB)
#define C_SAMPLE   (C_PSG + 3 * C_PSG_BYTE)
#define PCM_STEP   (((PCM_L - PCM_FIRST - C_SAMPLE - C_END) << 8) / (QBCV_PCM_N - 1))
_Static_assert(PCM_L == FRAME_T + 300, "swcv's list length");

#define PATTERNS 0x0000
#define COLORS  0x2000
#define NAMES    0x1800
#define BLACK    1

typedef struct {
    uint8_t *b;
    size_t n;
    uint32_t t;
    bool vblank;
} list_t;

static void l_run_head(list_t *l, uint16_t addr, int n) {
    l->t += l->vblank ? C_RUN_VB + n * C_BYTE_VB : C_RUN_ACT + n * C_BYTE_ACT;
    l->b[l->n++] = 1;
    l->b[l->n++] = (uint8_t)addr;
    l->b[l->n++] = (uint8_t)((addr >> 8) & 0x3F) | 0x40;
    l->b[l->n++] = (uint8_t)n;
}

static void l_psg(list_t *l, const uint8_t *d, int n) {
    l->t += C_PSG + C_PSG_BYTE * n;
    l->b[l->n++] = 2;
    l->b[l->n++] = (uint8_t)n;
    memcpy(l->b + l->n, d, n);
    l->n += n;
}

static void l_end_vblank(list_t *l) {
    if (!l->vblank) return;
    l->vblank = false;
    l->t += C_END_VB;
    l->b[l->n++] = 0;
}

static int room(const list_t *l) {
    int t = l->vblank ? ((int)VB_LIMIT - (int)l->t - C_END_VB - C_RUN_VB) / C_BYTE_VB
                      : ((int)LIST_LIMIT - (int)l->t - C_END - C_RUN_ACT) / C_BYTE_ACT;
    return t > 255 ? 255 : t;
}

// ---- colors -----------------------------------------------------------------------
const uint32_t qbcv_tms_rgb[16] = {0x000000, 0x000000, 0x21C842, 0x5EDC78, 0x5455ED, 0x7D76FC, 0xD4524D, 0x42EBF5,
                                   0xFC5554, 0xFF7978, 0xD4C154, 0xE6CE80, 0x21B03B, 0xC95BBA, 0xCCCCCC, 0xFFFFFF};
// the board's 4-bit levels through its resistors (qb.h's qb_weight)
static const uint8_t level8[16] = {0, 16, 33, 49, 70, 86, 102, 119, 136, 153, 169, 185, 206, 222, 239, 255};

static float tms_lab[16][3];
static uint8_t nearer[16][16][16];      // [c][a][b]: 1 if c is nearer a than b
static bool colors_ready;

static void oklab(uint32_t rgb, float *out) {
    float c[3];
    for (int i = 0; i < 3; i++) {
        float v = (float)((rgb >> (16 - 8 * i)) & 255) / 255.0f;
        c[i] = v <= 0.04045f ? v / 12.92f : powf((v + 0.055f) / 1.055f, 2.4f);
    }
    float l = cbrtf(0.4122214708f * c[0] + 0.5363325363f * c[1] + 0.0514459929f * c[2]);
    float m = cbrtf(0.2119034982f * c[0] + 0.6806995451f * c[1] + 0.1073969566f * c[2]);
    float s = cbrtf(0.0883024619f * c[0] + 0.2817188376f * c[1] + 0.6299787005f * c[2]);
    out[0] = 0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s;
    out[1] = 1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s;
    out[2] = 0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s;
}

static float d2(const float *a, const float *b) {
    float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z;
}

static void colors_init(void) {
    for (int i = 1; i < 16; i++) oklab(qbcv_tms_rgb[i], tms_lab[i]);
    for (int c = 1; c < 16; c++)
        for (int a = 1; a < 16; a++)
            for (int b = 1; b < 16; b++) nearer[c][a][b] = d2(tms_lab[c], tms_lab[a]) <= d2(tms_lab[c], tms_lab[b]);
    colors_ready = true;
}

static uint32_t board_rgb(uint16_t c) {
    return (uint32_t)level8[c >> 8 & 15] << 16 | (uint32_t)level8[c >> 4 & 15] << 8 | level8[c & 15];
}

// the nearest TMS9918 color not in `taken` (a bit for each)
static uint8_t nearest_free(uint16_t c, uint16_t taken) {
    float lab[3], best = 1e9f;
    oklab(board_rgb(c), lab);
    uint8_t pick = BLACK;
    for (int i = 1; i < 16; i++) {
        if (taken & 1u << i) continue;
        float d = d2(lab, tms_lab[i]);
        if (d < best) { best = d; pick = (uint8_t)i; }
    }
    return pick;
}

uint8_t qbcv_nearest(uint16_t rgb) {
    if (!colors_ready) colors_init();
    return nearest_free(rgb, 0);
}

// Pens 0-4 (the background, the cubes' faces and their target color) each
// get a color no other pen has, in that order, the nearest still free; the
// rest the nearest. A pen the same color as one before it takes its color.
#define APART_PENS 5
static void map_palette(const uint16_t *rgb, uint8_t *tms) {
    uint16_t taken = 0;
    for (int p = 0; p < 16; p++) {
        int same = -1;
        for (int q = 0; q < p && same < 0; q++)
            if (rgb[q] == rgb[p]) same = q;
        if (same >= 0) tms[p] = tms[same];
        else if (p < APART_PENS) tms[p] = nearest_free(rgb[p], taken);
        else tms[p] = nearest_free(rgb[p], 0);
        if (p < APART_PENS) taken |= (uint16_t)(1u << tms[p]);
    }
}

static const uint8_t *palette_lut(qbcv_t *e, const uint16_t *rgb) {
    for (int i = 0; i < 8; i++)
        if (e->pals[i].used && !memcmp(e->pals[i].rgb, rgb, sizeof e->pals[i].rgb)) return e->pals[i].tms;
    qbcv_pal_t *p = &e->pals[e->pal_next];
    e->pal_next = (uint8_t)((e->pal_next + 1) & 7);
    memcpy(p->rgb, rgb, sizeof p->rgb);
    map_palette(rgb, p->tms);
    p->used = true;
    e->stats.palettes++;
    return p->tms;
}

// ---- the picture -------------------------------------------------------------------
// 8 pixels (TMS9918 colors) as a pattern byte and a color byte, the color
// byte kept as the console has it where it will do
static inline __attribute__((always_inline)) void span_one(qbcv_t *e, unsigned a, uint8_t c0) {
    // one color: a byte to send at most
    uint8_t vc = e->vram_col[a], pat = 0, col = vc;
    if (vc == c0 * 0x11) pat = e->vram_pat[a];
    else if ((vc & 15) == c0) pat = 0;
    else if ((vc >> 4) == c0) pat = 0xFF;
    else { col = (uint8_t)(c0 * 0x11); pat = e->vram_pat[a]; }
    e->want_pat[a] = pat;
    e->want_col[a] = col;
}

static inline __attribute__((always_inline)) void span(qbcv_t *e, unsigned a, const uint8_t *c) {
    uint8_t c0 = c[0], vc = e->vram_col[a], pat = 0, col;
    uint32_t w0, w1;
    memcpy(&w0, c, 4);
    memcpy(&w1, c + 4, 4);
    if (w0 == w1 && w0 == c0 * 0x01010101u) {
        span_one(e, a, c0);
        return;
    } else {
        uint8_t cnt[16] = {0};
        for (int i = 0; i < 8; i++) cnt[c[i]]++;
        uint8_t a1 = c0, a2 = 0;
        for (int i = 1; i < 8; i++)
            if (cnt[c[i]] > cnt[a1] || (cnt[c[i]] == cnt[a1] && c[i] < a1)) a1 = c[i];
        for (int i = 0; i < 8; i++)
            if (c[i] != a1 && (!a2 || cnt[c[i]] > cnt[a2] || (cnt[c[i]] == cnt[a2] && c[i] < a2))) a2 = c[i];
        uint8_t fg, bg;
        if (vc == (a1 << 4 | a2)) { fg = a1; bg = a2; }
        else { fg = a2; bg = a1; }
        col = (uint8_t)(fg << 4 | bg);
        const uint8_t *near_fg = nearer[0][0];
        for (int i = 0; i < 8; i++) {
            uint8_t x = c[i];
            bool on = x == fg || (x != bg && near_fg[(x * 16 + fg) * 16 + bg]);
            pat = (uint8_t)(pat << 1 | on);
        }
    }
    e->want_pat[a] = pat;
    e->want_col[a] = col;
}

// Two pens that become one pixel: the same, or the one unlike both its
// neighbors (a stroke one pixel wide, light on dark or dark on light),
// or else the first (an edge: it stays where it was)
static inline __attribute__((always_inline)) uint8_t pick(uint8_t a, uint8_t b, uint8_t before, uint8_t after) {
    if (a == b) return a;
    if (b != before && b != after && (a == before || a == after)) return b;
    return a;
}

// the 8-pixel places cx0 to cx1 - 1 of line ty
static void row_out(qbcv_t *e, int ty, const uint8_t *row, int cx0, int cx1) {
    unsigned a = (unsigned)((ty >> 3) * 256 + (ty & 7) + cx0 * 8);
    e->bands |= 1u << (ty >> 3);
    for (int cx = cx0; cx < cx1; cx++, a += 8) span(e, a, row + cx * 8);
}
// the places with some of the picture in them (the rest are black)
#define PIC_CX0 (QBCV_PIC_X / 8)
#define PIC_CX1 ((QBCV_PIC_X + QBCV_PIC_W + 7) / 8)

// A screen line is made 3 pixels at a time from 4 of the board's rows (a
// group, QBCV_PIC_W / 3 of them). The places (8 pixels) a group's pixels
// fall in, and the groups a place's pixels come from.
#define GROUPS (QBCV_PIC_W / 3)
// the places all 8 of whose pixels are in the picture
#define INSIDE_PLACES ((uint32_t)((1ull << (QBCV_PIC_X + QBCV_PIC_W) / 8) - (1ull << (QBCV_PIC_X + 7) / 8)))
static uint32_t group_places[GROUPS];
static uint64_t place_groups[32];

static void places_init(void) {
    for (int j = 0; j < GROUPS; j++)
        for (int i = 0; i < 3; i++) {
            int cx = (QBCV_PIC_X + 3 * j + i) >> 3;
            group_places[j] |= 1u << cx;
            place_groups[cx] |= 1ull << j;
        }
}

QBCV_HOT void qbcv_picture(qbcv_t *e, const uint8_t fb[240][256], const uint8_t *line_pal, const uint16_t pal[][16], int npal,
                           const uint32_t *dirty) {
    if (!colors_ready) colors_init();
    if (!place_groups[PIC_CX0]) places_init();
    if (npal < 1) npal = 1;
    if (npal > 4) npal = 4;
    // a change of colors (of the TMS9918 colors the board's are made: the
    // board's can change to no effect), or a message since: all of it again
    // (the black either side made too after a message)
    const uint8_t *lut[4];
    for (int i = 0; i < npal; i++) lut[i] = palette_lut(e, pal[i]);
    for (int i = npal; i < 4; i++) lut[i] = lut[0];
    bool same_colors = true;
    for (int i = 0; i < npal; i++) same_colors &= !memcmp(e->pic_tms[i], lut[i], 16);
    int cx0 = PIC_CX0, cx1 = PIC_CX1;
    if (!e->pic_valid) cx0 = 0, cx1 = 32;
    static const uint32_t all[QBCV_BANDS] = {
        ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u,
        ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u};
    bool whole = false;
    if (!e->pic_valid || e->pic_npal != npal || !same_colors || memcmp(e->pic_line_pal, line_pal, sizeof e->pic_line_pal)) {
        dirty = all;
        whole = true;
        e->pic_valid = true;
        e->pic_npal = (uint8_t)npal;
        for (int i = 0; i < npal; i++) memcpy(e->pic_tms[i], lut[i], 16);
        memcpy(e->pic_line_pal, line_pal, sizeof e->pic_line_pal);
    }
    uint32_t any = 0;
    for (int b = 0; b < QBCV_BANDS; b++) any |= dirty[b];
    if (!any) return;
    // each 8-column block's changed groups (2 a band)
    static uint64_t block_groups[32];
    if (!whole)
        for (uint32_t m = any; m; m &= m - 1) {
            int cb = __builtin_ctz(m);
            uint64_t gm = 0;
            for (int b = 0; b < QBCV_BANDS; b++)
                if (dirty[b] >> cb & 1) gm |= 3ull << 2 * b;
            block_groups[cb] = gm;
        }
    // each line's colors (the board's lines are the screen's columns)
    static const uint8_t *line_lut[240];        // (static: the cart's stack is small)
    for (int y = 0; y < 240; y++) line_lut[y] = lut[line_pal[y] & 3];

    static uint8_t rows[3][QBCV_W];
    // every pen the same color (the board's colors as it starts): every pixel
    // is that color, whatever its pen
    bool one_color = true;
    for (int i = 0; i < npal; i++)
        for (int c = 0; c < 16; c++) one_color &= lut[i][c] == lut[0][0];
    for (int k = 0; k < 3; k++) {
        memset(rows[k], BLACK, QBCV_PIC_X);
        memset(rows[k] + QBCV_PIC_X + QBCV_PIC_W, BLACK, QBCV_W - QBCV_PIC_X - QBCV_PIC_W);
        if (one_color) memset(rows[k] + QBCV_PIC_X, lut[0][0], QBCV_PIC_W);
    }
    uint32_t line_places = (cx1 == 32 ? ~0u : (1u << cx1) - 1) & ~((1u << cx0) - 1);
    // The screen's lines 3g, 3g + 1 and 3g + 2 come from MAME's rows 4g ..
    // 4g + 3 (the 2nd and 3rd as one): the board's columns xb + 3, xb + 2
    // and xb + 1 as one, and xb (xb = 252 - 4g), all in its 8-column block
    // xb >> 3. A row's 4 pixels there are one aligned word.
    for (int g = 0; g < QBCV_H / 3; g++) {
        int xb = 252 - 4 * g, cb = xb >> 3;
        if (!(any >> cb & 1)) continue;
        // Each line's places to make again: those with a changed pixel (a
        // group with a row in a changed cell, or next to one for the middle
        // line, which looks at the rows either side), and those the console
        // doesn't have as they were made (the same pixels on other bytes
        // there make other bytes). The rest are as they were made, which is
        // what they would be made again: that is every place the line has.
        uint32_t places[3];
        uint64_t need = 0;
        for (int k = 0; k < 3; k++) {
            int ty = 3 * g + k;
            if (whole) {
                places[k] = line_places;
            } else {
                uint64_t groups = block_groups[cb];
                if (k == 1) groups |= groups << 1 | groups >> 1;
                groups &= (1ull << GROUPS) - 1;
                uint32_t pl = 0;
                for (int h = 0; h < 2; h++)     // (32 bits at a time: the M33 has no 64-bit ctz)
                    for (uint32_t m = (uint32_t)(groups >> 32 * h); m; m &= m - 1) pl |= group_places[32 * h + __builtin_ctz(m)];
                unsigned a = (unsigned)((ty >> 3) * 256 + (ty & 7));
                for (uint32_t m = line_places & ~pl; m; m &= m - 1) {
                    unsigned j = a + 8u * (unsigned)__builtin_ctz(m);
                    if (e->want_pat[j] != e->vram_pat[j] || e->want_col[j] != e->vram_col[j]) pl |= m & -m;
                }
                places[k] = pl & line_places;
            }
            if (!one_color)
                for (uint32_t m = places[k]; m; m &= m - 1) need |= place_groups[__builtin_ctz(m)];
        }
        // the pixels of the groups any of the three lines needs
        uint8_t *o0 = rows[0] + QBCV_PIC_X, *o1 = rows[1] + QBCV_PIC_X, *o2 = rows[2] + QBCV_PIC_X;
        for (int y = 0; need; y += 4, o0 += 3, o1 += 3, o2 += 3, need >>= 1) {
            if (!(need & 1)) continue;
            uint8_t a[4], b[4], c[4];   // the three lines' pens
            for (int i = 0; i < 4; i++) {
                int yy = y + i;
                uint32_t w;
                memcpy(&w, &fb[yy][xb], 4);
                uint8_t r0 = (uint8_t)w, r1 = (uint8_t)(w >> 8), r2 = (uint8_t)(w >> 16), r3 = (uint8_t)(w >> 24);
                a[i] = r3;
                c[i] = r0;
                // the middle line: the board's columns x0 = xb + 2 and x0 -
                // 1 as one (between x0 + 1 and x0 - 2): pick()'s, except that
                // where it can't tell (an edge between the two) a stroke
                // along the line in x0 - 1 wins over none in x0, as in the
                // bars of E and F
                uint8_t u = r2, v = r1, m = pick(u, v, r3, r0);
                if (m == u && v && (u == r3 || u == r0)) {
                    int x0 = xb + 2;
                    uint8_t vb = yy ? fb[yy - 1][x0 - 1] : 0, va = yy < 239 ? fb[yy + 1][x0 - 1] : 0;
                    uint8_t ub = yy ? fb[yy - 1][x0] : 0, ua = yy < 239 ? fb[yy + 1][x0] : 0;
                    if ((vb == v || va == v) && !(u && (ub == u || ua == u))) m = v;
                }
                b[i] = m;
            }
            const uint8_t *l0 = line_lut[y], *l1 = line_lut[y + 1], *l2 = line_lut[y + 2], *l3 = line_lut[y + 3];
            uint8_t m;
            o0[0] = l0[a[0]];
            m = pick(a[1], a[2], a[0], a[3]);
            o0[1] = m == a[1] ? l1[m] : l2[m];
            o0[2] = l3[a[3]];
            o1[0] = l0[b[0]];
            m = pick(b[1], b[2], b[0], b[3]);
            o1[1] = m == b[1] ? l1[m] : l2[m];
            o1[2] = l3[b[3]];
            o2[0] = l0[c[0]];
            m = pick(c[1], c[2], c[0], c[3]);
            o2[1] = m == c[1] ? l1[m] : l2[m];
            o2[2] = l3[c[3]];
        }
        for (int k = 0; k < 3; k++) {
            int ty = 3 * g + k;
            unsigned a = (unsigned)((ty >> 3) * 256 + (ty & 7));
            e->bands |= 1u << (ty >> 3);
            // (one color throughout: the places inside the picture are that color)
            uint32_t inside = one_color ? places[k] & INSIDE_PLACES : 0;
            for (uint32_t m = inside; m; m &= m - 1) span_one(e, a + 8u * (unsigned)__builtin_ctz(m), lut[0][0]);
            for (uint32_t m = places[k] & ~inside; m; m &= m - 1) {
                int cx = __builtin_ctz(m);
                span(e, a + 8u * (unsigned)cx, rows[k] + cx * 8);
            }
        }
    }
    e->stats.pictures++;
    e->dirty = true;
}

void qbcv_canvas(qbcv_t *e, const uint8_t *px) {
    if (!colors_ready) colors_init();
    e->pic_valid = false;
    uint8_t row[QBCV_W];
    for (int ty = 0; ty < QBCV_H; ty++) {
        for (int x = 0; x < QBCV_W; x++) row[x] = px[ty * QBCV_W + x] ? px[ty * QBCV_W + x] : BLACK;
        row_out(e, ty, row, 0, 32);
    }
    e->stats.pictures++;
    e->dirty = true;
}

static void screen_of(const uint8_t *pat, const uint8_t *colt, uint8_t *px) {
    for (int y = 0; y < QBCV_H; y++)
        for (int x = 0; x < QBCV_W; x++) {
            unsigned a = (unsigned)(((y >> 3) * 32 + (x >> 3)) * 8 + (y & 7));
            uint8_t c = colt[a];
            c = (pat[a] & (0x80 >> (x & 7))) ? c >> 4 : c & 15;
            px[y * QBCV_W + x] = c ? c : BLACK;
        }
}

void qbcv_screen(const qbcv_t *e, uint8_t *px) { screen_of(e->vram_pat, e->vram_col, px); }
void qbcv_wanted(const qbcv_t *e, uint8_t *px) { screen_of(e->want_pat, e->want_col, px); }

// ---- what the console needs ----------------------------------------------------------
static inline bool need_pat(const qbcv_t *e, unsigned j) { return e->want_pat[j] != e->vram_pat[j]; }
static inline bool need_col(const qbcv_t *e, unsigned j) { return e->want_col[j] != e->vram_col[j]; }

// The next bytes to send, from the cursor on (once round): a place's color
// byte before its pattern byte. *m: the run's natural length, with gaps of
// up to 3 bytes that are right already taken in (a new run costs more),
// looked for up to `most` bytes on. A caller that only asks whether it is
// 2 or less gives 7: the first byte that would make it more is at most 5 on.
// Places that are right already are passed over four at a time.
QBCV_HOT static bool next_run(qbcv_t *e, bool *color, unsigned *s, int *m, unsigned most) {
    if (!e->dirty) return false;
    unsigned i = e->cursor;
    int band = -1;                      // a band being looked through from its start
    for (unsigned k = 0; k < QBCV_BYTES;) {
        if (!(i & 255)) {
            // a band of 8 lines (256 bytes): passed over if nothing was
            // drawn in it since it was last found right through
            if (band >= 0) e->bands &= ~(1u << band);
            band = -1;
            if (k + 256 <= QBCV_BYTES && !(e->bands >> (i >> 8) & 1)) {
                k += 256;
                i = i + 256 == QBCV_BYTES ? 0 : i + 256;
                continue;
            }
            band = (int)(i >> 8);
        }
        if (!(i & 3) && k + 4 <= QBCV_BYTES) {
            uint32_t w, v, wc, vc;
            memcpy(&w, e->want_pat + i, 4);
            memcpy(&v, e->vram_pat + i, 4);
            memcpy(&wc, e->want_col + i, 4);
            memcpy(&vc, e->vram_col + i, 4);
            if (w == v && wc == vc) {
                k += 4;
                i = i + 4 == QBCV_BYTES ? 0 : i + 4;
                continue;
            }
        }
        bool nc = need_col(e, i);
        if (!nc && !need_pat(e, i)) {
            k++;
            i = i + 1 == QBCV_BYTES ? 0 : i + 1;
            continue;
        }
        e->cursor = (uint16_t)i;
        *color = nc;
        *s = i;
        unsigned end = i + 1, gap = 0;
        for (unsigned j = i + 1; j < QBCV_BYTES && j - i < most; j++) {
            if (nc ? need_col(e, j) : need_pat(e, j)) { end = j + 1; gap = 0; }
            else if (++gap > 3) break;
        }
        *m = (int)(end - i);
        return true;
    }
    e->dirty = false;                   // a whole round with nothing to send
    return false;
}

static void put_run(qbcv_t *e, list_t *l, bool color, unsigned s, int n) {
    l_run_head(l, (uint16_t)((color ? COLORS : PATTERNS) + s), n);
    uint8_t *d = l->b + l->n;
    if (color) {
        memcpy(d, e->want_col + s, n);
        memcpy(e->vram_col + s, d, n);
        e->stats.col_bytes += (unsigned)n;
    } else {
        memcpy(d, e->want_pat + s, n);
        memcpy(e->vram_pat + s, d, n);
        e->stats.pat_bytes += (unsigned)n;
    }
    l->n += n;
    e->stats.runs++;
}

// what's on screen written again as it is: a write the console lost or took
// wrong doesn't stay
static void refresh_run(qbcv_t *e, list_t *l, int n) {
    unsigned at = e->refresh_at;
    bool color = at >= QBCV_BYTES;
    unsigned s = color ? at - QBCV_BYTES : at;
    if (s + n > QBCV_BYTES) n = (int)(QBCV_BYTES - s);
    l_run_head(l, (uint16_t)((color ? COLORS : PATTERNS) + s), n);
    memcpy(l->b + l->n, (color ? e->vram_col : e->vram_pat) + s, n);
    l->n += n;
    e->refresh_at = (uint16_t)((at + n) % (2 * QBCV_BYTES));
    e->stats.refreshed += (unsigned)n;
}

uint32_t qbcv_backlog(const qbcv_t *e) {
    uint32_t n = 0;
    if (!e->dirty) return 0;
    for (unsigned j = 0; j < QBCV_BYTES; j++) n += need_pat(e, j) + need_col(e, j);
    return n;
}

// the name table: name i at place i in each third (it changes never)
static void names_run(qbcv_t *e, list_t *l, int n) {
    int left = 768 - e->names_at;
    if (n > left) n = left;
    l_run_head(l, (uint16_t)(NAMES + e->names_at), n);
    for (int k = 0; k < n; k++) l->b[l->n++] = (uint8_t)(e->names_at + k);
    e->names_at = (uint16_t)(e->names_at + n);
    if (e->names_at == 768) e->names_done = true;
}

// ---- a list, the console waiting for the vertical blank (messages) -------------------
static void plain_list(qbcv_t *e, list_t *l) {
    // after the lists with samples the console is out of step with the
    // vertical blank: first a list with the sound alone, then one written at
    // the display's pace throughout (swcv.c's plain_list)
    if (e->resync) {
        l_end_vblank(l);
        if (e->tone_n) l_psg(l, e->tone_bytes, e->tone_n);
        if (e->resync-- == 2) return;
    } else if (e->tone_n) {
        l_psg(l, e->tone_bytes, e->tone_n);
    }
    while (!e->names_done) {
        int n = room(l);
        if (n < 16 && l->vblank) { l_end_vblank(l); continue; }
        if (n < 1) break;
        names_run(e, l, n);
    }
    bool color;
    unsigned s;
    int m;
    while (e->names_done && next_run(e, &color, &s, &m, 255)) {
        int n = room(l);
        if (n < m && l->vblank) {
            if (n >= 8) put_run(e, l, color, s, n);
            l_end_vblank(l);
            continue;
        }
        if (n < 1) break;
        put_run(e, l, color, s, n < m ? n : m);
    }
    for (int k = 0; k < 2 && e->names_done; k++) {
        int n = room(l);
        if (n < 32) break;
        refresh_run(e, l, n);
    }
    l_end_vblank(l);
}

// ---- a list with samples in it (swcv.c's pcm_list) -------------------------------------
// One VRAM run that takes all the time to `until`: from the next byte the
// console needs, carrying on over bytes that are right already; with
// nothing needed, what's there written again.
QBCV_HOT static void fill(qbcv_t *e, list_t *l, uint32_t until) {
    int avail = (int)until - (int)l->t;
    if (avail < C_RUN_ACT + C_BYTE_ACT) return;
    int n = (avail - C_RUN_ACT) / C_BYTE_ACT;
    if (n > 255) n = 255;
    if (!e->names_done) { names_run(e, l, n); return; }
    bool color;
    unsigned s;
    int m;
    if (!next_run(e, &color, &s, &m, 1)) {          // (m isn't wanted)
        if (e->refresh_at % QBCV_BYTES + (unsigned)n > QBCV_BYTES) e->refresh_at = (uint16_t)(e->refresh_at / QBCV_BYTES * QBCV_BYTES);
        refresh_run(e, l, n);
        return;
    }
    if (s + (unsigned)n > QBCV_BYTES) s = QBCV_BYTES - (unsigned)n;
    put_run(e, l, color, s, n);
}

// A sample's two bytes, then VRAM to the next sample's time; none, one or
// two of the sample's second byte again bring the next sample within 10 T
// of its time. A short run goes in as one of two runs when there is room.
QBCV_HOT static void pcm_list(qbcv_t *e, list_t *l) {
    l->t = C_FRAME;
    l_end_vblank(l);
    unsigned tone_at = 0;
    for (int k = 0; k < QBCV_PCM_N; k++) {
        uint8_t b[10];
        int n = 0;
        b[n++] = e->pcm_bytes[k][0];
        b[n++] = e->pcm_bytes[k][1];
        b[n++] = e->pcm_bytes[k][2];
        while (tone_at < e->tone_n && n < 5) {
            unsigned g = 1;
            while (tone_at + g < e->tone_n && !(e->tone_bytes[tone_at + g] & 0x80)) g++;
            if (n + (int)g > 6) break;
            memcpy(b + n, e->tone_bytes + tone_at, g);
            n += (int)g;
            tone_at += g;
        }
        if (k + 1 == QBCV_PCM_N) {
            l_psg(l, b, n);
            break;
        }
        uint32_t until = PCM_FIRST + (((uint32_t)(k + 1) * PCM_STEP) >> 8);
        int avail = (int)until - (int)l->t - (C_PSG + C_PSG_BYTE * n);
        bool color;
        unsigned s;
        int m = 0;
        bool two = e->names_done && next_run(e, &color, &s, &m, 7) && m <= 2 &&
                   avail >= 2 * C_RUN_ACT + C_BYTE_ACT * (m + 2);
        int base = avail - (two ? 2 : 1) * C_RUN_ACT, best = 0, best_left = 99;
        for (int r = 0; r < 3 && base - C_PSG_BYTE * r >= C_BYTE_ACT * (two ? m + 1 : 1); r++) {
            int left = (base - C_PSG_BYTE * r) % C_BYTE_ACT;
            if (left < best_left) { best_left = left; best = r; }
        }
        while (best--) b[n++] = e->pcm_bytes[k][2];     // (the last attenuator again: no change)
        l_psg(l, b, n);
        if (two) put_run(e, l, color, s, m);
        fill(e, l, until);
    }
    e->stats.pcm_frames++;
    e->resync = 2;
}

size_t qbcv_tv_frame(qbcv_t *e, uint8_t *out) {
    list_t l = {out, 0, C_START, true};
    if (e->pcm) pcm_list(e, &l);
    else plain_list(e, &l);
    l.t += C_END;
    l.b[l.n++] = 0;
    e->tone_n = 0;
    e->stats.tv_frames++;
    if (l.t > e->stats.t_max) e->stats.t_max = l.t;
    if (!e->dirty) e->stats.settled++;
    return l.n;
}

// ---- the sound -----------------------------------------------------------------------
// The DAC: the three tones at a period of 1, their attenuators as measured
// on the user's console (coleco/ladder.json), summed (Donkey Kong 0.1.2's,
// ../dkong/dkcv.c). qbdac3.h's 512 levels go from 0 to 2.40, each a triple
// of attenuators chosen as Movies' table is (tools/mkdac3.py: within 1.5
// levels of its level, neighbouring levels' triples alike, so a small change
// makes small partial sums between a sample's three writes). The sound rests
// at the middle (DAC_MID, 1.20). Up to 0.1.5 two tones made the DAC (128
// levels, 0 to 1.40): the third gives 1.7 times the room either side of
// the rest. The steps stay about as fine: neighbouring levels often share a
// triple (214 different ones in the 512), which keeps the partial sums small.
#define DAC_LEVELS QBDAC3_LEVELS
#define DAC_MID    255
#define DAC_HALF   255.0f           // the levels either side of DAC_MID
// The board's DAC swings +-0.2 of MAME's full scale (its route is 0.20), 6,553
// of 32,767: that comes to +-SCALE_LEVELS levels. MAME's mix sits at the
// DAC's level and jumps when a sound starts (the DAC rests at 0, a sound
// swings round 128): the high-pass (a pole at 15 Hz, as an amplifier's
// coupling) takes the rest level away, and the soft limit catches the
// first few milliseconds of a sound after the jump, where it can reach
// twice its swing. 0.1.6: 340 instead of 48 of the two-tone DAC's 128
// levels (113 of these), 3 times as loud (+9.6 dB): the game played some
// 13 dB under an ordinary ColecoVision cartridge (a game's square tones
// swing twice as far as a parked tone's level can). The speech and the DAC
// go up together, so their balance is MAME's as before, and the soft knee
// (straight to 3/4 of the 255 levels either side, then rounding off toward
// 255) takes the loudest moments: 3.9% of the scripted game's samples
// (1.2% before).
#ifndef SCALE_LEVELS
#define SCALE_LEVELS 340
#endif
#define LOUD_KNEE    191.0f         // the soft knee: 3/4 of the 255 levels either side
#define HP_SHIFT     6              // pole at 5,962 / (2 pi 64) = 15 Hz
static const float ladder[3][16] = {
    {1.0f, 0.7914f, 0.6320f, 0.5084f, 0.4019f, 0.3161f, 0.2459f, 0.1912f, 0.1396f, 0.1080f, 0.0844f, 0.0672f, 0.0524f, 0.0421f, 0.0310f, 0.0f},
    {1.0f, 0.7816f, 0.6125f, 0.4850f, 0.3925f, 0.3109f, 0.2416f, 0.1872f, 0.1373f, 0.1058f, 0.0828f, 0.0653f, 0.0533f, 0.0412f, 0.0306f, 0.0f},
    {1.0f, 0.7979f, 0.6229f, 0.4921f, 0.3942f, 0.3004f, 0.2348f, 0.1874f, 0.1419f, 0.1106f, 0.0846f, 0.0677f, 0.0534f, 0.0420f, 0.0328f, 0.0f}};
static uint8_t limit[512];                  // |level| (0-511) to 0-255: straight to LOUD_KNEE, then soft
static int16_t lq[3][16];                   // ladder in 1/16384ths, for put_sample's integer sums
static bool dac_ready;

float qbcv_dac_level(int a0, int a1, int a2) { return ladder[0][a0 & 15] + ladder[1][a1 & 15] + ladder[2][a2 & 15]; }

static void dac_init(void) {
    for (int i = 0; i < 512; i++) {
        float v = (float)i;
        if (v > LOUD_KNEE) v = LOUD_KNEE + (DAC_HALF - LOUD_KNEE) * (1.0f - expf(-(v - LOUD_KNEE) / (DAC_HALF - LOUD_KNEE)));
        limit[i] = (uint8_t)(v + 0.5f);
    }
    for (int c = 0; c < 3; c++)
        for (int a = 0; a < 16; a++) lq[c][a] = (int16_t)lrintf(ladder[c][a] * 16384.0f);
    dac_ready = true;
}

// a sample's three writes, in the order whose two partial sums (the chip
// between the writes, 52 T each) are nearest the new level. Written a,
// then b, then c: off the new level by |d_b + d_c|, then by |d_c|. In
// integers, the orders tried in turn and the first of equals kept (Cloak's
// clcv.c; about half the cycles of floats).
static const uint8_t order[6][3] = {{0, 1, 2}, {0, 2, 1}, {1, 0, 2}, {1, 2, 0}, {2, 0, 1}, {2, 1, 0}};
static inline int32_t iabs(int32_t x) { return x < 0 ? -x : x; }
static inline void put_sample(uint8_t *out, int *a0, int *a1, int *a2, uint16_t t) {
    const int w0 = t >> 8, w1 = t >> 4 & 15, w2 = t & 15;
    const int32_t d0 = lq[0][w0] - lq[0][*a0], d1 = lq[1][w1] - lq[1][*a1], d2 = lq[2][w2] - lq[2][*a2];
    const int32_t sum = d0 + d1 + d2;
    const int32_t f0 = iabs(sum - d0), f1 = iabs(sum - d1), f2 = iabs(sum - d2);
    const int32_t l0 = iabs(d0), l1 = iabs(d1), l2 = iabs(d2);
    int32_t best = f0 + l2, v;
    int pick = 0;
    if ((v = f0 + l1) < best) { best = v; pick = 1; }
    if ((v = f1 + l2) < best) { best = v; pick = 2; }
    if ((v = f1 + l0) < best) { best = v; pick = 3; }
    if ((v = f2 + l1) < best) { best = v; pick = 4; }
    if ((v = f2 + l0) < best) pick = 5;
    const uint32_t b = (uint32_t)(0x90 | w0) | (uint32_t)(0xB0 | w1) << 8 | (uint32_t)(0xD0 | w2) << 16;
    out[0] = (uint8_t)(b >> 8 * order[pick][0]);
    out[1] = (uint8_t)(b >> 8 * order[pick][1]);
    out[2] = (uint8_t)(b >> 8 * order[pick][2]);
    *a0 = w0; *a1 = w1; *a2 = w2;
}

void qbcv_sound(qbcv_t *e, const int16_t *s, int n) {
    if (!dac_ready) dac_init();
    e->tone_n = 0;
    if (n <= 0) {
        if (e->pcm) {                       // the DAC let go: tones 1 and 2 silent
            static const uint8_t off[] = {0x9F, 0xBF, 0xDF};
            memcpy(e->tone_bytes, off, sizeof off);
            e->tone_n = sizeof off;
            e->pcm = false;
        }
        return;
    }
    if (!e->pcm) {                          // tones 1 and 2 become the DAC
        e->pcm = true;
        e->pcm_gain = 0;
        e->hp_x = s[0];
        e->hp_y = 0;
        e->dac_att[0] = e->dac_att[1] = e->dac_att[2] = 15;     // (as the lists before left them)
    }
    // Every list, not just the first: tones 1 and 2 parked at a period of 1,
    // tone 0 and the noise silent. One byte the console misreads can turn on
    // a voice nothing writes again (Pac-Man had a low buzz under the game
    // until RESET); now it lasts a list at most. Since 0.1.6 the rest of the
    // chip too (tone 0's period, the noise's control), so every register is
    // written each list: nine PSG bytes.
    static const uint8_t park[] = {0x81, 0x00, 0xA1, 0x00, 0xC1, 0x00, 0xE4, 0xFF};   // (the attenuators: every sample's)
    memcpy(e->tone_bytes, park, sizeof park);
    e->tone_n = sizeof park;
    // (the state in locals: the byte stores below could alias e's fields)
    int32_t hx = e->hp_x, hy = e->hp_y, gain = e->pcm_gain;
    int a0 = e->dac_att[0], a1 = e->dac_att[1], a2 = e->dac_att[2];
    uint32_t clipped = 0;
    for (int k = 0; k < QBCV_PCM_N; k++) {
        int32_t x = s[k < n ? k : n - 1];
        hy += ((x - hx) << 8) - (hy >> HP_SHIFT);
        hx = x;
        int32_t v = (hy >> 8) * SCALE_LEVELS / 6553;
        int32_t a = v < 0 ? -v : v;
        if (a > LOUD_KNEE) clipped++;
        a = limit[a > 511 ? 511 : a];
        int32_t lvl = DAC_MID + (v < 0 ? -a : a);
        // (the DAC's rest is 1.7 times the two tones': up to it over 43 ms, as steep as before)
        if (gain < 32 && !(k & 7)) gain++;
        lvl = lvl * gain / 32;
        put_sample(e->pcm_bytes[k], &a0, &a1, &a2, qb_dac3[lvl < 0 ? 0 : lvl > DAC_LEVELS - 1 ? DAC_LEVELS - 1 : lvl]);
    }
    e->hp_x = hx;
    e->hp_y = hy;
    e->pcm_gain = (uint8_t)gain;
    e->dac_att[0] = (uint8_t)a0;
    e->dac_att[1] = (uint8_t)a1;
    e->dac_att[2] = (uint8_t)a2;
    e->stats.clipped += clipped;
}

void qbcv_init(qbcv_t *e) {
    // VRAM as it is isn't known: color byte 0 is one no picture wants (its
    // colors are 1-15), so every color byte goes in, and with it every
    // pattern byte the picture needs (a place in one color needs none)
    memset(e, 0, sizeof *e);
    e->dirty = true;
    e->bands = (1u << (QBCV_BYTES / 256)) - 1;
    if (!colors_ready) colors_init();
    if (!dac_ready) dac_init();
}
