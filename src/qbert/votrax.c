// license:BSD-3-Clause
// copyright-holders:Olivier Galibert
//
// votrax.c -- the Votrax SC-01-A speech chip as MAME 0.288 simulates it
// (src/devices/sound/votrax.cpp, Olivier Galibert), in C for Q*bert's sound
// board: the phone ROM decode, the 20 kHz chip update, the glottal and noise
// sources and the switched-capacitor filters, with MAME's numbers. MAME
// runs the filters in double precision; the cart builds this with
// VT_REAL=float, as the RP2350 has a single-precision FPU (README.md says
// what that changes). MAME's license (BSD-3-Clause) is in README.md.
#include "votrax.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#if VT_IS_FLOAT
#define VSQRT sqrtf
#define VTAN tanf
#define VFABS fabsf
#else
#define VSQRT sqrt
#define VTAN tan
#define VFABS fabs
#endif

static const vt_real s_glottal_wave[9] = {
	0, -4/7.0, 7/7.0, 6/7.0, 5/7.0, 4/7.0, 3/7.0, 2/7.0, 1/7.0
};

static const uint8_t *m_rom;
static uint32_t m_mainclock;
static vt_real m_sclock, m_cclock;
static uint32_t m_sample_count;

static uint8_t m_inflection, m_phone;
static uint8_t m_rom_duration, m_rom_vd, m_rom_cld;
static uint8_t m_rom_fa, m_rom_fc, m_rom_va, m_rom_f1, m_rom_f2, m_rom_f2q, m_rom_f3;
static bool m_rom_closure, m_rom_pause;
static uint8_t m_cur_fa, m_cur_fc, m_cur_va, m_cur_f1, m_cur_f2, m_cur_f2q, m_cur_f3;
static uint8_t m_filt_fa, m_filt_fc, m_filt_va, m_filt_f1, m_filt_f2, m_filt_f2q, m_filt_f3;
static uint16_t m_phonetick;
static uint8_t m_ticks, m_pitch, m_closure, m_update_counter;
static bool m_cur_closure;
static uint16_t m_noise;
static bool m_cur_noise;

// the filters' histories, in one struct (vt_sample_skip looks at them all)
typedef struct {
	vt_real voice_1[4], voice_2[4], voice_3[4];
	vt_real noise_1[3], noise_2[3], noise_3[2], noise_4[2];
	vt_real vn_1[4], vn_2[4], vn_3[4], vn_4[4], vn_5[2], vn_6[2];
} hist_t;
static hist_t H;
#define m_voice_1 (H.voice_1)
#define m_voice_2 (H.voice_2)
#define m_voice_3 (H.voice_3)
#define m_noise_1 (H.noise_1)
#define m_noise_2 (H.noise_2)
#define m_noise_3 (H.noise_3)
#define m_noise_4 (H.noise_4)
#define m_vn_1 (H.vn_1)
#define m_vn_2 (H.vn_2)
#define m_vn_3 (H.vn_3)
#define m_vn_4 (H.vn_4)
#define m_vn_5 (H.vn_5)
#define m_vn_6 (H.vn_6)
static vt_real m_f1_a[4], m_f1_b[4], m_f2v_a[4], m_f2v_b[4], m_f2n_a[2], m_f2n_b[2];
static vt_real m_f3_a[4], m_f3_b[4], m_f4_a[4], m_f4_b[4], m_fx_a[1], m_fx_b[2], m_fn_a[3], m_fn_b[3];

static vt_real bits_to_caps(uint32_t value, const vt_real *caps, int n) {
	vt_real total = 0;
	for (int i = 0; i < n; i++) {
		if (value & 1) total += caps[i];
		value >>= 1;
	}
	return total;
}

#define SHIFT_HIST(val, h) do { for (int i_ = (int)(sizeof(h) / sizeof(h[0])) - 1; i_ > 0; i_--) h[i_] = h[i_ - 1]; h[0] = (val); } while (0)

