/* A small SH4 of the tests', with the core's arithmetic: Code
 * Optimizations' routines as the games have them run by it, against their
 * traps (jgr_test.c, chu_test.c). The test that includes it has its main
 * memory (_vmem_ReadMem* and _vmem_WriteMem*, at() and wr() on it, the
 * first GT_SPAN bytes from 0x8C000000), CHECK and fails, and GT_ROUTINES:
 * how many routines it counts. */
#ifndef GT_SH4_H
#define GT_SH4_H

#include <math.h>
#include "hw/sh4/sh4_fmac.h"
#include "patch/patch_ninja.h"

#define GT_BACK  0x8C7F0000u   /* where a call returns to */
#define GT_STACK 0x8C7E0000u
#define GT_SQ    0xE1000000u   /* the store queues the strips go to */
#define GT_SENT_MAX 16384u
#define GT_CASES 60u
/* the memory compared: the first 8 MB, where the routines, their tables
 * and their stack are (and every address the trap reaches through
 * RAM_SIZE's mask but the upper half's, which no case uses) */
#define GT_SPAN  0x00800000u

typedef struct gt_cpu
{
	u32 r[16];
	float fr[16], xf[16];
	u32 fpul, macl, mach, pr, pc, fpscr, old_fpscr;
	int t;
} gt_cpu_t;

/* a side's store queues and what it sent */
typedef struct gt_sq
{
	u8 q[64];
	u32 at[GT_SENT_MAX];
	u32 block[GT_SENT_MAX][8];
	u32 n;
} gt_sq_t;
static gt_sq_t gt_sq_a, gt_sq_b, *gt_sq_now;
static unsigned long gt_ran;   /* instructions the SH4 ran */
static unsigned long gt_time;  /* of them, but the FPU's: the recompilers' cycles */
static u8 *gt_other, *gt_kept;  /* the memory after the routine; before */

static u8 *gt_q(void) { return gt_sq_now->q; }
static void gt_send(u32 a)
{
	gt_sq_t *s = gt_sq_now;

	if (s->n < GT_SENT_MAX)
	{
		s->at[s->n] = a;
		memcpy(s->block[s->n], &s->q[a & 32u], 32);
	}
	s->n++;
}

static float gt_f(u32 v) { float f; memcpy(&f, &v, 4); return f; }
static u32 gt_u(float f) { u32 v; memcpy(&v, &f, 4); return v; }
static float gt_nan(float f)
{
#if HOST_CPU != CPU_ARM && HOST_CPU != CPU_ARM64
	if (f != f)
		f = gt_f(0x7FC00000u);
#endif
	return f;
}
static u32 gt_rd(u32 a, unsigned size)
{
	return size == 1 ? _vmem_ReadMem8(a) : size == 2 ? _vmem_ReadMem16(a) : _vmem_ReadMem32(a);
}
static void gt_wr(u32 a, u32 v, unsigned size)
{
	if ((a >> 26) == 0x38u)
	{
		u32 i;

		for (i = 0; i < size; i++)
			gt_sq_now->q[(a + i) & 63u] = (u8)(v >> (8 * i));
	}
	else if (size == 1)
		_vmem_WriteMem8(a, (u8)v);
	else if (size == 2)
		_vmem_WriteMem16(a, (u16)v);
	else
		_vmem_WriteMem32(a, v);
}
static u32 gt_shift(u32 n, u32 m, int arith)
{
	if (!(m & 0x80000000u))
		return n << (m & 31u);
	if (!(m & 31u))
		return arith ? (u32)((s32)n >> 31) : 0;
	return arith ? (u32)((s32)n >> ((~m & 31u) + 1)) : n >> ((~m & 31u) + 1);
}

/* a pair's two words, FRn's (n even) or XDn's (n odd), as fmov moves them */
static float *gt_pair(gt_cpu_t *c, unsigned n)
{
	return (n & 1) ? &c->xf[n & 14] : &c->fr[n & 14];
}
static void gt_wpair(gt_cpu_t *c, u32 a, unsigned m)
{
	const float *p = gt_pair(c, m);

	gt_wr(a, gt_u(p[0]), 4);
	gt_wr(a + 4, gt_u(p[1]), 4);
}
static void gt_rpair(gt_cpu_t *c, u32 a, unsigned n)
{
	float *p = gt_pair(c, n);

	p[0] = gt_f(gt_rd(a, 4));
	p[1] = gt_f(gt_rd(a + 4, 4));
}

