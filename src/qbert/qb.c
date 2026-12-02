// license:BSD-3-Clause
// copyright-holders:Fabrice Frances, Nicola Salmoria, Aaron Giles, Curt Coder, smf, Dirk Best, Vas Crabb, Couriersud
//
// qb.c -- the Gottlieb Q*bert board as MAME 0.288 emulates it, in C for the
// cart:
//
//   gottlieb.cpp (Fabrice Frances, Nicola Salmoria, Aaron Giles): the main
//     board's memory map, inputs, palette, background and sprites
//   gottlieb_a.cpp (Aaron Giles): the rev. 1 sound/speech board, its map
//     and the DAC and Votrax mix
//   mos6530.cpp (Curt Coder): the 6532 RIOT on the sound board
//   dac.cpp (smf): the MC1408 DAC's levels
//   input_merger.cpp (Dirk Best, Vas Crabb): the sound board's NMI lines
//   resnet.cpp (Couriersud): the palette's resistor weights
//   schedule.cpp, diexec.cpp, screen.cpp, watchdog.cpp (Aaron Giles): how
//     MAME runs the two CPUs in timeslices, its timers, VBLANK, input line
//     events and the watchdog
//
// MAME runs the 8088 and the 6502 in turns up to the next timer, and a
// write that has to reach the other CPU (a sound command, an interrupt
// line) ends the writer's timeslice. That decides on which cycle each CPU
// sees what the other did, so this keeps MAME's timers and timeslices as
// they are, with MAME's attotime arithmetic, and the two CPUs then run the
// same cycles as MAME's. MAME's license (BSD-3-Clause) is in README.md.
#include "qb.h"

#include <string.h>

#include "m6502.h"
#include "votrax.h"

// ---------------------------------------------------------------------------
// attotime (src/emu/attotime.h)

typedef struct { int32_t s; int64_t a; } at_t;
#define AS_PER_SEC 1000000000000000000LL
#define AT_NEVER_S 1000000000
static const at_t at_zero = { 0, 0 };
static const at_t at_never = { AT_NEVER_S, 0 };

static inline bool at_is_never(at_t t) { return t.s >= AT_NEVER_S; }
static inline at_t at_add(at_t x, at_t y) {
	if (at_is_never(x) || at_is_never(y)) return at_never;
	at_t r = { x.s + y.s, x.a + y.a };
	if (r.a >= AS_PER_SEC) { r.a -= AS_PER_SEC; r.s++; }
	if (r.s >= AT_NEVER_S) return at_never;
	return r;
}
static inline at_t at_sub(at_t x, at_t y) {
	if (at_is_never(x)) return at_never;
	at_t r = { x.s - y.s, x.a - y.a };
	if (r.a < 0) { r.a += AS_PER_SEC; r.s--; }
	return r;
}
static inline int at_cmp(at_t x, at_t y) {
	if (x.s != y.s) return x.s < y.s ? -1 : 1;
	if (x.a != y.a) return x.a < y.a ? -1 : 1;
	return 0;
}
static inline at_t at_as(int64_t a) { at_t r = { 0, a }; return r; }
// floor(a * f / 1e18) for 0 <= a < 1e18, without 128-bit sums
static inline uint64_t mul_frac(int64_t a, uint32_t f) {
	uint64_t ah = (uint64_t)a / 1000000000u, al = (uint64_t)a % 1000000000u;
	uint64_t x = ah * f, y = al * f;
	uint64_t q1 = x / 1000000000u, r1 = x % 1000000000u;
	return q1 + (r1 * 1000000000u + y) / (uint64_t)AS_PER_SEC;
}
static inline uint64_t at_ticks(at_t t, uint32_t f) { return (uint64_t)t.s * f + mul_frac(t.a, f); }
static inline at_t at_from_ticks(uint64_t ticks, uint32_t f) {
	static uint32_t last_f;             // (HZ_TO_ATTOSECONDS of the last frequency: a 64-bit division saved)
	static int64_t last_aspt;
	if (f != last_f) { last_f = f; last_aspt = AS_PER_SEC / f; }
	int64_t aspt = last_aspt;
	if (ticks < f) return at_as((int64_t)ticks * aspt);
	at_t r = { (int32_t)(ticks / f), (int64_t)(ticks % f) * aspt };
	return r;
}

// ---------------------------------------------------------------------------
// the machine

#define MAIN_CLOCK 5000000u             // XTAL(15'000'000) / 3
#define SND_CLOCK 894886u               // XTAL(3'579'545) / 4, as a u32
#define PIX_AS 200000000000LL           // HZ_TO_ATTOSECONDS(XTAL(20'000'000) / 4)
#define HTOTAL 318
#define VTOTAL 256
#define VBSTART 240
#define SCAN_AS (PIX_AS * HTOTAL)
#define FRAME_AS (SCAN_AS * VTOTAL)
#define VBLANK_AS (SCAN_AS * (VTOTAL - VBSTART))

static const qb_roms_t *roms;
qb_inputs_t qb_in = { 0x02, 0x40, 0x00 };
uint8_t qb_nvram[0x1000];
uint8_t qb_ram[0x2000];
uint8_t qb_spriteram[0x100];
uint8_t qb_videoram[0x400];
static uint8_t charram[0x1000];
uint8_t qb_paletteram[0x20];
uint8_t qb_riot_ram[0x80];
static bool bg_priority, flip_x, flip_y;
static uint8_t knocker_prev, knocks;
static int watchdog_counter;
static bool watchdog_fired;
qb_hooks_t qb_hooks;
static bool idle_on = true;

// ---------------------------------------------------------------------------
// the scheduler (src/emu/schedule.cpp, src/emu/diexec.cpp)

typedef struct {
	at_t local;                         // m_localtime
	int64_t aspc;                       // m_attoseconds_per_cycle
	uint32_t cps;                       // m_cycles_per_second
	int divshift;
	uint32_t divisor;
	uint64_t total;                     // m_totalcycles
} exec_t;

static int i88_icount(void);
static int i88_cycles_running(void);
static void i88_abort(void);
static int i88_run(int cycles);
static void i88_nmi(int state);

static exec_t ex[2];                    // 0: maincpu, 1: audiocpu (MAME's device order)
static int executing = -1;

enum {
	TM_VBSTART, TM_VBEND, TM_SCAN0, TM_SND50, TM_RIOT, TM_VOTRAX,
	TM_SYNC,                            // temporary timers (MAME's synchronize()) from here
	TM_COUNT = TM_SYNC + 16
};
enum { SY_SOUND, SY_MAIN_NMI, SY_SND_IRQ, SY_SND_NMI, SY_MERGER };

