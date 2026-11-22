// license:BSD-3-Clause
// copyright-holders:Olivier Galibert
//
// m6502.c -- the NMOS 6502 as MAME 0.288 emulates it (src/devices/cpu/m6502,
// m6502.cpp and om6502.lst), for the Q*bert sound board. m6502_ops.h is made
// from MAME's instruction list by tools/m6502gen.py; this is the rest of
// m6502_device: its registers, the helpers the list calls and execute_run().
// Each read or write is one cycle, and a timeslice can end after any of
// them, as in MAME.
//
// MAME's license (BSD-3-Clause) is in README.md.
#include "m6502.h"

#include <stddef.h>

enum { F_N = 0x80, F_V = 0x40, F_E = 0x20, F_B = 0x10, F_D = 0x08, F_I = 0x04, F_Z = 0x02, F_C = 0x01 };
#define STATE_RESET 0xff00

static uint16_t m_PC, m_NPC, m_PPC, m_SP, m_TMP;
static uint8_t m_A, m_X, m_Y, m_P, m_TMP2, m_IR;
static bool m_nmi_state, m_irq_state, m_apu_irq_state, m_v_state, m_nmi_pending, m_irq_taken;
static bool m_inhibit_interrupts;
static int m_inst_state, m65_sub;
static int m65_icount, m65_cycles_running;
static uint64_t m65_totalcycles;
void (*m65_trace)(void);

// the RIOT's RAM and the ROM straight (most reads), the rest through the
// board (one function, not inlined: the ops' code stays half the size)
static __attribute__((noinline)) uint8_t read(uint16_t adr) {
	if (!(adr & 0x7200)) return qb_riot_ram[adr & 0x7f];
	if ((adr & 0x7000) == 0x7000) return qb_snd_rom[adr & 0x0fff];
	return qb_snd_read(adr);
}
static inline uint8_t read_sync(uint16_t adr) { return read(adr); }
static inline uint8_t read_arg(uint16_t adr) { return read(adr); }
static inline void write(uint16_t adr, uint8_t val) { qb_snd_write(adr, val); }
static inline uint8_t read_pc(void) { return read_arg(m_PC); }

static inline bool page_changing(uint16_t base, int delta) { return ((base + delta) ^ base) & 0xff00; }
static inline uint16_t set_l(uint16_t base, uint8_t val) { return (base & 0xff00) | val; }
static inline uint16_t set_h(uint16_t base, uint8_t val) { return (base & 0x00ff) | (val << 8); }
static inline void dec_SP(void) { m_SP = set_l(m_SP, m_SP - 1); }
static inline void inc_SP(void) { m_SP = set_l(m_SP, m_SP + 1); }

static inline __attribute__((always_inline)) void prefetch_start(void) { m_NPC = m_PC; }
static inline __attribute__((always_inline)) void prefetch_end(void) {
	if ((m_nmi_pending || ((m_irq_state || m_apu_irq_state) && !(m_P & F_I))) && !m_inhibit_interrupts) {
		m_irq_taken = true;
		m_IR = 0x00;
	} else
		m_PC++;
}
static inline __attribute__((always_inline)) void prefetch_end_noirq(void) { m_PC++; }

static inline __attribute__((always_inline)) void set_nz(uint8_t v) {
	m_P &= ~(F_Z | F_N);
	if (v & 0x80) m_P |= F_N;
	if (!v) m_P |= F_Z;
}

