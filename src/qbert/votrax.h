// license:BSD-3-Clause
// copyright-holders:Olivier Galibert
//
// votrax.h -- the Votrax SC-01-A as MAME 0.288 simulates it (votrax.cpp).
// The board (qb.c) keeps the chip's timer and its stream position; this is
// the chip: its phone ROM, its counters and its analog filters.
#ifndef QB_VOTRAX_H
#define QB_VOTRAX_H

#include <stdbool.h>
#include <stdint.h>

#ifndef VT_REAL
#define VT_REAL double                  // MAME's; the cart builds with float
#endif
typedef VT_REAL vt_real;

void vt_init(const uint8_t *rom, uint32_t clock);  // rom: sc01a.bin, 512 bytes
void vt_reset(void);                    // device_reset (without the A/R callback)
void vt_set_clock(uint32_t clock);      // device_clock_changed, after the stream is brought up to date
uint32_t vt_clock(void);
void vt_phone(uint8_t phone);           // write(): the phone latch
uint8_t vt_phone_latched(void);
bool vt_inflection_would_change(uint8_t data);
bool vt_inflection(uint8_t data);       // inflection_w (bring the stream up to date first if it changes)
void vt_phone_commit(void);
uint32_t vt_phone_ticks(void);          // main clock ticks from commit to A/R
float vt_sample(void);                  // the next stream sample (MAME's sound_stream_update, one sample)
float vt_sample_skip(void);             // the cart's: the same samples, the filters skipped while silent and repeating
extern uint32_t vt_skipped;             // samples vt_sample_skip made without the filters (tests)

#endif