// The float build (the cart's) multiplies by 1 / b[0], and by the
// constants' reciprocals, where MAME divides: the M33's FPU takes 14
// cycles a divide, and the sum is the same but for the last bit's rounding
// (test/vtfloat.sh measures the float build against MAME's doubles).
// m_f1_b_inv and the rest: 1 / b[0] of each filter, set by filters_commit.
static vt_real m_f1_b_inv, m_f2v_b_inv, m_f2n_b_inv, m_f3_b_inv, m_f4_b_inv, m_fx_b_inv, m_fn_b_inv;
#if VT_IS_FLOAT
#define VDIVK(x, k) ((x) * (vt_real)(1.0 / (k)))
#else
#define VDIVK(x, k) ((x) / (vt_real)(k))
#endif

static inline vt_real apply_filter(const vt_real *x, const vt_real *y, const vt_real *a, int na, const vt_real *b, int nb,
                                   vt_real b_inv) {
	vt_real total = 0;
	for (int i = 0; i < na; i++) total += x[i] * a[i];
	for (int i = 1; i < nb; i++) total -= y[i - 1] * b[i];
#if VT_IS_FLOAT
	return total * b_inv;
#else
	(void)b_inv;
	return total / b[0];
#endif
}
#define APPLY(x, y, a, b) apply_filter(x, y, a, (int)(sizeof(a) / sizeof(a[0])), b, (int)(sizeof(b) / sizeof(b[0])), b##_inv)

static void build_standard_filter(vt_real *a, vt_real *b, vt_real c1t, vt_real c1b, vt_real c2t, vt_real c2b, vt_real c3, vt_real c4) {
	vt_real k0 = c1t / (m_cclock * c1b);
	vt_real k1 = c4 * c2t / (m_cclock * c1b * c3);
	vt_real k2 = c4 * c2b / (m_cclock * m_cclock * c1b * c3);
	vt_real fpeak = VSQRT(VFABS(k0 * k1 - k2)) / (2 * (vt_real)M_PI * k2);
	vt_real zc = 2 * (vt_real)M_PI * fpeak / VTAN((vt_real)M_PI * fpeak / m_sclock);
	vt_real m0 = zc * k0, m1 = zc * k1, m2 = zc * zc * k2;
	a[0] = 1 + m0; a[1] = 3 + m0; a[2] = 3 - m0; a[3] = 1 - m0;
	b[0] = 1 + m1 + m2; b[1] = 3 + m1 - m2; b[2] = 3 - m1 - m2; b[3] = 1 - m1 + m2;
}

static void build_lowpass_filter(vt_real *a, vt_real *b, vt_real c1t, vt_real c1b) {
	vt_real k = c1b / (m_cclock * c1t) * ((vt_real)150.0 / (vt_real)4000.0);
	vt_real fpeak = 1 / (2 * (vt_real)M_PI * k);
	vt_real zc = 2 * (vt_real)M_PI * fpeak / VTAN((vt_real)M_PI * fpeak / m_sclock);
	vt_real m = zc * k;
	a[0] = 1;
	b[0] = 1 + m; b[1] = 1 - m;
}

static void build_noise_shaper_filter(vt_real *a, vt_real *b, vt_real c1, vt_real c2t, vt_real c2b, vt_real c3, vt_real c4) {
	vt_real k0 = c2t * c3 * c2b / c4;
	vt_real k1 = c2t * (m_cclock * c2b);
	vt_real k2 = c1 * c2t * c3 / (m_cclock * c4);
	vt_real fpeak = VSQRT(1 / k2) / (2 * (vt_real)M_PI);
	vt_real zc = 2 * (vt_real)M_PI * fpeak / VTAN((vt_real)M_PI * fpeak / m_sclock);
	vt_real m0 = zc * k0, m1 = zc * k1, m2 = zc * zc * k2;
	a[0] = m0; a[1] = 0; a[2] = -m0;
	b[0] = 1 + m1 + m2; b[1] = 2 - 2 * m2; b[2] = 1 - m1 + m2;
}