typedef struct {
	at_t expire, period;
	uint32_t seq;
	bool enabled, used;
	int type, param;
} tmr_t;

static tmr_t tm[TM_COUNT];
static uint32_t tm_seq;
static at_t basetime;
static bool in_callback;
static int cb_timer;
static at_t cb_expire;
static bool cb_modified;
static const int64_t quantum = AS_PER_SEC / 60; // the 60 Hz default quantum

static void exec_init(exec_t *e, uint32_t clock) {
	e->local = at_zero;
	e->cps = clock;
	e->aspc = AS_PER_SEC / clock;
	int64_t attos = e->aspc;
	e->divshift = 0;
	while (attos >= (1LL << 31)) { e->divshift++; attos >>= 1; }
	e->divisor = (uint32_t)attos;
	e->total = 0;
}

static int cpu_done(int n) { return n == 0 ? i88_cycles_running() - i88_icount() : m65_done(); }

static inline at_t cycles_to_at(const exec_t *e, uint64_t c) {
	if (c < e->cps) return at_as((int64_t)c * e->aspc);
	at_t r = { (int32_t)(c / e->cps), (int64_t)(c % e->cps) * e->aspc };
	return r;
}

// machine().time(): the timer's time in a callback, the running CPU's time, else the base
static at_t now(void) {
	if (in_callback) return cb_expire;
	if (executing >= 0) return at_add(ex[executing].local, cycles_to_at(&ex[executing], (uint64_t)cpu_done(executing)));
	return basetime;
}

static int head(void) {
	int h = -1;
	for (int i = 0; i < TM_COUNT; i++) {
		if (!tm[i].used || !tm[i].enabled) continue;
		if (h < 0) { h = i; continue; }
		int c = at_cmp(tm[i].expire, tm[h].expire);
		if (c < 0 || (c == 0 && tm[i].seq < tm[h].seq)) h = i;
	}
	return h;
}

static at_t head_expire(void) {
	int h = head();
	return h < 0 ? at_never : tm[h].expire;
}

static void abort_timeslice(void) {
	if (executing == 0) i88_abort();
	else if (executing == 1) m65_abort();
}

static void tm_insert(int i) {
	tm[i].seq = ++tm_seq;
	if (in_callback && i == cb_timer) cb_modified = true;
	if (head() == i) abort_timeslice();
}

static void tm_adjust(int i, at_t delay, int param) {
	tmr_t *t = &tm[i];
	t->used = true;
	t->enabled = true;
	t->param = param;
	t->period = at_never;
	t->expire = at_add(now(), delay);
	if (at_is_never(t->expire)) t->enabled = false;
	tm_insert(i);
}

static void synchronize(int type, int param) {
	for (int i = TM_SYNC; i < TM_COUNT; i++) {
		if (tm[i].used) continue;
		tm[i].type = type;
		tm_adjust(i, at_zero, param);
		return;
	}
}

static at_t tm_remaining(int i) {
	if (!tm[i].enabled) return at_never;
	at_t n = now();
	if (at_cmp(tm[i].expire, n) < 0) return at_zero;
	return at_sub(tm[i].expire, n);
}

// ---------------------------------------------------------------------------
// the 8088's side of the board

static void sound_command(uint8_t data);
static void video_control_w(uint8_t data);

static inline uint8_t main_rd(uint32_t a) {
	switch (a >> 12) {
	case 0x0: return qb_nvram[a];
	case 0x1: case 0x2: return qb_ram[a - 0x1000];
	case 0x3: return (a & 0x800) ? qb_videoram[a & 0x3ff] : 0;     // sprite RAM is write-only
	case 0x4: return charram[a & 0xfff];
	case 0x5:
		if (!(a & 0x800)) return 0;                                 // palette RAM is write-only
		switch (a & 7) {
		case 0: return qb_in.dsw;
		case 1: return qb_in.in1;
		case 2: case 3: return 0xff;                                // trackball, not used
		case 4: return qb_in.in4;
		default: return 0;
		}
	case 0x6: case 0x7: case 0x8: case 0x9: return 0;
	default: return roms->maincpu[a - 0xa000];
	}
}

static inline void main_wr(uint32_t a, uint8_t d) {
	switch (a >> 12) {
	case 0x0: qb_nvram[a] = d; break;
	case 0x1: case 0x2: qb_ram[a - 0x1000] = d; break;
	case 0x3:
		if (a & 0x800) qb_videoram[a & 0x3ff] = d;
		else qb_spriteram[a & 0xff] = d;
		break;
	case 0x4: charram[a & 0xfff] = d; break;
	case 0x5:
		if (!(a & 0x800)) { qb_paletteram[a & 0x1f] = d; break; }
		switch (a & 7) {
		case 0: watchdog_counter = 16; break;                       // watchdog reset
		case 1: break;                                              // analog reset (trackball)
		case 2: sound_command(d); break;
		case 3: {                                                   // qbert_output_w
			video_control_w(d & ~0x20);
			uint8_t knock = (d >> 5) & 1;
			if (knock & ~knocker_prev) knocks++;
			knocker_prev = knock;
			break;
		}
		}
		break;
	default: break;
	}
}

#define I88_RD(a) main_rd(a)
#define I88_WR(a, d) main_wr(a, d)
#define I88_TRACE_HOOK() do { if (qb_hooks.main_insn) qb_hooks.main_insn(); } while (0)
#define I88_IDLE_HOOK() (idle_on && !qb_hooks.main_insn && idle_hook())
static bool idle_hook(void);
#include "i8088_core.h"

// The attract and game loops wait for the VBLANK interrupt in
//   B36D: cmp ax,[80h]   (15 cycles)
//   B371: je  B36D       (16 cycles)
// and nothing changes [80h] until the interrupt, which comes between
// timeslices. So the rest of the timeslice goes round the same way each
// time: this runs it in one step and stops on the instruction and cycle
// MAME's would, with the flags the compare leaves.
static bool idle_hook(void) {
	if (m_ip != 0xb36d || m_sregs[CS] != 0 || m_sregs[DS] != 0 || m_fire_trap || m_TF) return false;
	uint16_t v = (uint16_t)(qb_nvram[0x80] | qb_nvram[0x81] << 8);
	if (m_regs.w[AX] != v) return false;
	m_CarryVal = 0; m_OverVal = 0; m_AuxVal = 0; m_SignVal = 0; m_ZeroVal = 0; m_ParityVal = 0;
	m_src = v; m_dst = v;
	if (m_icount > 31) m_icount -= ((m_icount - 1) / 31) * 31;
	if (m_icount <= 15) { m_icount -= 15; m_ip = 0xb371; m_prev_ip = 0xb36d; }
	else { m_icount -= 31; m_prev_ip = 0xb371; }
	return true;
}