/* One instruction, not a branch: 0 for one the test does not know */
static int gt_op(gt_cpu_t *c, u32 pc, u16 op)
{
	const unsigned hi = op >> 12, n = (op >> 8) & 15, m = (op >> 4) & 15, lo = op & 15;
	const int sz = (c->fpscr & 0x00100000u) != 0;
	u32 *r = c->r;
	float *fr = c->fr;

	gt_ran++;
	gt_time += hi != 0xF;
	switch (hi)
	{
	case 0x0:
		if (op == 0x0009) return 1;
		if (lo == 3 && m == 0xC) { gt_wr(r[n], r[0], 4); return 1; }          /* movca.l */
		if (lo == 3 && m == 9) return 1;                                      /* ocbi */
		if (lo == 3 && m == 8)                                                /* pref */
		{
			if ((r[n] >> 26) == 0x38u)
				gt_send(r[n]);
			return 1;
		}
		if (lo == 7) { c->macl = r[n] * r[m]; return 1; }                     /* mul.l */
		if (lo == 0xA && m == 1) { r[n] = c->macl; return 1; }
		if (lo == 0xA && m == 5) { r[n] = c->fpul; return 1; }
		if (lo == 4) { gt_wr(r[0] + r[n], r[m], 1); return 1; }
		if (lo == 5) { gt_wr(r[0] + r[n], r[m], 2); return 1; }
		if (lo == 6) { gt_wr(r[0] + r[n], r[m], 4); return 1; }
		if (lo == 0xC) { r[n] = (u32)(s32)(s8)gt_rd(r[0] + r[m], 1); return 1; }
		if (lo == 0xD) { r[n] = (u32)(s32)(s16)gt_rd(r[0] + r[m], 2); return 1; }
		if (lo == 0xE) { r[n] = gt_rd(r[0] + r[m], 4); return 1; }
		if (op == 0x0008) { c->t = 0; return 1; }
		if (lo == 9 && m == 2) { r[n] = (u32)c->t; return 1; }                /* movt */
		return 0;
	case 0x1: gt_wr(r[n] + lo * 4u, r[m], 4); return 1;
	case 0x2:
		switch (lo)
		{
		case 0: gt_wr(r[n], r[m], 1); return 1;
		case 1: gt_wr(r[n], r[m], 2); return 1;
		case 2: gt_wr(r[n], r[m], 4); return 1;
		case 4: gt_wr(r[n] - 1, r[m], 1); r[n] -= 1; return 1;
		case 5: gt_wr(r[n] - 2, r[m], 2); r[n] -= 2; return 1;
		case 6: gt_wr(r[n] - 4, r[m], 4); r[n] -= 4; return 1;
		case 8: c->t = (r[n] & r[m]) == 0; return 1;
		case 9: r[n] &= r[m]; return 1;
		case 0xA: r[n] ^= r[m]; return 1;
		case 0xB: r[n] |= r[m]; return 1;
		case 0xE: c->macl = (r[n] & 0xFFFFu) * (r[m] & 0xFFFFu); return 1;
		}
		return 0;
	case 0x3:
		switch (lo)
		{
		case 0: c->t = r[n] == r[m]; return 1;
		case 2: c->t = r[n] >= r[m]; return 1;
		case 3: c->t = (s32)r[n] >= (s32)r[m]; return 1;
		case 6: c->t = r[n] > r[m]; return 1;
		case 7: c->t = (s32)r[n] > (s32)r[m]; return 1;
		case 8: r[n] -= r[m]; return 1;
		case 0xC: r[n] += r[m]; return 1;
		}
		return 0;
	case 0x4:
		if (lo == 0xC) { r[n] = gt_shift(r[n], r[m], 1); return 1; }
		if (lo == 0xD) { r[n] = gt_shift(r[n], r[m], 0); return 1; }
		switch (op & 0xFF)
		{
		case 0x00: c->t = r[n] >> 31; r[n] <<= 1; return 1;
		case 0x01: c->t = r[n] & 1; r[n] >>= 1; return 1;
		case 0x08: r[n] <<= 2; return 1;
		case 0x09: r[n] >>= 2; return 1;
		case 0x10: c->t = --r[n] == 0; return 1;
		case 0x11: c->t = (s32)r[n] >= 0; return 1;
		case 0x15: c->t = (s32)r[n] > 0; return 1;
		case 0x18: r[n] <<= 8; return 1;
		case 0x19: r[n] >>= 8; return 1;
		case 0x20: c->t = r[n] >> 31; r[n] <<= 1; return 1;
		case 0x21: c->t = r[n] & 1; r[n] = (u32)((s32)r[n] >> 1); return 1;
		case 0x22: gt_wr(r[n] - 4, c->pr, 4); r[n] -= 4; return 1;
		case 0x26: c->pr = gt_rd(r[n], 4); r[n] += 4; return 1;
		case 0x28: r[n] <<= 16; return 1;
		case 0x29: r[n] >>= 16; return 1;
		case 0x5A: c->fpul = r[n]; return 1;
		case 0x56: c->fpul = gt_rd(r[n], 4); r[n] += 4; return 1;
		}
		return 0;
	case 0x5: r[n] = gt_rd(r[m] + lo * 4u, 4); return 1;
	case 0x6:
		switch (lo)
		{
		case 0: r[n] = (u32)(s32)(s8)gt_rd(r[m], 1); return 1;
		case 1: r[n] = (u32)(s32)(s16)gt_rd(r[m], 2); return 1;
		case 2: r[n] = gt_rd(r[m], 4); return 1;
		case 3: r[n] = r[m]; return 1;
		case 4: { const u32 v = (u32)(s32)(s8)gt_rd(r[m], 1); if (n != m) r[m] += 1; r[n] = v; return 1; }
		case 5: { const u32 v = (u32)(s32)(s16)gt_rd(r[m], 2); if (n != m) r[m] += 2; r[n] = v; return 1; }
		case 6: { const u32 v = gt_rd(r[m], 4); if (n != m) r[m] += 4; r[n] = v; return 1; }
		case 7: r[n] = ~r[m]; return 1;
		case 0xB: r[n] = 0u - r[m]; return 1;
		case 0xC: r[n] = r[m] & 0xFFu; return 1;
		case 0xD: r[n] = r[m] & 0xFFFFu; return 1;
		case 0xE: r[n] = (u32)(s32)(s8)r[m]; return 1;
		case 0xF: r[n] = (u32)(s32)(s16)r[m]; return 1;
		}
		return 0;
	case 0x7: r[n] += (u32)(s32)(s8)(op & 0xFF); return 1;
	case 0x8:
		if (n == 4) { r[0] = (u32)(s32)(s8)gt_rd(r[m] + lo, 1); return 1; }
		if (n == 5) { r[0] = (u32)(s32)(s16)gt_rd(r[m] + lo * 2u, 2); return 1; }
		if (n == 8) { c->t = r[0] == (u32)(s32)(s8)(op & 0xFF); return 1; }
		return 0;
	case 0x9: r[n] = (u32)(s32)(s16)gt_rd(pc + 4 + (op & 0xFFu) * 2, 2); return 1;
	case 0xC:
		if (n == 7) { r[0] = ((pc & ~3u) + 4) + (op & 0xFFu) * 4; return 1; }
		if (n == 8) { c->t = (r[0] & op & 0xFFu) == 0; return 1; }
		if (n == 9) { r[0] &= op & 0xFFu; return 1; }
		if (n == 0xA) { r[0] ^= op & 0xFFu; return 1; }
		if (n == 0xB) { r[0] |= op & 0xFFu; return 1; }
		return 0;
	case 0xD: r[n] = gt_rd(((pc & ~3u) + 4) + (op & 0xFFu) * 4, 4); return 1;
	case 0xE: r[n] = (u32)(s32)(s8)(op & 0xFF); return 1;
	case 0xF:
		if (c->fpscr & 0x00080000u)
			return 0;  /* the test's SH4 knows single precision only */
		switch (lo)
		{
		case 0: fr[n] = gt_nan(fr[n] + fr[m]); return 1;
		case 1: fr[n] = gt_nan(fr[n] - fr[m]); return 1;
		case 2: fr[n] = gt_nan(fr[n] * fr[m]); return 1;
		case 3: fr[n] = gt_nan(fr[n] / fr[m]); return 1;
		case 4: c->t = fr[n] == fr[m]; return 1;
		case 5: c->t = fr[n] > fr[m]; return 1;
		case 6:
			if (sz) gt_rpair(c, r[0] + r[m], n);
			else fr[n] = gt_f(gt_rd(r[0] + r[m], 4));
			return 1;
		case 7:
			if (sz) gt_wpair(c, r[0] + r[n], m);
			else gt_wr(r[0] + r[n], gt_u(fr[m]), 4);
			return 1;
		case 8:
			if (sz) gt_rpair(c, r[m], n);
			else fr[n] = gt_f(gt_rd(r[m], 4));
			return 1;
		case 9:
			if (sz) { gt_rpair(c, r[m], n); r[m] += 8; }
			else { fr[n] = gt_f(gt_rd(r[m], 4)); r[m] += 4; }
			return 1;
		case 0xA:
			if (sz) gt_wpair(c, r[n], m);
			else gt_wr(r[n], gt_u(fr[m]), 4);
			return 1;
		case 0xB:
			if (sz) { gt_wpair(c, r[n] - 8, m); r[n] -= 8; }
			else { gt_wr(r[n] - 4, gt_u(fr[m]), 4); r[n] -= 4; }
			return 1;
		case 0xC:
			if (sz)
			{
				float *d = gt_pair(c, n);
				const float *s = gt_pair(c, m);
				float t0 = s[0], t1 = s[1];

				d[0] = t0;
				d[1] = t1;
			}
			else
				fr[n] = fr[m];
			return 1;
		case 0xE:
			fr[n] = gt_nan(sh4_fmac(fr[0], fr[m], fr[n], (c->fpscr & 3u) == 1));
			return 1;
		case 0xD:
			switch (m)
			{
			case 0: fr[n] = gt_f(c->fpul); return 1;
			case 1: c->fpul = gt_u(fr[n]); return 1;
			case 2: fr[n] = (float)(s32)c->fpul; return 1;
			case 3:
			{
				const float f = fr[n];

				c->fpul = f != f ? 0x80000000u : f >= 2147483648.0f ? 0x7FFFFFFFu
					: f <= -2147483648.0f ? 0x80000000u : (u32)(s32)f;
				return 1;
			}
			case 4: fr[n] = gt_f(gt_u(fr[n]) ^ 0x80000000u); return 1;
			case 5: fr[n] = gt_f(gt_u(fr[n]) & 0x7FFFFFFFu); return 1;
			case 7: fr[n] = gt_nan(1.0f / (float)sqrt((double)fr[n])); return 1;   /* fsrra */
			case 8: fr[n] = 0.0f; return 1;
			case 9: fr[n] = 1.0f; return 1;
			case 0xE:
			{
				/* fipr fvm,fvn: in doubles, the products summed in turn */
				const unsigned a = n & 0xC, b = (n & 3) << 2;
				double s = (double)fr[a] * fr[b];

				s += (double)fr[a + 1] * fr[b + 1];
				s += (double)fr[a + 2] * fr[b + 2];
				s += (double)fr[a + 3] * fr[b + 3];
				fr[a + 3] = gt_nan((float)s);
				return 1;
			}
			case 0xF:
				if (n == 0xB)
				{
					float t[16];

					memcpy(t, c->fr, sizeof(t));
					memcpy(c->fr, c->xf, sizeof(t));
					memcpy(c->xf, t, sizeof(t));
					c->fpscr ^= 0x00200000u;
					c->old_fpscr = c->fpscr;
					return 1;
				}
				if (n == 3)
				{
					c->fpscr ^= 0x00100000u;
					return 1;
				}
				if ((n & 3) == 1)
				{
					/* ftrv xmtrx,fv: in doubles, the products summed in turn */
					const unsigned b = n & 0xC;
					double s[4];
					unsigned i;

					for (i = 0; i < 4; i++)
						s[i] = (double)c->xf[i] * fr[b] + (double)c->xf[4 + i] * fr[b + 1]
							+ (double)c->xf[8 + i] * fr[b + 2] + (double)c->xf[12 + i] * fr[b + 3];
					for (i = 0; i < 4; i++)
						fr[b + i] = gt_nan((float)s[i]);
					return 1;
				}
			}
		}
		return 0;
	}
	return 0;
}