static void build_injection_filter(vt_real *a, vt_real *b) {
	// MAME computes this one and then neutralizes it as numerically unstable
	a[0] = 0; a[1] = 0;
	b[0] = 1; b[1] = 0;
}

static void skip_break(void);

static void filters_commit(bool force) {
	static const vt_real f1caps[4] = { 2546, 4973, 9861, 19724 };
	static const vt_real f2qcaps[4] = { 1390, 2965, 5875, 11297 };
	static const vt_real f2caps[5] = { 833, 1663, 3164, 6327, 12654 };
	static const vt_real f3caps[4] = { 2226, 4485, 9056, 18111 };
	if (force || (m_cur_fa >> 4) || (m_cur_va >> 4) || m_filt_fc != m_cur_fc >> 4 || m_filt_f1 != m_cur_f1 >> 4 ||
	    m_filt_f2 != m_cur_f2 >> 3 || m_filt_f2q != m_cur_f2q >> 4 || m_filt_f3 != m_cur_f3 >> 4)
		skip_break();                   // a source or a filter is about to change (vt_sample_skip, below)
	m_filt_fa = m_cur_fa >> 4;
	m_filt_fc = m_cur_fc >> 4;
	m_filt_va = m_cur_va >> 4;
	if (force || m_filt_f1 != m_cur_f1 >> 4) {
		m_filt_f1 = m_cur_f1 >> 4;
		build_standard_filter(m_f1_a, m_f1_b, 11247, 11797, 949, 52067, 2280 + bits_to_caps(m_filt_f1, f1caps, 4), 166272);
	}
	if (force || m_filt_f2 != m_cur_f2 >> 3 || m_filt_f2q != m_cur_f2q >> 4) {
		m_filt_f2 = m_cur_f2 >> 3;
		m_filt_f2q = m_cur_f2q >> 4;
		build_standard_filter(m_f2v_a, m_f2v_b, 24840, 29154, 829 + bits_to_caps(m_filt_f2q, f2qcaps, 4), 38180,
		                      2352 + bits_to_caps(m_filt_f2, f2caps, 5), 34270);
		build_injection_filter(m_f2n_a, m_f2n_b);
	}
	if (force || m_filt_f3 != m_cur_f3 >> 4) {
		m_filt_f3 = m_cur_f3 >> 4;
		build_standard_filter(m_f3_a, m_f3_b, 0, 17594, 868, 18828, 8480 + bits_to_caps(m_filt_f3, f3caps, 4), 50019);
	}
	if (force) {
		build_standard_filter(m_f4_a, m_f4_b, 0, 28810, 1165, 21457, 8558, 7289);
		build_lowpass_filter(m_fx_a, m_fx_b, 1122, 23131);
		build_noise_shaper_filter(m_fn_a, m_fn_b, 15500, 14854, 8450, 9523, 14083);
	}
#if VT_IS_FLOAT
	m_f1_b_inv = 1 / m_f1_b[0]; m_f2v_b_inv = 1 / m_f2v_b[0]; m_f2n_b_inv = 1 / m_f2n_b[0]; m_f3_b_inv = 1 / m_f3_b[0];
	m_f4_b_inv = 1 / m_f4_b[0]; m_fx_b_inv = 1 / m_fx_b[0]; m_fn_b_inv = 1 / m_fn_b[0];
#endif
}

#define BIT64(v, n) ((unsigned)(((v) >> (n)) & 1))