// ---------------------------------------------------------------------------
// the sound board: 6532 RIOT (mos6530.cpp), DAC, Votrax, and their glue

static struct {
	uint8_t pa_in, pa_out, pa_ddr, pa7, pa7_dir;
	uint8_t pb_out, pb_ddr;
	bool ie_timer, irq_timer, ie_edge, irq_edge;
	uint8_t timershift;
	bool spinning;
	at_t timeout;
} riot;

static uint32_t merger_state;           // the "nmi" input merger (any high)
static bool vt_ar = true;               // the Votrax's A/R line
static uint8_t dac_code;

static void riot_irq_cb(int state) { synchronize(SY_SND_IRQ, state); }
static void merger_in(int bit, int state) { synchronize(SY_MERGER, bit << 1 | (state ? 1 : 0)); }

static void riot_update_irq(void) {
	int state = 0;
	if (riot.ie_timer && riot.irq_timer) state = 1;
	if (riot.ie_edge && riot.irq_edge) state = 1;
	riot_irq_cb(state);
}

static void riot_update_pb(void) {
	uint8_t data = (riot.pb_out & riot.pb_ddr) | (riot.pb_ddr ^ 0xff);
	merger_in(0, !((data >> 7) & 1));   // PB7, inverted, to the NMI merger
}

static void riot_edge_detect(void) {
	uint8_t data = (riot.pa_out & riot.pa_ddr) | (riot.pa_in & ~riot.pa_ddr);
	uint8_t state = (data >> 7) & 1;
	if ((riot.pa7 ^ state) && !(riot.pa7_dir ^ state) && !riot.irq_edge) {
		riot.irq_edge = true;
		riot_update_irq();
	}
	riot.pa7 = state;
}

static void riot_timer_start(uint8_t data) {
	riot.spinning = false;
	at_t cur = now();
	uint64_t target = at_ticks(cur, SND_CLOCK) + 1 + ((uint64_t)data << riot.timershift);
	tm_adjust(TM_RIOT, at_sub(at_from_ticks(target, SND_CLOCK), cur), 0);
}

static uint8_t riot_get_timer(void) {
	uint8_t shift = riot.spinning ? 0 : riot.timershift;
	at_t rem = tm_remaining(TM_RIOT);
	int64_t remain = at_is_never(rem) ? 0 : (int64_t)at_ticks(rem, SND_CLOCK);
	uint8_t val = (uint8_t)(remain >> shift);
	return (remain & ((1 << shift) - 1)) ? val : (uint8_t)(val - 1);
}

static void riot_timer_end(void) {
	if (!riot.spinning) {
		riot.timeout = now();
		riot.irq_timer = true;
		riot_update_irq();
	}
	riot.spinning = true;
	tm_adjust(TM_RIOT, at_from_ticks(256, SND_CLOCK), 0);
}

static uint8_t riot_timer_r(bool ie) {
	uint8_t data = riot_get_timer();
	// IRQ is not cleared when reading at the same time IRQ is raised
	at_t half = at_as((AS_PER_SEC / (2 * SND_CLOCK)));
	if (at_cmp(riot.timeout, at_sub(now(), half)) < 0) {
		riot.irq_timer = false;
		if (riot.spinning) riot_timer_start(data);
	}
	riot.ie_timer = ie;
	riot_update_irq();
	return data;
}

static uint8_t riot_io_r(uint8_t o) {
	switch (o & 7) {
	case 0: return (riot.pa_out & riot.pa_ddr) | (riot.pa_in & ~riot.pa_ddr);
	case 1: return riot.pa_ddr;
	case 2: {
		// SB1: the DIP switches, and the Votrax's A/R on bit 7 through an
		// IPT_CUSTOM field with default 0x80, which MAME's ioport inverts
		uint8_t in = 0x7f | (vt_ar ? 0 : 0x80);
		return (riot.pb_out & riot.pb_ddr) | (in & ~riot.pb_ddr);
	}
	case 3: return riot.pb_ddr;
	case 4: case 6: return riot_timer_r((o & 8) != 0);
	default: {                                                      // 5, 7: IRQ flags
		uint8_t data = (riot.irq_timer ? 0x80 : 0) | (riot.irq_edge ? 0x40 : 0);
		if (riot.irq_edge) { riot.irq_edge = false; riot_update_irq(); }
		return data;
	}
	}
}

// The sound program waits for a command in
//   7035: cli / lda #0 / sta $20 / sta $23 / lda $8202 / and #$40 / bne 7046
//   7046: sei / lda $21 / bne 704d / beq 7035          (29 cycles)
// and only its IRQ handler (a command) sets $21. Port B's bit 6 is a DIP
// switch's. m6502.c's idle_skip goes round it in one step.
static bool snd_idle_ok(uint8_t a, uint8_t x, uint8_t y, uint8_t p) {
	(void)x; (void)y;
	return a == 0 && (p & 0x06) == 0x06 && !qb_riot_ram[0x20] && !qb_riot_ram[0x21] && !qb_riot_ram[0x23] &&
	       (riot_io_r(2) & 0x40);
}

static void riot_io_w(uint8_t o, uint8_t d) {
	if (!(o & 4)) {
		switch (o & 3) {
		case 0: riot.pa_out = d; riot_edge_detect(); break;
		case 1: riot.pa_ddr = d; riot_edge_detect(); break;
		case 2: riot.pb_out = d; riot_update_pb(); break;
		case 3: riot.pb_ddr = d; riot_update_pb(); break;
		}
		return;
	}
	if (o & 0x10) {                                                 // 0x14-0x17, 0x1c-0x1f: the timer
		static const uint8_t timershift[4] = { 0, 3, 6, 10 };
		bool ie = (o & 8) != 0;
		riot.timershift = timershift[o & 3];
		riot_timer_start(d);
		riot.irq_timer = false;
		riot.ie_timer = ie;
		riot_update_irq();
	} else {                                                        // 0x04-0x07, 0x0c-0x0f: edge detect
		riot.pa7_dir = o & 1;
		riot.ie_edge = (o & 2) != 0;
		riot_update_irq();
	}
}

// --- the Votrax's stream and timer

enum { T_COMMIT_PHONE, T_END_OF_PHONE };
static uint32_t vt_rate;                // the stream's sample rate, u32(clock / 18.0)
static uint64_t vt_next;                // the next sample index to make
static uint64_t vt_t_fx;                // its time, sound cycles 48.16 (only where vt_place needs it)
static uint32_t vt_step_fx;             // a sample's length, the same way
static bool vt_skip;

