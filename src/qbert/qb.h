// license:BSD-3-Clause
// copyright-holders:Fabrice Frances, Nicola Salmoria, Aaron Giles
//
// qb.h -- the Gottlieb Q*bert board as MAME 0.288 emulates it (gottlieb.cpp,
// gottlieb_a.cpp, mos6530.cpp, votrax.cpp, the i86 and m6502 cores), with
// MAME's scheduler for the two CPUs so both run the cycles MAME's do.
#ifndef QB_BOARD_H
#define QB_BOARD_H

#include <stdbool.h>
#include <stdint.h>

#define QB_W 256                        // the raw screen, before MAME's ROT270
#define QB_H 240

typedef struct {
	const uint8_t *maincpu;             // 24K, 0xa000-0xffff: qb-rom2, qb-rom1, qb-rom0
	const uint8_t *sound;               // 4K, 0x7000-0x7fff: qb-snd1, qb-snd2
	const uint8_t *bgtiles;             // 8K: qb-bg0, qb-bg1
	const uint8_t *sprites;             // 32K: qb-fg3, qb-fg2, qb-fg1, qb-fg0 (or 16K: below)
	const uint8_t *sc01a;               // 512 bytes, the Votrax's ROM, or NULL (no speech)
	// sprites holds only each ROM's upper 4K (16K in all): the lower halves
	// are 0xFF, 0xFF, 0xFF and 0x00 in MAME's set (gottlieb.cpp says so; the
	// CRC-32s the cart checks make it so), and are made from that
	bool sprites_upper;
} qb_roms_t;

// inputs, as MAME's ports read (active high, IN1 bit 6 is service, active low)
typedef struct {
	uint8_t dsw;                        // 0x02: demo sounds on, kicker on, upright
	uint8_t in1;                        // 0x40: start1 0x01, start2 0x02, coin1 0x04, coin2 0x08
	uint8_t in4;                        // 0x01 down-right, 0x02 up-left, 0x04 up-right, 0x08 down-left
} qb_inputs_t;

extern qb_inputs_t qb_in;               // read by the CPU when it reads the ports
extern uint8_t qb_nvram[0x1000];        // 0x0000-0x0fff, battery-backed

void qb_init(const qb_roms_t *roms);    // power on (NVRAM as it is in qb_nvram)
bool qb_frame(void);                    // run to the next VBLANK start; false on a watchdog reset

// The cart's way: run to the 8088's cycle `until` (5 MHz from power on),
// stopping at the first of MAME's timeslice ends at or past it, so the
// board runs just as it does under qb_frame(). Returns the VBLANKs passed;
// qb_on_vblank, if set, is called at each, when the picture is whole.
uint32_t qb_run_to(uint64_t until);
uint64_t qb_time(void);                 // where the board is, in 8088 cycles
bool qb_watchdog(void);                 // the watchdog went off since the last call
extern void (*qb_on_vblank)(void);

// the picture of the frame just finished: pens per raw pixel, and the colors
extern uint8_t qb_fb[QB_H][QB_W];
extern uint8_t qb_line_pal[QB_H];       // which of qb_pal[] each line was drawn with
extern uint16_t qb_pal[4][16];          // 0x0RGB, 4 bits each, MAME's resistor weights give 8 bits
extern uint8_t qb_npal;
extern const uint8_t qb_weight[16];     // 4-bit level to 8-bit, as MAME's combine_weights
extern uint32_t qb_frames;              // VBLANKs so far
// the 8 x 8 pixel cells of qb_fb (bit c of qb_dirty[b]: x 8c to 8c + 7, y
// 8b to 8b + 7) the frame just finished changed from the one before (all of
// them when it can't tell)
#define QB_BANDS (QB_H / 8)
extern uint32_t qb_dirty[QB_BANDS];
// true: the next frame is drawn whole into qb_fb, whatever changed (set it
// when something else has drawn there: the cart's settings page)
extern bool qb_redraw_all;

// sound: MAME's mix (DAC 0.20 + Votrax 0.80), box-filtered to the rate set here
void qb_audio_rate(uint32_t hz);
void qb_audio_rate_q8(uint32_t hz_q8);  // the same, in 256ths of a hertz
int qb_audio_take(int16_t *out, int max);    // samples ready, full scale +-32767 = MAME's +-1.0
bool qb_speech(void);                   // the sc01a ROM is there
void qb_speech_skip(bool on);           // cart: the Votrax's filters skipped while silent (the same samples)
uint8_t qb_knocks(void);                // knocker rising edges since the last call

// for the tests
typedef struct {
	void (*main_insn)(void);            // before each 8088 instruction (MAME's trace)
	void (*snd_insn)(void);             // before each 6502 instruction
	void (*dac_w)(uint64_t sndcycle, uint8_t v);
	void (*votrax_w)(uint64_t sndcycle, uint8_t v);
	void (*clock_w)(uint64_t sndcycle, uint8_t v);
	void (*sound_w)(uint64_t maincycle, uint8_t v);
	void (*vt_sample)(float s);         // each Votrax stream sample, MAME's rate
} qb_hooks_t;
extern qb_hooks_t qb_hooks;
uint64_t qb_main_cycles(void);
uint64_t qb_snd_cycles(void);
uint8_t qb_main_peek(uint16_t a);       // RAM and the write-only areas, no side effects
extern uint8_t qb_ram[0x2000];          // 0x1000-0x2fff
extern uint8_t qb_spriteram[0x100];
extern uint8_t qb_videoram[0x400];
extern uint8_t qb_paletteram[0x20];
extern uint8_t qb_riot_ram[0x80];
void qb_main_regs(uint16_t r[13]);       // CS IP AX BX CX DX SI DI BP SP DS ES SS
bool qb_idle_skip(bool on);             // both CPUs' wait loops, each run in one step (on by default)

#endif