void vt_phone_commit(void) {
	m_phonetick = 0;
	m_ticks = 0;
	for (int i = 0; i < 64; i++) {
		uint64_t val = 0;
		for (int j = 7; j >= 0; j--) val = (val << 8) | m_rom[i * 8 + j];    // ROM_REGION64_LE
		if (m_phone == ((val >> 56) & 0x3f)) {
			m_rom_f1  = BIT64(val, 0) << 3 | BIT64(val, 7) << 2 | BIT64(val, 14) << 1 | BIT64(val, 21);
			m_rom_va  = BIT64(val, 1) << 3 | BIT64(val, 8) << 2 | BIT64(val, 15) << 1 | BIT64(val, 22);
			m_rom_f2  = BIT64(val, 2) << 3 | BIT64(val, 9) << 2 | BIT64(val, 16) << 1 | BIT64(val, 23);
			m_rom_fc  = BIT64(val, 3) << 3 | BIT64(val, 10) << 2 | BIT64(val, 17) << 1 | BIT64(val, 24);
			m_rom_f2q = BIT64(val, 4) << 3 | BIT64(val, 11) << 2 | BIT64(val, 18) << 1 | BIT64(val, 25);
			m_rom_f3  = BIT64(val, 5) << 3 | BIT64(val, 12) << 2 | BIT64(val, 19) << 1 | BIT64(val, 26);
			m_rom_fa  = BIT64(val, 6) << 3 | BIT64(val, 13) << 2 | BIT64(val, 20) << 1 | BIT64(val, 27);
			m_rom_cld = BIT64(val, 34) << 3 | BIT64(val, 32) << 2 | BIT64(val, 30) << 1 | BIT64(val, 28);
			m_rom_vd  = BIT64(val, 35) << 3 | BIT64(val, 33) << 2 | BIT64(val, 31) << 1 | BIT64(val, 29);
			m_rom_closure = BIT64(val, 36);
			uint64_t nv = ~val;
			m_rom_duration = BIT64(nv, 37) << 6 | BIT64(nv, 38) << 5 | BIT64(nv, 39) << 4 | BIT64(nv, 40) << 3 |
			                 BIT64(nv, 41) << 2 | BIT64(nv, 42) << 1 | BIT64(nv, 43);
			m_rom_pause = (m_phone == 0x03) || (m_phone == 0x3e);
			if (m_rom_cld == 0)
				m_cur_closure = m_rom_closure;
			return;
		}
	}
}

static inline void interpolate(uint8_t *reg, uint8_t target) {
	*reg = (uint8_t)(*reg - (*reg >> 3) + (target << 1));
}

static void chip_update(void) {
	if (m_ticks != 0x10) {
		m_phonetick++;
		if (m_phonetick == ((m_rom_duration << 2) | 1)) {
			m_phonetick = 0;
			m_ticks++;
			if (m_ticks == m_rom_cld)
				m_cur_closure = m_rom_closure;
		}
	}
	m_update_counter++;
	if (m_update_counter == 0x30)
		m_update_counter = 0;
	bool tick_625 = !(m_update_counter & 0xf);
	bool tick_208 = m_update_counter == 0x28;
	if (tick_208 && (!m_rom_pause || !(m_filt_fa || m_filt_va))) {
		interpolate(&m_cur_fc, m_rom_fc);
		interpolate(&m_cur_f1, m_rom_f1);
		interpolate(&m_cur_f2, m_rom_f2);
		interpolate(&m_cur_f2q, m_rom_f2q);
		interpolate(&m_cur_f3, m_rom_f3);
	}
	if (tick_625) {
		if (m_ticks >= m_rom_vd)
			interpolate(&m_cur_fa, m_rom_fa);
		if (m_ticks >= m_rom_cld)
			interpolate(&m_cur_va, m_rom_va);
	}
	if (!m_cur_closure && (m_filt_fa || m_filt_va))
		m_closure = 0;
	else if (m_closure != 7 << 2)
		m_closure++;
	m_pitch = (m_pitch + 1) & 0xff;
	if (m_pitch == ((0xe0 ^ (m_inflection << 5) ^ (m_filt_f1 << 1)) + 2))
		m_pitch = 0;
	if ((m_pitch & 0xf9) == 0x08)
		filters_commit(false);
	bool inp = m_cur_noise && (m_noise != 0x7fff);
	m_noise = (uint16_t)(((m_noise << 1) & 0x7ffe) | inp);
	m_cur_noise = !(((m_noise >> 14) ^ (m_noise >> 13)) & 1);
}