static void audio_vt(float s);
static uint64_t snd_now_fx(void);
static void vt_place(void);

static void vt_update(void) {           // m_stream->update()
	if (!roms->sc01a) return;
	at_t t = now();
	if (t.s == 0 && t.a == 0) return;
	uint64_t idx = at_ticks(t, vt_rate);
	if (vt_next > idx) return;
	uint32_t n = (uint32_t)(idx + 1 - vt_next);
	vt_next = idx + 1;
	void (*hook)(float) = qb_hooks.vt_sample;
	if (vt_skip)
		while (n--) {
			float s = vt_sample_skip();
			if (hook) hook(s);
			audio_vt(s);
		}
	else
		while (n--) {
			float s = vt_sample();
			if (hook) hook(s);
			audio_vt(s);
		}
}

static void vt_ar_cb(void) { merger_in(1, vt_ar); }

// Without the SC-01-A's ROM (MAME won't start without it; the plugin does)
// the chip's timing goes on, so the sound board's speech code runs as it
// would, with every phone NOROM_DURATION long (the ROM gives each a length)
// and nothing heard.
#define NOROM_DURATION 20               // of the ROM's 0-127: 65 ms at 720 kHz
static uint32_t norom_clock;
static uint32_t vclock(void) { return roms->sc01a ? vt_clock() : norom_clock; }

static void votrax_data_w(uint8_t data) {
	if (roms->sc01a) {
		if (vt_inflection_would_change(data >> 6)) { vt_update(); vt_inflection(data >> 6); }
		vt_update();
		vt_phone(~data & 0x3f);
	}
	vt_ar = false;
	vt_ar_cb();
	if (!tm[TM_VOTRAX].enabled || tm[TM_VOTRAX].param != T_COMMIT_PHONE)
		tm_adjust(TM_VOTRAX, at_from_ticks(72, vclock()), T_COMMIT_PHONE);
}

static void speech_clock_w(uint8_t data) {
	if (data < 0x40) data = 0x40;
	uint32_t newfreq = 950000u + (uint32_t)((int)data - 0xa0) * 5500u;
	if (newfreq == vclock()) return;
	vt_update();
	if (tm[TM_VOTRAX].enabled) {
		uint64_t remaining = at_ticks(tm_remaining(TM_VOTRAX), vclock());
		// MAME's adjust() here leaves out the param, so it goes back to 0,
		// T_COMMIT_PHONE: a clock change while a phone plays commits it again
		tm_adjust(TM_VOTRAX, at_from_ticks(remaining, newfreq), T_COMMIT_PHONE);
	}
	if (!roms->sc01a) {
		norom_clock = newfreq;
		return;
	}
	vt_set_clock(newfreq);
	uint32_t rate = (uint32_t)(newfreq / 18.0);
	if (rate != vt_rate) {
		// set_sample_rate: output_buffer_flat::resample puts the buffer's
		// write point at now's sample at the new rate, so that sample is
		// made next (the old rate's sample at now was made already, so the
		// chip makes one more sample at every new rate than the time gives)
		vt_rate = rate;
		vt_next = at_ticks(now(), vt_rate);
		vt_step_fx = (uint32_t)(((uint64_t)SND_CLOCK << 16) / vt_rate);
		vt_t_fx = (vt_next / vt_rate) * ((uint64_t)SND_CLOCK << 16)
		        + (vt_next % vt_rate) * ((uint64_t)SND_CLOCK << 16) / vt_rate;   // sample k is at k / rate
		vt_place();
	}
}

static void votrax_phone_tick(int param) {
	vt_update();
	if (param == T_COMMIT_PHONE) {
		uint64_t ticks = 16u * (NOROM_DURATION * 4u + 1u) * 4u * 9u + 2u;     // votrax.cpp's phone length
		if (roms->sc01a) {
			vt_phone_commit();
			ticks = vt_phone_ticks();
		}
		tm_adjust(TM_VOTRAX, at_from_ticks(ticks, vclock()), T_END_OF_PHONE);
	} else {
		vt_ar = true;
	}
	vt_ar_cb();
}

// --- the 6502's map (gottlieb_sound_speech_r1_device::r1_map)

static void audio_dac(uint8_t code);

const uint8_t *qb_snd_rom;

uint8_t qb_snd_read(uint16_t adr) {
	uint16_t a = adr & 0x7fff;
	if (a < 0x1000) {
		if (!(a & 0x0200)) return qb_riot_ram[a & 0x7f];
		return riot_io_r(a & 0x1f);
	}
	if (a >= 0x6000) return a >= 0x7000 ? roms->sound[a - 0x7000] : 0;
	return 0xff;
}

void qb_snd_write(uint16_t adr, uint8_t val) {
	uint16_t a = adr & 0x7fff;
	switch (a >> 12) {
	case 0:
		if (!(a & 0x0200)) qb_riot_ram[a & 0x7f] = val;
		else riot_io_w(a & 0x1f, val);
		break;
	case 1:
		if (qb_hooks.dac_w) qb_hooks.dac_w(ex[1].total + (uint64_t)m65_done(), val);
		audio_dac(val);
		break;
	case 2:
		if (qb_hooks.votrax_w) qb_hooks.votrax_w(ex[1].total + (uint64_t)m65_done(), val);
		votrax_data_w(val);
		break;
	case 3:
		if (qb_hooks.clock_w) qb_hooks.clock_w(ex[1].total + (uint64_t)m65_done(), val);
		speech_clock_w(val);
		break;
	default: break;
	}
}

static void sound_command(uint8_t data) {
	if (qb_hooks.sound_w) qb_hooks.sound_w(ex[0].total + (uint64_t)cpu_done(0), data);
	synchronize(SY_SOUND, data);
}

// ---------------------------------------------------------------------------
// sound out: MAME's mix (DAC 0.20, Votrax 0.80), each output sample the
// average of what the two streams made during it

// output samples being summed, a power of 2: what the two streams make
// between flushes (a frame, or a qb_run_to(): 17 ms) must fit, or the
// guard below hands out samples one stream hasn't reached (816 at 48 kHz,
// 100 at the cart's 5,962 Hz)
#ifndef QB_NBIN
#define QB_NBIN 1024
#endif
#define NBIN QB_NBIN
static uint32_t aud_hz = 6000;
static uint64_t aud_period_fx;          // sound cycles per output sample, 48.16
static uint64_t aud_dac_fx;             // the DAC is summed up to here (sound cycles, 48.16)
static float aud_dac_level;             // MAME's -1..1 times 0.20
static uint64_t aud_emit_bin;           // the next output sample to hand out
static float bin_dac[NBIN], bin_vt[NBIN];
static uint16_t bin_vn[NBIN];
#ifndef QB_AUD_RING                     // samples made, not taken yet: a power of 2 (more than a flush makes)
#define QB_AUD_RING 1024
#endif
#define AUD_RING QB_AUD_RING
static int16_t aud_ring[AUD_RING];
static uint32_t aud_w, aud_r;