/* The SH4 from c->pc until it returns to GT_BACK: whether it got there */
static int gt_sh4(gt_cpu_t *c)
{
	unsigned long n;

	for (n = 0; n < 50000000ul && c->pc != GT_BACK; n++)
	{
		const u32 pc = c->pc;
		const u16 op = _vmem_ReadMem16(pc);
		const unsigned hi = op >> 12;
		u32 to;
		int delayed = 1;

		if (hi == 0x8 && ((op >> 8) & 15) >= 9 && ((op >> 8) & 15) != 0xA && ((op >> 8) & 15) != 0xC
				&& ((op >> 8) & 15) != 0xE)
		{
			/* bt, bf, bt/s, bf/s */
			const unsigned k = (op >> 8) & 15;
			const int taken = (k == 9 || k == 0xD) ? c->t : !c->t;

			gt_ran++;
			gt_time++;
			delayed = k == 0xD || k == 0xF;
			to = taken ? pc + 4 + (u32)((s32)(s8)(op & 0xFF) * 2) : pc + (delayed ? 4u : 2u);
		}
		else if (hi == 0xA || hi == 0xB)
		{
			s32 d = op & 0xFFF;

			if (d & 0x800)
				d -= 0x1000;
			gt_ran++;
			gt_time++;
			to = pc + 4 + (u32)(d * 2);
			if (hi == 0xB)
				c->pr = pc + 4;
		}
		else if (op == 0x000B)
		{
			gt_ran++;
			gt_time++;
			to = c->pr;
		}
		else if ((op & 0xF0FFu) == 0x400Bu)
		{
			gt_ran++;
			gt_time++;
			to = c->r[(op >> 8) & 15];
			c->pr = pc + 4;
		}
		else
		{
			if (!gt_op(c, pc, op))
			{
				printf("FAIL: the test's SH4 does not know %04X at %08X\n", op, pc);
				fails++;
				return 0;
			}
			c->pc = pc + 2;
			continue;
		}
		if (delayed && !gt_op(c, pc + 2, _vmem_ReadMem16(pc + 2)))
		{
			printf("FAIL: the test's SH4 does not know the slot %04X at %08X\n", _vmem_ReadMem16(pc + 2), pc + 2);
			fails++;
			return 0;
		}
		c->pc = to;
	}
	return c->pc == GT_BACK;
}

