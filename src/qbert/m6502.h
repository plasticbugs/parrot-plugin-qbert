// license:BSD-3-Clause
// copyright-holders:Olivier Galibert
//
// m6502.h -- the NMOS 6502 as MAME 0.288 emulates it, for the Q*bert sound
// board. m6502.c has the details.
#ifndef QB_M6502_H
#define QB_M6502_H

#include <stdbool.h>
#include <stdint.h>

// the board's (qb.c): each call is one bus cycle. Reads of the RIOT's RAM
// and the ROM are made here, from these (the map's: RAM where A9 and A12-A14
// are 0, ROM at 0x7000-0x7fff, both through the 15-bit mask)
uint8_t qb_snd_read(uint16_t adr);
void qb_snd_write(uint16_t adr, uint8_t val);
extern uint8_t qb_riot_ram[0x80];
extern const uint8_t *qb_snd_rom;

void m65_init(void);                    // power on (MAME's init())
void m65_reset(void);                   // MAME's device_reset()
int m65_run(int cycles);                // run a timeslice: the cycles it ran
void m65_abort(void);                   // MAME's abort_timeslice()
int m65_done(void);                     // cycles run so far in this timeslice
uint64_t m65_total(void);               // MAME's total_cycles()
void m65_set_irq(int state);            // execute_set_input
void m65_set_nmi(int state);

// a wait loop to go round in one step (m6502.c's idle_skip): its first
// instruction's address, its last's, the cycles once round, and the
// board's test that the loop would go round again (the registers as they
// are at its first instruction); ok NULL: none
typedef struct {
	uint16_t pc, from;
	int cycles;
	bool (*ok)(uint8_t a, uint8_t x, uint8_t y, uint8_t p);
} m65_idle_t;
extern m65_idle_t m65_idle;

typedef struct { uint16_t pc, sp; uint8_t a, x, y, p; } m65_regs_t;
void m65_regs(m65_regs_t *r);
extern void (*m65_trace)(void);         // a test's per-instruction hook (MAME's trace)

#endif