static uint64_t aud_dac_bin, aud_dac_bin_end;
static void aud_place(void);

static uint64_t vt_time_fx(void);

void qb_audio_rate(uint32_t hz) {
	if (aud_period_fx) vt_t_fx = vt_time_fx();
	aud_hz = hz;
	aud_period_fx = ((uint64_t)SND_CLOCK << 16) / hz;
	aud_place();
}

void qb_audio_rate_q8(uint32_t hz_q8) {
	if (aud_period_fx) vt_t_fx = vt_time_fx();
	aud_hz = hz_q8 >> 8;
	aud_period_fx = ((uint64_t)SND_CLOCK << 24) / hz_q8;
	aud_place();
}

static void aud_emit_to(uint64_t bin) {
	float len = (float)(uint32_t)aud_period_fx * (1.0f / 65536.0f);
	while (aud_emit_bin < bin) {
		int k = (int)(aud_emit_bin & (NBIN - 1));
		float v = bin_dac[k] / len;
		if (bin_vn[k]) v += 0.80f * bin_vt[k] / (float)bin_vn[k];
		int s = (int)(v * 32767.0f);
		if (s > 32767) s = 32767;
		if (s < -32767) s = -32767;
		if (aud_w - aud_r < AUD_RING) aud_ring[aud_w++ % AUD_RING] = (int16_t)s;
		bin_dac[k] = 0; bin_vt[k] = 0; bin_vn[k] = 0;
		aud_emit_bin++;
	}
}

// (the DAC's bin and where it ends kept as it goes: no 64-bit divisions,
// but at a new rate)
static void aud_dac_to(uint64_t t_fx) {
	while (aud_dac_fx < t_fx) {
		uint64_t bin = aud_dac_bin;
		uint64_t end = t_fx < aud_dac_bin_end ? t_fx : aud_dac_bin_end;
		if (bin >= aud_emit_bin + NBIN) aud_emit_to(bin - NBIN + 1);
		// (below 2^24: exact as a float, with no double arithmetic, which the cart's FPU hasn't)
		bin_dac[bin & (NBIN - 1)] += aud_dac_level * ((float)(uint32_t)(end - aud_dac_fx) * (1.0f / 65536.0f));
		aud_dac_fx = end;
		if (end == aud_dac_bin_end) {
			aud_dac_bin++;
			aud_dac_bin_end += aud_period_fx;
		}
	}
}

static uint64_t snd_now_fx(void) {
	uint64_t c = ex[1].total + (executing == 1 ? (uint64_t)m65_done() : 0);
	return c << 16;
}

static void audio_dac(uint8_t code) {
	aud_dac_to(snd_now_fx());
	dac_code = code;
	aud_dac_level = 0.20f * (-1.0f + 2.0f * (float)code / 256.0f);
}

// the Votrax's next sample's bin, and its time into it (a bin is below
// 2^32 in 48.16 sound cycles at any output rate above 14 Hz)
static uint64_t vt_bin;
static uint32_t vt_off;

static uint64_t vt_time_fx(void) { return vt_bin * aud_period_fx + vt_off; }

static void vt_place(void) {             // vt_bin, vt_off from vt_t_fx (rare: a new rate)
	vt_bin = vt_t_fx / aud_period_fx;
	vt_off = (uint32_t)(vt_t_fx - vt_bin * aud_period_fx);
}

static void audio_vt(float s) {
	uint64_t bin = vt_bin;
	uint32_t period = (uint32_t)aud_period_fx;
	vt_off += vt_step_fx;
	while (vt_off >= period) {
		vt_off -= period;
		vt_bin++;
	}
	if (bin < aud_emit_bin) bin = aud_emit_bin;
	if (bin >= aud_emit_bin + NBIN) aud_emit_to(bin - NBIN + 1);
	bin_vt[bin & (NBIN - 1)] += s;
	bin_vn[bin & (NBIN - 1)]++;
}

static void aud_place(void) {            // the bins from the times, at a new rate
	aud_dac_bin = aud_dac_fx / aud_period_fx;
	aud_dac_bin_end = (aud_dac_bin + 1) * aud_period_fx;
	vt_place();
}

static void aud_flush(void) {           // hand out what both streams have passed
	aud_dac_to(snd_now_fx());
	uint64_t done = aud_dac_bin;
	if (roms->sc01a && vt_bin < done) done = vt_bin;
	aud_emit_to(done);
}

int qb_audio_take(int16_t *out, int max) {
	int n = 0;
	while (n < max && aud_r != aud_w) out[n++] = aud_ring[aud_r++ % AUD_RING];
	return n;
}

// ---------------------------------------------------------------------------
// video (gottlieb.cpp's screen_update, with MAME's partial updates)

const uint8_t qb_weight[16] = { 0, 16, 33, 49, 70, 86, 102, 119, 136, 153, 169, 185, 206, 222, 239, 255 };
uint8_t qb_fb[QB_H][QB_W];
uint8_t qb_line_pal[QB_H];
uint16_t qb_pal[4][16];
uint8_t qb_npal;
uint32_t qb_frames;
static int last_partial;
static at_t vblank_start_time;

static void snap_palette(void) {
	uint16_t p[16];
	for (int i = 0; i < 16; i++)
		p[i] = (uint16_t)((qb_paletteram[2 * i + 1] & 0x0f) << 8 | qb_paletteram[2 * i]);   // 0x0RGB
	if (qb_npal && !memcmp(p, qb_pal[qb_npal - 1], sizeof p)) return;
	if (qb_npal == 4) qb_npal = 3;
	memcpy(qb_pal[qb_npal++], p, sizeof p);
}

// each byte's 8 bits as 8 nibbles of 0 or 1 (a sprite plane's row of 8 pixels)
static uint32_t spread[256];

static void video_init(void) {
	for (int b = 0; b < 256; b++) {
		uint32_t v = 0;
		for (int i = 0; i < 8; i++)
			if (b & (0x80 >> i)) v |= 1u << (28 - 4 * i);
		spread[b] = v;
	}
}

static const uint32_t all_cells[QB_BANDS] = {
	~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u,
	~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u};