static void gt_to_x(const gt_cpu_t *c, Sh4Context *x)
{
	memset(x, 0, sizeof(*x));
	memcpy(x->r, c->r, sizeof(c->r));
	memcpy(&x->xffr[0], c->xf, sizeof(c->xf));
	memcpy(&x->xffr[16], c->fr, sizeof(c->fr));
	x->fpul = c->fpul;
	x->mac.l = c->macl;
	x->mac.h = c->mach;
	x->pr = c->pr;
	x->pc = c->pc;
	x->sr.T = (u32)c->t;
	x->fpscr.full = c->fpscr;
	x->old_fpscr.full = c->old_fpscr;
}

static void gt_from_x(gt_cpu_t *c, const Sh4Context *x)
{
	memcpy(c->r, x->r, sizeof(c->r));
	memcpy(c->xf, &x->xffr[0], sizeof(c->xf));
	memcpy(c->fr, &x->xffr[16], sizeof(c->fr));
	c->fpul = x->fpul;
	c->macl = x->mac.l;
	c->mach = x->mac.h;
	c->pr = x->pr;
	c->pc = x->pc;
	c->t = (int)x->sr.T;
	c->fpscr = x->fpscr.full;
	c->old_fpscr = x->old_fpscr.full;
}

/* the ways a test breaks the trap's result, to see it found */
enum { GT_WHOLE, GT_BREAK_REG, GT_BREAK_FR, GT_BREAK_BYTE, GT_BREAK_T, GT_BREAK_FPUL, GT_BREAK_SENT, GT_BREAKS };
static unsigned long gt_calls[GT_ROUTINES], gt_fell[GT_ROUTINES], gt_instr[GT_ROUTINES], gt_sends[GT_ROUTINES];
static u32 gt_touch;   /* a byte a call writes, for GT_BREAK_BYTE */
static const pdc_patch_title_t *gt_title;   /* whose trap is run */

