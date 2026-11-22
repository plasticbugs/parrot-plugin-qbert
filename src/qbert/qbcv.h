// qbcv: the cart's side of Q*bert on the ColecoVision. Portable C (no
// pico-sdk), used by the plugin and by the Mac tests.
//
// The console runs gbkernel (coleco/gbcv/kernel/gbkernel.asm): each TV
// frame it takes a command list from the cart and runs it. This makes those
// lists, from the board's picture and sound (qb.h):
//
//   once:                         qbcv_init(e)
//   at each VBLANK the cart uses: qbcv_picture(e, qb_fb, qb_line_pal, qb_pal, qb_npal, dirty)
//                                 (or qbcv_canvas for a message)
//   each list:                    qbcv_sound(e, samples, QBCV_PCM_N)
//                                 len = qbcv_tv_frame(e, list)
//
// The picture. MAME shows the board's 256 x 240 turned a quarter (ROT270):
// 240 wide and 256 high. That is scaled by 3/4 both ways to 180 x 192, in
// the middle of the TMS9918's 256 x 192 (38 columns of black either side):
// of each 4 lines or columns, the 1st and 4th are kept and the 2nd and 3rd
// become one: the one unlike both its neighbors if one is (a stroke one
// pixel wide survives, light on dark or dark on light), else the first. The TMS9918 shows it in Graphics II, each
// 8 x 1 in two colors: the two most used in it, the others to the nearer.
// The board's 4,096 colors go to the TMS9918's 15 by the nearest in OKLab,
// except that pen 0 (the background) and pens 1 to 4 (the cubes' three
// faces and their target color) always get colors no other pen has.
//
// A list carries the bytes that differ from what the console holds, as many
// as the frame has time for: a picture that needs more takes two or three
// frames, and the newest is the one going in (swcv's way, ../starwars).
//
// The sound. The board's DAC and Votrax, mixed as MAME mixes them, go out
// as QBCV_PCM_N samples a list through two of the SN76489's tones parked
// at a period of 1, their two attenuators summed as a DAC (the measured
// ladder, coleco/ladder.json, plain rounding): Star Wars' speech, all the
// time. The console runs the lists back to back, never waiting for the
// vertical blank, so a list's length is the sample clock: QBCV_LIST_T T,
// 100 samples, 5,962 a second. The plugin runs the board for just that time
// between lists, so the game keeps the board's speed.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define QBCV_W      256
#define QBCV_H      192
#define QBCV_BYTES  6144            // pattern bytes, and as many color bytes
#define QBCV_LIST_MAX 3000
#define QBCV_PCM_N  100             // samples a list
#define QBCV_LIST_T 60036           // a list's length in the console's T (3,579,545 a second)
#define QBCV_PIC_X  38              // the picture's left column (180 wide)
#define QBCV_PIC_W  180
// the board's 8088 cycles (5 MHz) in a list, << 16: QBCV_LIST_T * 5e6 / 3579545
#define QBCV_LIST_CYCLES_Q16 ((uint64_t)QBCV_LIST_T * 5000000u * 65536u / 3579545u)
// the samples' rate, << 8: QBCV_PCM_N lists' worth a second
#define QBCV_RATE_Q8 ((uint32_t)((uint64_t)QBCV_PCM_N * 3579545u * 256u / QBCV_LIST_T))

#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#define QBCV_HOT __attribute__((section(".time_critical.qbcv")))
#else
#define QBCV_HOT
#endif

typedef struct {
    uint32_t tv_frames, pictures, pat_bytes, col_bytes, runs, refreshed, pcm_frames;
    uint32_t settled;               // lists that ended with nothing left to send
    uint32_t t_max;                 // the longest list, in T
    uint32_t palettes;              // color mappings made
    uint32_t clipped;               // samples the limiter took in
} qbcv_stats_t;

typedef struct {
    uint16_t rgb[16];               // the board's 0x0RGB
    uint8_t tms[16];                // as TMS9918 colors
    bool used;
} qbcv_pal_t;

typedef struct {
    // the console's VRAM as the lists so far leave it, and the newest picture
    uint8_t vram_pat[QBCV_BYTES], vram_col[QBCV_BYTES];
    uint8_t want_pat[QBCV_BYTES], want_col[QBCV_BYTES];
    bool names_done;
    uint16_t names_at;
    uint16_t cursor;                // where the next list's scan starts
    uint16_t refresh_at;
    bool dirty;                     // want differs from vram somewhere (or may)
    uint32_t bands;                 // the same, for each band of 8 lines (256 bytes)

    qbcv_pal_t pals[8];             // color mappings made, the newest first
    uint8_t pal_next;
    // the last picture's colors (only what changed is made again while they stay)
    bool pic_valid;
    uint8_t pic_npal;
    uint8_t pic_tms[4][16];         // the colors the picture was made in (palette_lut's)
    uint8_t pic_line_pal[240];

    // the sound
    bool pcm;                       // the lists carry samples (the game is on)
    uint8_t pcm_gain;               // 0-32: the DAC comes up over the first lists
    int32_t hp_x, hp_y;             // the high-pass's last input and output (<< 8)
    uint8_t pcm_bytes[QBCV_PCM_N][3];  // each sample's three attenuators, in the order written
    uint8_t dac_att[3];             // the attenuators as the last sample left them
    uint8_t tone_bytes[12];
    uint8_t tone_n;
    uint8_t resync;
    qbcv_stats_t stats;
} qbcv_t;

void qbcv_init(qbcv_t *e);

// a new picture: the board's (qb.h's qb_fb, qb_line_pal, qb_pal, qb_npal).
// dirty: the 8 x 8 cells of fb that changed since the last call, QBCV_BANDS
// of 32 (qb.h's qb_dirty, or'ed over the frames between); all of it again
// whatever dirty says when the colors changed or a message came between
#define QBCV_BANDS 30
void qbcv_picture(qbcv_t *e, const uint8_t fb[240][256], const uint8_t *line_pal, const uint16_t pal[][16], int npal,
                  const uint32_t *dirty);
// a new picture: 256 x 192 pixels, a TMS9918 color each (1-15); for messages
void qbcv_canvas(qbcv_t *e, const uint8_t *px);
// a board color (0x0RGB) as the nearest TMS9918 color (tests)
uint8_t qbcv_nearest(uint16_t rgb);

// The next list's sound: n samples of the board's mix (qb_audio_take, MAME's
// +-1.0 as +-32767) at QBCV_RATE_Q8; n = 0: none (a message: the console
// waits for the vertical blank again, and the DAC is let go)
void qbcv_sound(qbcv_t *e, const int16_t *s, int n);

// the next list into out (QBCV_LIST_MAX bytes); returns its length
size_t qbcv_tv_frame(qbcv_t *e, uint8_t *out);

// the picture the console shows once the lists so far have run, a TMS9918
// color a pixel (tests, previews)
void qbcv_screen(const qbcv_t *e, uint8_t *px);
// the picture wanted (qbcv_picture's), the same way
void qbcv_wanted(const qbcv_t *e, uint8_t *px);
// bytes the console still needs (tests; a whole scan)
uint32_t qbcv_backlog(const qbcv_t *e);
// the DAC's level for an attenuator pair (tests: the lists' sound as a WAV)
float qbcv_dac_level(int att0, int att1, int att2);
// the TMS9918's colors as 0xRRGGBB (previews)
extern const uint32_t qbcv_tms_rgb[16];