// cells: the 8 x 8 pixel cells to draw (bit c of cells[b]: x 8c to 8c + 7,
// y 8b to 8b + 7)
static void draw_bg(int y0, int y1, bool opaque, const uint32_t *cells) {
	for (int y = y0; y <= y1; y++) {
		uint32_t cols = cells[y >> 3];
		if (!cols) continue;
		int ty = flip_y ? 255 - y : y;
		uint8_t *row = qb_fb[y];
		const uint8_t *vr = qb_videoram + (ty >> 3) * 32, *tiles = roms->bgtiles + (ty & 7) * 4;
		for (; cols; cols &= cols - 1) {
			int col = __builtin_ctz(cols);
			int tx = flip_x ? 31 - col : col;
			const uint8_t *t = tiles + vr[tx] * 32;
			uint8_t *d = row + col * 8;
			if (opaque && !flip_x) {
				// the 8 pens, a nibble each, the high one first: the 4 bytes' high
				// and low nibbles, interleaved
				uint32_t w;
				memcpy(&w, t, 4);
				uint32_t hi = w >> 4 & 0x0f0f0f0fu, lo = w & 0x0f0f0f0fu;
				uint32_t p0 = (hi & 0xff) | (lo & 0xff) << 8 | (hi & 0xff00) << 8 | (lo & 0xff00) << 16;
				uint32_t p1 = (hi >> 16 & 0xff) | (lo >> 16 & 0xff) << 8 | (hi >> 24) << 16 | (lo >> 24) << 24;
				memcpy(d, &p0, 4);
				memcpy(d + 4, &p1, 4);
				continue;
			}
			uint8_t src[8];
			for (int i = 0; i < 4; i++) { src[2 * i] = t[i] >> 4; src[2 * i + 1] = t[i] & 15; }
			for (int i = 0; i < 8; i++) {
				uint8_t p = src[flip_x ? 7 - i : i];
				if (opaque || p) d[i] = p;
			}
		}
	}
}

static uint32_t sprite_cols(const uint8_t *s);

// cells: as draw_bg's, the pixels outside them left as they are (they have
// these sprites already, in this order)
static void draw_sprites(int y0, int y1, const uint32_t *cells) {
	const uint8_t *g = roms->sprites;
	for (int offs = 0; offs < 256; offs += 4) {
		// (cells other than all of them come only unflipped: sprite_cols is right for them)
		uint32_t scols = cells == all_cells ? ~0u : sprite_cols(qb_spriteram + offs);
		int sx = qb_spriteram[offs + 1] - 4;
		int sy = qb_spriteram[offs] - 13;
		int code = 255 ^ qb_spriteram[offs + 2];
		if (flip_x) sx = 233 - sx;
		if (flip_y) sy = 228 - sy;
		if (sy > y1 || sy + 15 < y0) continue;
		for (int dy = 0; dy < 16; dy++) {
			int y = sy + dy;
			if (y < y0 || y > y1) continue;
			uint32_t cols = cells[y >> 3];
			if (!(cols & scols)) continue;
			int r = flip_y ? 15 - dy : dy;
			uint8_t h3, h2, h1, h0, l3, l2, l1, l0;
			if (!roms->sprites_upper) {
				const uint8_t *p0 = g + code * 32 + r * 2;
				h3 = p0[0]; h2 = p0[0x2000]; h1 = p0[0x4000]; h0 = p0[0x6000];
				l3 = p0[1]; l2 = p0[0x2001]; l1 = p0[0x4001]; l0 = p0[0x6001];
			} else if (code >= 128) {
				const uint8_t *p0 = g + (code - 128) * 32 + r * 2;
				h3 = p0[0]; h2 = p0[0x1000]; h1 = p0[0x2000]; h0 = p0[0x3000];
				l3 = p0[1]; l2 = p0[0x1001]; l1 = p0[0x2001]; l0 = p0[0x3001];
			} else {
				h3 = h2 = h1 = l3 = l2 = l1 = 0xff;
				h0 = l0 = 0;
			}
			if (!(h3 | h2 | h1 | h0 | l3 | l2 | l1 | l0)) continue;
			// the 16 pens as nibbles, the leftmost highest (planes fg3 .. fg0: bits 3 .. 0)
			uint32_t half[2] = {spread[h3] << 3 | spread[h2] << 2 | spread[h1] << 1 | spread[h0],
			                    spread[l3] << 3 | spread[l2] << 2 | spread[l1] << 1 | spread[l0]};
			uint8_t *row = qb_fb[y];
			for (int dx = 0; dx < 16; dx++) {
				int x = sx + dx;
				if (x < 8 || x > 255 || !(cols >> (x >> 3) & 1)) continue;
				int c = flip_x ? 15 - dx : dx;
				uint8_t pen = (uint8_t)(half[c >> 3] >> (28 - 4 * (c & 7)) & 15);
				if (pen) row[x] = pen;
			}
		}
	}
}

// What changed since the last frame, so that only that is drawn again: the
// 8 x 8 pixel cells with a tile that changed or a sprite that moved, came or
// went, in either frame. A frame drawn in more than one part (MAME's partial
// updates), with the background in front, or flipped, is drawn whole. The
// pens drawn don't depend on the colors, so new colors are for qbcv to see.
// In the cells left alone the picture is the last frame's, which is this
// one's there: the sprites are all drawn again, in order, over every cell
// drawn.
#ifndef QB_REDRAW_ALL                   // 1: every frame drawn whole (the tests' check of the above)
#define QB_REDRAW_ALL 0
#endif
uint32_t qb_dirty[QB_BANDS];
static uint8_t prev_vram[0x400], prev_spr[0x100];
bool qb_redraw_all = true;              // (qb.h)

static uint32_t sprite_cols(const uint8_t *s) {
	int x0 = s[1] - 4, x1 = x0 + 15;
	if (x0 < 0) x0 = 0;
	if (x1 > 255) x1 = 255;
	uint32_t lo = (uint32_t)x0 >> 3, hi = (uint32_t)x1 >> 3;
	return (hi == 31 ? 0xffffffffu : (2u << hi) - 1) & ~((1u << lo) - 1);
}

static void sprite_cells(const uint8_t *s, uint32_t *cells) {      // (not flipped)
	int y0 = s[0] - 13, y1 = y0 + 15;
	if (y0 < 0) y0 = 0;
	if (y1 > QB_H - 1) y1 = QB_H - 1;
	if (y1 < y0) return;
	uint32_t cols = sprite_cols(s);
	for (int b = y0 >> 3; b <= y1 >> 3; b++) cells[b] |= cols;
}