/* The routine at pc and the trap, from the same memory and registers (c):
 * 1 the same after, 0 not. took: whether the trap did it at once. */
static int gt_same(const gt_cpu_t *c0, u32 pc, int k, int brk, int *took)
{
	gt_cpu_t a = *c0, b;
	Sh4Context x;
	unsigned long before = gt_ran;
	u32 i;
	int ok = 1;

	memcpy(gt_kept, mem, GT_SPAN);
	/* the routine */
	gt_sq_a.n = 0;
	memset(gt_sq_a.q, 0x5A, 64);
	gt_sq_now = &gt_sq_a;
	if (!gt_sh4(&a))
	{
		printf("FAIL: %08X did not return\n", pc);
		fails++;
		return 0;
	}
	gt_instr[k] += gt_ran - before;
	gt_sends[k] += gt_sq_a.n;
	memcpy(gt_other, mem, GT_SPAN);
	memcpy(mem, gt_kept, GT_SPAN);
	/* the trap, and the routine on from where it leaves it */
	gt_sq_b.n = 0;
	memset(gt_sq_b.q, 0x5A, 64);
	gt_sq_now = &gt_sq_b;
	gt_to_x(c0, &x);
	CHECK(gt_title->trap(0, pc, &x) == 1);
	*took = x.pc == GT_BACK;
	gt_from_x(&b, &x);
	if (!*took && !gt_sh4(&b))
	{
		printf("FAIL: %08X did not return after the trap\n", pc);
		fails++;
		memcpy(mem, gt_kept, GT_SPAN);
		return 0;
	}
	switch (brk)
	{
		case GT_BREAK_REG:  b.r[(unsigned)k % 8] ^= 1; break;
		case GT_BREAK_FR:   b.fr[3] = gt_f(gt_u(b.fr[3]) ^ 1); break;
		case GT_BREAK_BYTE: *at(gt_touch) ^= 1; break;
		case GT_BREAK_T:    b.t = !b.t; break;
		case GT_BREAK_FPUL: b.fpul ^= 0x100; break;
		case GT_BREAK_SENT: if (gt_sq_b.n) gt_sq_b.block[gt_sq_b.n / 2][3] ^= 1; else gt_sq_b.n++; break;
	}
	if (memcmp(a.r, b.r, sizeof(a.r)) || memcmp(a.fr, b.fr, sizeof(a.fr)) || memcmp(a.xf, b.xf, sizeof(a.xf))
			|| a.fpul != b.fpul || a.macl != b.macl || a.mach != b.mach || a.pr != b.pr || a.t != b.t
			|| a.fpscr != b.fpscr || a.old_fpscr != b.old_fpscr)
		ok = 0;
	if (memcmp(gt_other, mem, GT_SPAN))
		ok = 0;
	if (memcmp(gt_sq_a.q, gt_sq_b.q, 64) || gt_sq_a.n != gt_sq_b.n)
		ok = 0;
	for (i = 0; ok && i < gt_sq_a.n && i < GT_SENT_MAX; i++)
		if (gt_sq_a.at[i] != gt_sq_b.at[i] || memcmp(gt_sq_a.block[i], gt_sq_b.block[i], 32))
			ok = 0;
	if (!ok && brk == GT_WHOLE)
	{
		for (i = 0; i < 16; i++)
			if (a.r[i] != b.r[i])
				printf("  r%u %08X, the trap's %08X\n", i, a.r[i], b.r[i]);
		for (i = 0; i < 16; i++)
			if (gt_u(a.fr[i]) != gt_u(b.fr[i]) || gt_u(a.xf[i]) != gt_u(b.xf[i]))
				printf("  fr%u/xf%u %08X %08X, the trap's %08X %08X\n", i, i, gt_u(a.fr[i]), gt_u(a.xf[i]),
						gt_u(b.fr[i]), gt_u(b.xf[i]));
		printf("  fpul %08X macl %08X T %d fpscr %08X, the trap's %08X %08X %d %08X; sent %u, %u\n", a.fpul,
				a.macl, a.t, a.fpscr, b.fpul, b.macl, b.t, b.fpscr, gt_sq_a.n, gt_sq_b.n);
		for (i = 0; i < GT_SPAN && gt_other[i] == mem[i]; i++)
			;
		if (i < GT_SPAN)
			printf("  memory at %08X: %02X, the trap's %02X\n", 0x8C000000u + i, gt_other[i], mem[i]);
	}
	memcpy(mem, gt_kept, GT_SPAN);
	return ok;
}