static float analog_calc(void) {
	vt_real v = m_pitch >= (9 << 3) ? 0 : s_glottal_wave[m_pitch >> 3];
	v = VDIVK(v * m_filt_va, 15.0);
	SHIFT_HIST(v, m_voice_1);
	v = APPLY(m_voice_1, m_voice_2, m_f1_a, m_f1_b);
	SHIFT_HIST(v, m_voice_2);
	v = APPLY(m_voice_2, m_voice_3, m_f2v_a, m_f2v_b);
	SHIFT_HIST(v, m_voice_3);
	vt_real n = (vt_real)1e4 * ((m_pitch & 0x40 ? m_cur_noise : false) ? 1 : -1);
	n = VDIVK(n * m_filt_fa, 15.0);
	SHIFT_HIST(n, m_noise_1);
	n = APPLY(m_noise_1, m_noise_2, m_fn_a, m_fn_b);
	SHIFT_HIST(n, m_noise_2);
	vt_real n2 = VDIVK(n * m_filt_fc, 15.0);
	SHIFT_HIST(n2, m_noise_3);
	n2 = APPLY(m_noise_3, m_noise_4, m_f2n_a, m_f2n_b);
	SHIFT_HIST(n2, m_noise_4);
	vt_real vn = v + n2;
	SHIFT_HIST(vn, m_vn_1);
	vn = APPLY(m_vn_1, m_vn_2, m_f3_a, m_f3_b);
	SHIFT_HIST(vn, m_vn_2);
	vn += VDIVK(n * (5 + (15 ^ m_filt_fc)), 20.0);
	SHIFT_HIST(vn, m_vn_3);
	vn = APPLY(m_vn_3, m_vn_4, m_f4_a, m_f4_b);
	SHIFT_HIST(vn, m_vn_4);
	vn = VDIVK(vn * (7 ^ (m_closure >> 2)), 7.0);
	SHIFT_HIST(vn, m_vn_5);
	vn = APPLY(m_vn_5, m_vn_6, m_fx_a, m_fx_b);
	SHIFT_HIST(vn, m_vn_6);
	return (float)(vn * (vt_real)0.35);
}

static void clear_hist(void) { memset(&H, 0, sizeof H); }

// ---- vt_sample_skip --------------------------------------------------------
// The cart's Votrax: the same samples, cheaper while the chip is silent.
// Once both sources are at amplitude 0 (m_filt_va, m_filt_fa) and the
// closure has shut (m_closure at 7 << 2, so the f4 filter's output is
// multiplied by 7 ^ 7 = 0), every filter's input is zero and the last
// one's (fx's) history dies away, and with it the output, to 0 (in float
// fx can be left at the smallest denormal, whose output rounds to 0). The
// filters before the closure don't die away: MAME's f1 and f2 hold an
// oscillation at half the sample rate, and that state carries into the next
// phone, so it has to be kept exactly. In float it soon repeats exactly
// (every history the same as some samples before), and from then on it is
// periodic: the filters are the same recurrence on the same values. So
// while silent, analog_calc runs and the state is compared with a
// checkpoint, moved on at powers of 2 (Brent's cycle finding); once the
// state is back at the checkpoint with every output since 0, the period
// is known and analog_calc is no longer run, only counted. When a source or a filter
// is about to change (filters_commit, a new clock, a reset), the state is
// put back: the checkpoint's, run on through the samples skipped since,
// modulo the period, with the very same analog_calc. The samples are the
// ones vt_sample makes (as values: a zero may come out as -0 where it
// would be +0); test/vtskip.sh checks that.
enum { SK_OFF, SK_SEARCH, SK_PERIODIC };
static uint8_t sk_mode;
static hist_t sk_chk;                   // the checkpoint
static uint32_t sk_steps, sk_window, sk_period;
static bool sk_loud;                    // an output not 0 since the checkpoint
uint32_t vt_skipped;                    // samples made without analog_calc (tests)