static void render(int y0, int y1) {
	if (y0 > y1) return;
	snap_palette();
	for (int y = y0; y <= y1; y++) qb_line_pal[y] = (uint8_t)(qb_npal - 1);
	bool whole = y0 == 0 && y1 == QB_H - 1, simple = !bg_priority && !flip_x && !flip_y;
	const uint32_t *cells = all_cells;
	if (!QB_REDRAW_ALL && whole && simple && !qb_redraw_all && qb_npal == 1) {
		memset(qb_dirty, 0, sizeof qb_dirty);
		for (int i = 0; i < QB_BANDS * 32; i += 4) {           // a tile row a band (the last two are below the screen)
			uint32_t a, b;
			memcpy(&a, qb_videoram + i, 4);
			memcpy(&b, prev_vram + i, 4);
			if (a == b) continue;
			for (int k = 0; k < 4; k++)
				if (qb_videoram[i + k] != prev_vram[i + k]) qb_dirty[i >> 5] |= 1u << ((i + k) & 31);
		}
		for (int o = 0; o < 256; o += 4)
			if (qb_spriteram[o] != prev_spr[o] || qb_spriteram[o + 1] != prev_spr[o + 1] || qb_spriteram[o + 2] != prev_spr[o + 2]) {
				sprite_cells(qb_spriteram + o, qb_dirty);
				sprite_cells(prev_spr + o, qb_dirty);
			}
		cells = qb_dirty;
	}
	if (!bg_priority) draw_bg(y0, y1, true, cells);
	else for (int y = y0; y <= y1; y++) memset(qb_fb[y], 0, QB_W);
	draw_sprites(y0, y1, cells);
	if (bg_priority) draw_bg(y0, y1, false, all_cells);
	if (!whole || cells == all_cells) memcpy(qb_dirty, all_cells, sizeof qb_dirty);
	qb_redraw_all = !(whole && simple);
	memcpy(prev_vram, qb_videoram, sizeof prev_vram);
	memcpy(prev_spr, qb_spriteram, sizeof prev_spr);
}

static int vpos(void) {
	int64_t delta = at_sub(now(), vblank_start_time).a;
	delta += PIX_AS / 2;
	int v = (int)(delta / SCAN_AS);
	return (VBSTART + v) % VTOTAL;
}

static void update_partial(int scanline) {
	if (scanline < last_partial) return;
	int y1 = scanline < QB_H - 1 ? scanline : QB_H - 1;
	if (last_partial <= y1) render(last_partial, y1);
	last_partial = scanline + 1;
}

static void video_control_w(uint8_t data) {
	if (bg_priority != (bool)(data & 1)) update_partial(vpos());
	bg_priority = data & 1;
	flip_x = (data >> 1) & 1;
	flip_y = (data >> 2) & 1;
}

// ---------------------------------------------------------------------------
// timer callbacks

static bool frame_done;

static at_t time_until_pos(int v) {
	v += VTOTAL - VBSTART;
	v %= VTOTAL;
	int64_t target = (int64_t)v * SCAN_AS;
	int64_t cur = at_sub(now(), vblank_start_time).a;
	if (target <= cur + PIX_AS / 2) target += FRAME_AS;
	while (target <= cur) target += FRAME_AS;
	return at_as(target - cur);
}

static void cb_vbstart(void) {
	vblank_start_time = now();
	update_partial(QB_H - 1);           // video().frame_update()
	qb_frames++;
	frame_done = true;
	if (qb_on_vblank) qb_on_vblank();
	if (--watchdog_counter == 0) watchdog_fired = true;
	synchronize(SY_MAIN_NMI, 1);        // screen_vblank -> the 8088's NMI
	tm_adjust(TM_VBSTART, time_until_pos(VBSTART), 0);
	tm_adjust(TM_VBEND, at_sub(at_add(vblank_start_time, at_as(VBLANK_AS)), now()), 0);
}

static void cb_vbend(void) { synchronize(SY_MAIN_NMI, 0); }

static void cb_scan0(void) {
	last_partial = 0;
	qb_npal = 0;
	tm_adjust(TM_SCAN0, time_until_pos(0), 0);
}

static void cb_sync(int type, int param) {
	switch (type) {
	case SY_SOUND: {                    // gottlieb_sound_r1_device::write_sync
		uint8_t pa0_5 = ~param & 0x3f;
		uint8_t pa7 = (param & 0x0f) != 0xf;
		riot.pa_in = (riot.pa_in & ~0xbf) | ((pa0_5 | pa7 << 7) & 0xbf);
		riot_edge_detect();
		break;
	}
	case SY_MAIN_NMI: i88_nmi(param); break;
	case SY_SND_IRQ: m65_set_irq(param); break;
	case SY_SND_NMI: m65_set_nmi(param); break;
	case SY_MERGER: {
		int bit = param >> 1;
		if (((merger_state >> bit) & 1) != (uint32_t)(param & 1)) {
			merger_state ^= 1u << bit;
			synchronize(SY_SND_NMI, merger_state ? 1 : 0);
		}
		break;
	}
	}
}

static void execute_timers(void) {
	for (;;) {
		int h = head();
		if (h < 0 || at_cmp(tm[h].expire, basetime) > 0) break;
		tmr_t *t = &tm[h];
		bool was_enabled = t->enabled;
		if (at_is_never(t->period)) t->enabled = false;
		in_callback = true;
		cb_timer = h;
		cb_expire = t->expire;
		cb_modified = false;
		if (was_enabled) {
			switch (h) {
			case TM_VBSTART: cb_vbstart(); break;
			case TM_VBEND: cb_vbend(); break;
			case TM_SCAN0: cb_scan0(); break;
			case TM_SND50: break;
			case TM_RIOT: riot_timer_end(); break;
			case TM_VOTRAX: votrax_phone_tick(t->param); break;
			default: cb_sync(t->type, t->param); break;
			}
		}
		if (!cb_modified) {
			if (h >= TM_SYNC) t->used = false;
			else if (!at_is_never(t->period)) {
				t->expire = at_add(t->expire, t->period);
				t->enabled = true;
				t->seq = ++tm_seq;
			}
		}
		in_callback = false;
	}
}

static int run_cpu(int n, int cycles) {
	if (n == 0) {
		int ran = i88_run(cycles);
		return ran;
	}
	return m65_run(cycles);
}

static void timeslice(void) {
	while (at_cmp(basetime, head_expire()) < 0) {
		at_t target = at_add(basetime, at_as(quantum));
		at_t he = head_expire();
		if (at_cmp(he, target) < 0) target = he;
		for (int n = 0; n < 2; n++) {
			exec_t *e = &ex[n];
			if (target.s < e->local.s) continue;
			int64_t delta = target.a - e->local.a;
			if (delta < 0 && target.s > e->local.s) delta += AS_PER_SEC;
			if (delta < e->aspc) continue;
			int cycles = (int)(((uint64_t)delta >> e->divshift) / e->divisor);
			executing = n;
			int ran = run_cpu(n, cycles);
			executing = -1;
			e->total += (uint64_t)ran;
			e->local = at_add(e->local, cycles_to_at(e, (uint64_t)ran));
			if (at_cmp(e->local, target) < 0)
				target = at_cmp(e->local, basetime) > 0 ? e->local : basetime;
		}
		basetime = target;
	}
	execute_timers();
}