static u32 gt_seed;
static u32 gt_rnd(void)
{
	gt_seed = gt_seed * 1664525u + 1013904223u;
	return gt_seed >> 8;
}
/* a float, now and then one of the odd ones */
static float gt_float(float range)
{
	const u32 k = gt_rnd() % 64;

	switch (k)
	{
		case 0: return 0.0f;
		case 1: return gt_f(0x80000000u);
		case 2: return gt_f(0x7F800000u);
		case 3: return gt_f(0xFF800000u);
		case 4: return gt_f(0x7FC00000u | (gt_rnd() & 0xFFu));
		case 5: return gt_f(0x00000001u + (gt_rnd() & 0x7FFFFu));
		case 6: return gt_f(0x7F000000u | (gt_rnd() & 0x7FFFFFu));
	}
	return ((float)(gt_rnd() % 200001u) / 100000.0f - 1.0f) * range;
}
static void gt_putf(u32 a, float f) { wr(a, gt_u(f)); }

static void gt_cpu(gt_cpu_t *c, u32 pc)
{
	u32 i;

	memset(c, 0, sizeof(*c));
	for (i = 0; i < 16; i++)
	{
		c->r[i] = gt_rnd() | gt_rnd() << 24;
		c->fr[i] = gt_float(4.0f);
		c->xf[i] = gt_float(2.0f);
	}
	c->r[15] = GT_STACK;
	c->pr = GT_BACK;
	c->pc = pc;
	c->fpul = gt_rnd();
	c->macl = gt_rnd();
	c->mach = gt_rnd();
	c->t = (int)(gt_rnd() & 1);
	c->fpscr = 0x00040001u | (gt_rnd() % 4 == 0 ? 0x00200000u : 0);
	c->old_fpscr = c->fpscr;
}