// as values (-0 == +0). f4's output first: in a silence it is nearly
// always the one that differs, so most calls stop there
static bool hist_eq(const hist_t *x, const hist_t *y) {
	if (x->vn_4[0] != y->vn_4[0]) return false;
	const vt_real *a = (const vt_real *)x, *b = (const vt_real *)y;
	for (unsigned i = 0; i < sizeof(hist_t) / sizeof(vt_real); i++)
		if (a[i] != b[i]) return false;
	return true;
}

static void skip_break(void) {
	if (sk_mode == SK_PERIODIC) {
		// the skipped samples, as silent as they were (the pitch and the
		// noise only choose the sign of a zero there)
		uint8_t fa = m_filt_fa, va = m_filt_va, cl = m_closure;
		m_filt_fa = m_filt_va = 0;
		m_closure = 7 << 2;
		H = sk_chk;
		for (uint32_t i = 0; i < sk_steps; i++) (void)analog_calc();
		m_filt_fa = fa; m_filt_va = va; m_closure = cl;
	}
	sk_mode = SK_OFF;
}

float vt_sample(void) {
	skip_break();
	m_sample_count++;
	if (m_sample_count & 1)
		chip_update();
	return analog_calc();
}

// vt_sample, with analog_calc skipped while the silence repeats (above)
float vt_sample_skip(void) {
	m_sample_count++;
	if (m_sample_count & 1)
		chip_update();
	if (!(m_filt_fa | m_filt_va) && m_closure == 7 << 2) {
		if (sk_mode == SK_PERIODIC) {
			if (++sk_steps == sk_period) sk_steps = 0;
			vt_skipped++;
			return 0;
		}
		float out = analog_calc();
		if (sk_mode == SK_OFF) {
			sk_chk = H;
			sk_steps = 0;
			sk_window = 1;
			sk_loud = false;
			sk_mode = SK_SEARCH;
			return out;
		}
		sk_steps++;
		sk_loud |= out != 0;
		if (!sk_loud && hist_eq(&H, &sk_chk)) {
			sk_period = sk_steps;
			sk_steps = 0;
			sk_mode = SK_PERIODIC;
		} else if (sk_steps == sk_window) {
			sk_chk = H;
			sk_steps = 0;
			sk_window <<= 1;
			sk_loud = false;
		}
		return out;
	}
	skip_break();
	return analog_calc();
}

void vt_init(const uint8_t *rom, uint32_t clock) {
	m_rom = rom;
	m_mainclock = clock;
	m_sclock = m_mainclock / (vt_real)18.0;
	m_cclock = m_mainclock / (vt_real)36.0;
	memset(m_f1_a, 0, sizeof m_f1_a);
}

void vt_reset(void) {
	m_phone = 0x3f;
	m_inflection = 0;
	m_sample_count = 0;
	vt_phone_commit();
	m_cur_fa = m_cur_fc = m_cur_va = 0;
	m_cur_f1 = m_cur_f2 = m_cur_f2q = m_cur_f3 = 0;
	filters_commit(true);
	m_pitch = 0;
	m_closure = 0;
	m_update_counter = 0;
	m_cur_closure = true;
	m_noise = 0;
	m_cur_noise = false;
	sk_mode = SK_OFF;
	clear_hist();
}

void vt_set_clock(uint32_t clock) {
	m_mainclock = clock;
	m_sclock = m_mainclock / (vt_real)18.0;
	m_cclock = m_mainclock / (vt_real)36.0;
	filters_commit(true);
}

uint32_t vt_clock(void) { return m_mainclock; }
void vt_phone(uint8_t phone) { m_phone = phone & 0x3f; }
uint8_t vt_phone_latched(void) { return m_phone; }

bool vt_inflection_would_change(uint8_t data) { return m_inflection != (data & 3); }

bool vt_inflection(uint8_t data) {
	data &= 3;
	if (m_inflection == data)
		return false;
	m_inflection = data;
	return true;
}

uint32_t vt_phone_ticks(void) { return 16u * (m_rom_duration * 4u + 1u) * 4u * 9u + 2u; }