static void do_adc_d(uint8_t val) {
	uint8_t c = m_P & F_C ? 1 : 0;
	m_P &= ~(F_N | F_V | F_Z | F_C);
	uint8_t al = (m_A & 15) + (val & 15) + c;
	if (al > 9) al += 6;
	uint8_t ah = (m_A >> 4) + (val >> 4) + (al > 15);
	if (!(uint8_t)(m_A + val + c)) m_P |= F_Z;
	else if (ah & 8) m_P |= F_N;
	if (~(m_A ^ val) & (m_A ^ (ah << 4)) & 0x80) m_P |= F_V;
	if (ah > 9) ah += 6;
	if (ah > 15) m_P |= F_C;
	m_A = (ah << 4) | (al & 15);
}
static void do_adc_nd(uint8_t val) {
	uint16_t sum = m_A + val + (m_P & F_C ? 1 : 0);
	m_P &= ~(F_N | F_V | F_Z | F_C);
	if (!(uint8_t)(sum)) m_P |= F_Z;
	else if ((int8_t)(sum) < 0) m_P |= F_N;
	if (~(m_A ^ val) & (m_A ^ sum) & 0x80) m_P |= F_V;
	if (sum & 0xff00) m_P |= F_C;
	m_A = sum;
}
static void do_adc(uint8_t val) { if (m_P & F_D) do_adc_d(val); else do_adc_nd(val); }
static void do_arr_nd(void) {
	bool c = m_P & F_C;
	m_P &= ~(F_N | F_Z | F_C | F_V);
	m_A >>= 1;
	if (c) m_A |= 0x80;
	if (!m_A) m_P |= F_Z;
	else if ((int8_t)(m_A) < 0) m_P |= F_N;
	if (m_A & 0x40) m_P |= F_V | F_C;
	if (m_A & 0x20) m_P ^= F_V;
}
static void do_arr_d(void) {
	bool c = m_P & F_C;
	m_P &= ~(F_N | F_Z | F_C | F_V);
	uint8_t a = m_A >> 1;
	if (c) a |= 0x80;
	if (!a) m_P |= F_Z;
	else if ((int8_t)(a) < 0) m_P |= F_N;
	if ((a ^ m_A) & 0x40) m_P |= F_V;
	if ((m_A & 0x0f) >= 0x05) a = ((a + 6) & 0x0f) | (a & 0xf0);
	if ((m_A & 0xf0) >= 0x50) { a += 0x60; m_P |= F_C; }
	m_A = a;
}
static void do_arr(void) { if (m_P & F_D) do_arr_d(); else do_arr_nd(); }
static void do_cmp(uint8_t val1, uint8_t val2) {
	m_P &= ~(F_N | F_Z | F_C);
	uint16_t r = val1 - val2;
	if (!r) m_P |= F_Z;
	else if ((int8_t)(r) < 0) m_P |= F_N;
	if (!(r & 0xff00)) m_P |= F_C;
}
static void do_sbc_d(uint8_t val) {
	uint8_t c = m_P & F_C ? 0 : 1;
	m_P &= ~(F_N | F_V | F_Z | F_C);
	uint16_t diff = m_A - val - c;
	uint8_t al = (m_A & 15) - (val & 15) - c;
	uint8_t ah = (m_A >> 4) - (val >> 4) - ((int8_t)(al) < 0);
	if (!(uint8_t)(diff)) m_P |= F_Z;
	else if (diff & 0x80) m_P |= F_N;
	if ((m_A ^ val) & (m_A ^ diff) & 0x80) m_P |= F_V;
	if (!(diff & 0xff00)) m_P |= F_C;
	if ((int8_t)(al) < 0) al -= 6;
	if ((int8_t)(ah) < 0) ah -= 6;
	m_A = (ah << 4) | (al & 15);
}
static void do_sbc_nd(uint8_t val) {
	uint16_t diff = m_A - val - (m_P & F_C ? 0 : 1);
	m_P &= ~(F_N | F_V | F_Z | F_C);
	if (!(uint8_t)(diff)) m_P |= F_Z;
	else if ((int8_t)(diff) < 0) m_P |= F_N;
	if ((m_A ^ val) & (m_A ^ diff) & 0x80) m_P |= F_V;
	if (!(diff & 0xff00)) m_P |= F_C;
	m_A = diff;
}
static void do_sbc(uint8_t val) { if (m_P & F_D) do_sbc_d(val); else do_sbc_nd(val); }
static void do_bit(uint8_t val) {
	m_P &= ~(F_N | F_Z | F_V);
	uint8_t r = m_A & val;
	if (!r) m_P |= F_Z;
	if (val & 0x80) m_P |= F_N;
	if (val & 0x40) m_P |= F_V;
}
static uint8_t do_asl(uint8_t v) {
	m_P &= ~(F_N | F_Z | F_C);
	uint8_t r = v << 1;
	if (!r) m_P |= F_Z;
	else if ((int8_t)(r) < 0) m_P |= F_N;
	if (v & 0x80) m_P |= F_C;
	return r;
}
static uint8_t do_lsr(uint8_t v) {
	m_P &= ~(F_N | F_Z | F_C);
	if (v & 1) m_P |= F_C;
	v >>= 1;
	if (!v) m_P |= F_Z;
	return v;
}
static uint8_t do_ror(uint8_t v) {
	bool c = m_P & F_C;
	m_P &= ~(F_N | F_Z | F_C);
	if (v & 1) m_P |= F_C;
	v >>= 1;
	if (c) v |= 0x80;
	if (!v) m_P |= F_Z;
	else if ((int8_t)(v) < 0) m_P |= F_N;
	return v;
}
static uint8_t do_rol(uint8_t v) {
	bool c = m_P & F_C;
	m_P &= ~(F_N | F_Z | F_C);
	if (v & 0x80) m_P |= F_C;
	v <<= 1;
	if (c) v |= 0x01;
	if (!v) m_P |= F_Z;
	else if ((int8_t)(v) < 0) m_P |= F_N;
	return v;
}