// ---------------------------------------------------------------------------

uint64_t qb_main_cycles(void) { return ex[0].total + (executing == 0 ? (uint64_t)cpu_done(0) : 0); }
uint64_t qb_snd_cycles(void) { return ex[1].total + (executing == 1 ? (uint64_t)m65_done() : 0); }
bool qb_speech(void) { return roms && roms->sc01a; }
void qb_speech_skip(bool on) { vt_skip = on; }
uint8_t qb_knocks(void) { uint8_t k = knocks; knocks = 0; return k; }
bool qb_idle_skip(bool on) {
	bool o = idle_on;
	idle_on = on;
	m65_idle = on ? (m65_idle_t){0x7035, 0x704b, 29, snd_idle_ok} : (m65_idle_t){0};
	return o;
}

uint8_t qb_main_peek(uint16_t a) {
	if ((a & 0xf800) == 0x3000) return qb_spriteram[a & 0xff];
	if ((a & 0xf800) == 0x5000) return qb_paletteram[a & 0x1f];
	if ((a & 0xf800) == 0x5800) return 0;
	return main_rd(a);
}

void qb_init(const qb_roms_t *r) {
	roms = r;
	qb_snd_rom = r->sound;
	memset(tm, 0, sizeof tm);
	tm_seq = 0;
	basetime = at_zero;
	executing = -1;
	in_callback = false;
	exec_init(&ex[0], MAIN_CLOCK);
	exec_init(&ex[1], SND_CLOCK);
	memset(qb_ram, 0, sizeof qb_ram);
	memset(qb_spriteram, 0, sizeof qb_spriteram);
	memset(qb_videoram, 0, sizeof qb_videoram);
	memset(charram, 0, sizeof charram);
	memset(qb_paletteram, 0, sizeof qb_paletteram);
	memset(qb_riot_ram, 0, sizeof qb_riot_ram);
	bg_priority = flip_x = flip_y = false;
	knocker_prev = knocks = 0;
	watchdog_counter = 16;
	watchdog_fired = false;
	qb_frames = 0;
	qb_npal = 0;
	last_partial = 0;
	vblank_start_time = at_zero;

	// device_start, in MAME's order
	i88_init();
	m65_init();
	memset(&riot, 0, sizeof riot);
	riot.pa_in = 0xff; riot.pa7 = 1;
	riot.timershift = 10;
	riot.spinning = false;
	riot.timeout = at_zero;
	tm_adjust(TM_RIOT, at_from_ticks(256u << 10, SND_CLOCK), 0);
	vt_rate = 0;
	vt_next = 0;
	vt_ar = true;
	merger_state = 0;
	norom_clock = 422000u;
	if (r->sc01a) {
		vt_init(r->sc01a, 422000u);     // convert_speech_clock(0)
		vt_rate = (uint32_t)(422000u / 18.0);
	}
	tm_adjust(TM_VBSTART, time_until_pos(VBSTART), 0);
	tm_adjust(TM_SCAN0, time_until_pos(0), 0);
	tm[TM_SND50].used = true;
	tm[TM_SND50].enabled = true;
	tm[TM_SND50].period = at_as(AS_PER_SEC / 50);
	tm[TM_SND50].expire = tm[TM_SND50].period;
	tm[TM_SND50].seq = ++tm_seq;

	// device_reset
	i88_reset();
	m65_reset();
	riot.pa_out = riot.pa_ddr = riot.pb_out = riot.pb_ddr = 0;
	riot.ie_timer = riot.ie_edge = riot.irq_edge = false;
	riot.pa7_dir = 0;
	riot_update_pb();
	riot_update_irq();
	riot_edge_detect();
	if (r->sc01a) vt_reset();
	video_init();
	qb_idle_skip(idle_on);
	qb_redraw_all = true;
	memcpy(qb_dirty, all_cells, sizeof qb_dirty);
	vt_ar = true;
	vt_ar_cb();
	dac_code = 0;

	if (!aud_period_fx) qb_audio_rate(aud_hz);      // (else as it was set)
	aud_dac_fx = 0; aud_emit_bin = 0;
	aud_dac_level = 0.20f * -1.0f;
	memset(bin_dac, 0, sizeof bin_dac); memset(bin_vt, 0, sizeof bin_vt); memset(bin_vn, 0, sizeof bin_vn);
	aud_w = aud_r = 0;
	vt_step_fx = vt_rate ? (uint32_t)(((uint64_t)SND_CLOCK << 16) / vt_rate) : 0;
	vt_t_fx = 0;
	aud_place();
	(void)vt_skip;
}

void (*qb_on_vblank)(void);

uint64_t qb_time(void) { return at_ticks(basetime, MAIN_CLOCK); }

uint32_t qb_run_to(uint64_t until) {
	uint32_t f0 = qb_frames;
	// (at_ticks(basetime, MAIN_CLOCK) < until, as times: exact, as 1e18 / MAIN_CLOCK is whole)
	_Static_assert(AS_PER_SEC % MAIN_CLOCK == 0, "MAIN_CLOCK's ticks are whole attoseconds");
	at_t end = at_from_ticks(until, MAIN_CLOCK);
	while (at_cmp(basetime, end) < 0) timeslice();
	vt_update();
	aud_flush();
	return qb_frames - f0;
}

bool qb_watchdog(void) {
	bool w = watchdog_fired;
	watchdog_fired = false;
	return w;
}

bool qb_frame(void) {
	frame_done = false;
	while (!frame_done) timeslice();
	vt_update();
	aud_flush();
	if (watchdog_fired) {
		watchdog_fired = false;
		return false;
	}
	return true;
}

void qb_main_regs(uint16_t r[13]) {     // CS IP AX BX CX DX SI DI BP SP DS ES SS
	r[0] = m_sregs[CS]; r[1] = m_ip;
	r[2] = m_regs.w[AX]; r[3] = m_regs.w[BX]; r[4] = m_regs.w[CX]; r[5] = m_regs.w[DX];
	r[6] = m_regs.w[SI]; r[7] = m_regs.w[DI]; r[8] = m_regs.w[BP]; r[9] = m_regs.w[SP];
	r[10] = m_sregs[DS]; r[11] = m_sregs[ES]; r[12] = m_sregs[SS];
}