#define GT_IN   0x8C600000u
#define GT_OUT  0x8C640000u
#define GT_TAB  0x8C700000u

/* the strips of a call: each its count (its sign the winding) and its
 * vertices, an index and u and v each, and (extra) halfwords after each
 * past the second; indices into the table's n */
static u32 gt_strips(u32 p, u32 strips, u32 n, u32 extra, int neg)
{
	u32 s, v, e;

	for (s = 0; s < strips; s++)
	{
		const u32 k = 3 + gt_rnd() % 18;

		_vmem_WriteMem16(p, (u16)(gt_rnd() % 2 ? k : 0u - k));
		p += 2;
		for (v = 0; v < k; v++)
		{
			const u32 idx = gt_rnd() % n;

			_vmem_WriteMem16(p, (u16)(neg && gt_rnd() % 4 == 0 ? idx - n : idx));
			_vmem_WriteMem16(p + 2, (u16)gt_rnd());
			_vmem_WriteMem16(p + 4, (u16)gt_rnd());
			p += 6;
			for (e = 0; v >= 2 && e < extra; e++, p += 2)
				_vmem_WriteMem16(p, (u16)gt_rnd());
		}
	}
	return p;
}

/* the projection's and the transforms' parameters at GT_IN */
static void gt_params(u32 n, u32 src, u32 dst, int light)
{
	u32 i;

	for (i = 0; i < 13; i++)
		gt_putf(GT_IN + i * 4, gt_float(i < 3 ? 1.0f : 400.0f));
	if (light)
	{
		gt_putf(GT_IN + 12, gt_float(2.0f));
		gt_putf(GT_IN + 16, gt_float(0.5f));
	}
	wr(GT_IN + 20, n);
	wr(GT_IN + 24, src);
	wr(GT_IN + 28, gt_rnd());
	wr(GT_IN + 32, dst);
}

/* the vertices' table: n of them, (size) bytes each, the z in view
 * mostly in front */
static void gt_table(u32 base, u32 n, u32 size, int cel)
{
	u32 i, w;

	for (i = 0; i < n; i++)
		for (w = 0; w < size / 4; w++)
		{
			const u32 a = base + i * size + w * 4;

			if (cel && w == 0)
				wr(a, gt_rnd() % 2);
			else if (w == (cel ? 3u : 2u))
				gt_putf(a, gt_rnd() % 8 ? 0.001f + (float)(gt_rnd() % 1000) / 999.0f : gt_float(2.0f));
			else
				gt_putf(a, gt_float(cel && w == 4 ? 1.0f : 500.0f));
		}
}

/* Where a game's Ninja keeps what its chunk routines read and count
 * besides their parameters (their literals): the strips' two counts, and
 * the cut's flags, view, scales, colours' kind, flat shading and count */
typedef struct gt_ninja_at
{
	u32 count_v, count_i;
	u32 flags, view, sx, sy, mode, flat;
} gt_ninja_at_t;

/* a table vertex for the strips near the eye: x, y, 1/z (in front, past
 * the near plane, behind, or one of the odd floats) and the intensity
 * (or a packed colour) */
static void gt_near_vertex(u32 a)
{
	const u32 k = gt_rnd() % 8;

	gt_putf(a, gt_float(500.0f));
	gt_putf(a + 4, gt_float(500.0f));
	gt_putf(a + 8, k < 4 ? 0.001f + (float)(gt_rnd() % 1000) / 999.0f : k < 6 ? 1.0f + (float)(gt_rnd() % 1000) / 100.0f
		: k == 6 ? -0.01f - (float)(gt_rnd() % 1000) / 100.0f : gt_float(2.0f));
	if (gt_rnd() % 2)
		wr(a + 12, gt_rnd() | gt_rnd() << 24);
	else
		gt_putf(a + 12, gt_float(1.0f));
}