#include "m6502_ops.h"

static inline void do_exec(void) {
	m65_ops[m_inst_state == STATE_RESET ? 256 : (m_inst_state & 0xff)]();
}

void m65_init(void) {
	m_PPC = m_PC = m_NPC = 0;
	m_A = 0x00; m_X = 0x80; m_Y = 0x00; m_P = 0x36; m_SP = 0x0100;
	m_TMP = 0; m_TMP2 = 0; m_IR = 0;
	m_nmi_state = m_irq_state = m_apu_irq_state = m_v_state = false;
	m_nmi_pending = m_irq_taken = false;
	m_inst_state = STATE_RESET;
	m65_sub = 0;
	m_inhibit_interrupts = false;
	m65_totalcycles = 0;
}

void m65_reset(void) {
	m_inst_state = STATE_RESET;
	m65_sub = 0;
	m_nmi_pending = false;
	m_irq_taken = false;
	m_inhibit_interrupts = false;
}

m65_idle_t m65_idle;

// A wait loop the board names (m65_idle) gone round many times at once: on
// coming back to its first instruction from its last, with no interrupt
// to take (the lines move only between timeslices, MAME's way, and the
// loop writes nothing that moves them) and the board's ok(), what the
// loop reads and writes is as it was the time before, so each time round
// is the last again: the same cycles, registers and writes. All but the
// last time round in the timeslice are counted off, and that one runs.
static inline void idle_skip(uint16_t from) {
	if (from != m65_idle.from || m_NPC != m65_idle.pc || m_nmi_pending || m_irq_state || m_apu_irq_state ||
	    m_inhibit_interrupts || m65_icount <= m65_idle.cycles || !m65_idle.ok(m_A, m_X, m_Y, m_P))
		return;
	m65_icount -= ((m65_icount - 1) / m65_idle.cycles) * m65_idle.cycles;
}

int m65_run(int cycles) {
	m65_cycles_running = cycles;
	m65_icount = cycles;
	if (m65_sub)
		do_exec();
	while (m65_icount > 0) {
		if (m_inst_state < 0xff00) {
			uint16_t from = m_PPC;
			m_PPC = m_NPC;
			m_inst_state = m_IR;
			if (m65_trace) m65_trace();
			else if (m65_idle.ok) idle_skip(from);
		}
		do_exec();
	}
	int ran = m65_cycles_running - m65_icount;
	m65_totalcycles += (uint64_t)ran;
	return ran;
}

void m65_abort(void) {
	m65_cycles_running -= m65_icount;
	m65_icount = 0;
}

int m65_done(void) { return m65_cycles_running - m65_icount; }
uint64_t m65_total(void) { return m65_totalcycles + (uint64_t)(m65_cycles_running - m65_icount); }

void m65_set_irq(int state) { m_irq_state = state != 0; }
void m65_set_nmi(int state) {
	// don't accept NMI edge at exactly the same time RESET is cleared
	if (!m_nmi_state && state && m65_total())
		m_nmi_pending = true;
	m_nmi_state = state != 0;
}

void m65_regs(m65_regs_t *r) {
	r->pc = m_NPC; r->sp = m_SP; r->a = m_A; r->x = m_X; r->y = m_Y; r->p = m_P;
}