/* A call of Ninja's routine of kind (PDC_NINJA_*) at pc, its memory and
 * registers made at random; touch: a byte it writes, for GT_BREAK_BYTE */
static void gt_ninja_case(gt_cpu_t *c, unsigned kind, u32 pc, const gt_ninja_at_t *at)
{
	u32 n, i;

	gt_cpu(c, pc);
	gt_touch = GT_STACK - 4;
	switch (kind)
	{
	case PDC_NINJA_CNK_V:
	case PDC_NINJA_CNK_VN:
	{
		const u32 step = kind == PDC_NINJA_CNK_V ? 16u : 24u;

		n = 1 + gt_rnd() % 100;
		for (i = 0; i < n * step / 4; i++)
			gt_putf(GT_TAB + i * 4, gt_float(i % (step / 4) < 3 ? 300.0f : 1.0f));
		gt_params(n, GT_TAB, gt_rnd() % 4 ? GT_SQ + (gt_rnd() % 64) * 16 : GT_OUT, kind != PDC_NINJA_CNK_V);
		c->r[4] = GT_IN;
		if (kind == PDC_NINJA_CNK_V)
			gt_touch = GT_IN + 4;
		break;
	}
	case PDC_NINJA_CNK_VC:
	case PDC_NINJA_CNK_VW:
	{
		const u32 step = kind == PDC_NINJA_CNK_VC ? 12u : 28u;

		n = 1 + gt_rnd() % 100;
		for (i = 0; i < n * step / 4; i++)
			if (i % (step / 4) == 2 && gt_rnd() % 4)
				gt_putf(GT_TAB + i * 4, gt_rnd() % 2 ? 0.5f + (float)(gt_rnd() % 1000) / 10.0f
					: (float)(gt_rnd() % 1000) / 1000.0f);
			else if (i % (step / 4) == 6)
				wr(GT_TAB + i * 4, gt_rnd() | gt_rnd() << 24);
			else
				gt_putf(GT_TAB + i * 4, gt_float(300.0f));
		gt_params(n, GT_TAB, gt_rnd() % 4 ? GT_SQ + (gt_rnd() % 64) * 16 : GT_OUT, 0);
		c->r[4] = GT_IN;
		gt_touch = GT_IN + 4;
		break;
	}
	case PDC_NINJA_CNK_STRIP:
	{
		const u32 strips = 1 + gt_rnd() % 8, extra = gt_rnd() % 4;

		c->r[6] = strips | extra << 14 | (gt_rnd() << 16);
		gt_strips(GT_IN, strips, 300, extra, 1);
		gt_table(GT_TAB, 300, 16, 0);
		for (i = 0; i < 100 * 4; i++)
			gt_putf(GT_TAB - 100 * 16 + i * 4, gt_float(300.0f));
		wr(at->count_i, gt_rnd());
		wr(at->count_v, gt_rnd());
		c->r[4] = GT_IN;
		c->r[5] = GT_TAB;
		c->r[7] = GT_SQ + (gt_rnd() % 64) * 32;
		c->fr[4] = gt_float(0.01f);
		gt_touch = at->count_v;
		break;
	}
	case PDC_NINJA_CNK_NEAR:
	{
		const u32 strips = 1 + gt_rnd() % 8, extra = gt_rnd() % 4;

		c->r[6] = strips | extra << 14 | (gt_rnd() << 16);
		gt_strips(GT_IN, strips, 300, extra, 1);
		for (i = 0; i < 400; i++)
			gt_near_vertex(GT_TAB - 100 * 16 + i * 16);
		wr(at->count_i, gt_rnd());
		wr(at->count_v, gt_rnd());
		/* (the cut's: done or not, its view, its colours packed (35) or
		 * not, flat or not) */
		wr(at->flags, (gt_rnd() % 8 == 0 ? 0x10000u : 0) | (gt_rnd() & ~0x10000u));
		for (i = 0; i < 5; i++)
			gt_putf(at->view + i * 4, gt_float(i == 0 ? 2.0f : 400.0f));
		gt_putf(at->sx, gt_float(2.0f));
		gt_putf(at->sy, gt_float(2.0f));
		wr(at->mode, gt_rnd() % 2 ? 35u : gt_rnd() % 40);
		wr(at->flat, gt_rnd() % 4 == 0 ? gt_rnd() | 1u : 0);
		c->r[4] = GT_IN;
		c->r[5] = GT_TAB;
		c->r[7] = GT_SQ + (gt_rnd() % 64) * 32;
		c->fr[4] = gt_float(0.01f);
		break;
	}
	}
}

#endif
