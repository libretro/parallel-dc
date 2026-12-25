#include <stddef.h>

#include "patch_manager.h"
#include "patch_cri.h"
#include "patch_ninja.h"
#include "hw/sh4/sh4_if.h"
#include "hw/sh4/sh4_mem.h"

/* MK-51035 V1.004, Crazy Taxi: Code Optimizations (docs/patch-ct.md).
 *
 * The waits of the display library (KAMUI Ver 1.11.0.1 and the display library around it) spin: each turn
 * calls a callback the game leaves empty and looks at words the interrupt
 * handlers set. The call (jsr) becomes SLEEP: the SH4 stands still until
 * an interrupt, the instruction after it (the call's delay slot, which
 * loads the callback's argument) runs as before, and the loop looks at
 * the words again. Nothing else reads the registers the empty callback
 * would have left (it changes none) or pr, which the function sets again
 * before its next return.
 * - 0x8C1583FC: the wait for the scene to be drawn (0x8C1583A0): the callback at 0x0C2E7D88 (0x0C156C30: rts, nop); the flag 0x0C2E7E94, the count 0x0C2E7E90.
 * - 0x8C15843C: the same function's second wait, up to 20 vertical blanks.
 */
static const pdc_patch_write_t idle_off[] =
{
	{0x8C1583FCu, 0x420Bu, 16}, {0x8C15843Cu, 0x420Bu, 16}
};

static const pdc_patch_write_t idle_on[] =
{
	{0x8C1583FCu, 0x001Bu, 16}, {0x8C15843Cu, 0x001Bu, 16}
};

static const pdc_patch_write_t *idle_loops(int on, size_t *count)
{
	*count = sizeof(idle_on) / sizeof(idle_on[0]);
	return on ? idle_on : idle_off;
}

/* (no FPS Unlock) */
static const pdc_patch_write_t *fps_unlock(unsigned fps, size_t *count)
{
	(void)fps;
	*count = 0;
	return NULL;
}

static unsigned cpu_percent(unsigned fps)
{
	(void)fps;
	return 100;
}

/* ---- Code Optimizations: the models' strips (docs/patch-ct.md) ----
 *
 * The taxi, the cars, the people and the town are models of the game's own
 * library: 0x8C080E20 walks one, sends each strip list's header and calls
 * 0x8C081200 for its vertices, which are transformed (FTRV), divided
 * (FDIV), lit (FIPR) and sent by the store queues, 32 bytes each. A list is
 * a word (how many vertices) and the vertices: 32 bytes each (x, y, z, the
 * normal, u and v) with x's lowest bit set, or, that bit clear, two words,
 * the second how far on from them the vertex is. A word past 0 with bit 7
 * after a strip begins another; any other ends the routine. r8 is
 * how it is lit: 0 by one light (ct_lit), odd with no light (ct_flat), else
 * with a table for the highlights (ct_shine).
 *
 * The routine's first instruction is a trap. What the hook leaves is what
 * the SH4's code leaves: memory, the store queues and what each pref
 * sends, every register, FPUL, T and FPSCR. Where a vertex or a list is
 * not in main memory, the SH4 goes on from there (the hook leaves its
 * registers as they are at that instruction). The time the SH4 takes for it
 * is spent (pdc_patch_spend()): the game's writes to the sound chip after
 * it come when they did. */
#define CT_STRIPS      0x8C081200u
#define CT_STRIPS_OWN  0x2888u /* tst r8,r8 */

static const pdc_patch_write_t code_off[] = { {CT_STRIPS, CT_STRIPS_OWN, 16} };
static const pdc_patch_write_t code_on[]  = { {CT_STRIPS, PDC_PATCH_TRAP, 16} };

static const pdc_patch_write_t *code(int on, size_t *count)
{
	*count = sizeof(code_on) / sizeof(code_on[0]);
	return on ? code_on : code_off;
}

/* the registers it uses: fv0, fv4 and fv8, and fr12 to fr15 (the light and
 * the ambient) and XMTRX as they are */
typedef struct ct_cpu
{
	u32 r0, r1, r2, r3, r4, r5, r6, r7, r14;
	float a[4], b[4], c[4];
	u32 fpul, t;
	u32 pc;                  /* 0: the routine's end */
	pdc_ninja_mem_t m;
	float light[4];          /* fr12 to fr15 */
	double xf[16];           /* XMTRX, in the doubles FTRV sums in */
} ct_cpu_t;

/* [a, a + len) in main memory, in one piece (the game runs in P0;
 * nj_main() takes P1 and P2 alone), a word's address */
static TYPES_INLINE int ct_main(const pdc_ninja_mem_t *m, u32 a, u32 len)
{
	return (a & 0x1C000003u) == 0x0C000000u && a < 0xE0000000u && (a & m->mask) + len <= m->mask + 1;
}
/* a list of n vertices at p, sent from q */
static TYPES_INLINE int ct_list(const pdc_ninja_mem_t *m, u32 p, u32 n, u32 q)
{
	return n != 0 && n <= NJ_GEO_MAX && ct_main(m, p, n * 32u + 64u)
		&& NJ_IS_SQ(q) && (q & 0x03FFFFFFu) <= 0x03000000u;
}
/* two floats of main memory */
static TYPES_INLINE void ct_rd2(const pdc_ninja_mem_t *m, u32 a, float *d)
{
	memcpy(d, &m->ram[a & m->mask], 8);
}
/* two floats, and a word, into a store queue's block (a float at a time:
 * the host has just stored them so) */
static TYPES_INLINE void ct_wr2(u8 *q, const float *s)
{
	memcpy(&q[0], &s[0], 4);
	memcpy(&q[4], &s[1], 4);
}
static TYPES_INLINE void ct_wr1(u8 *q, u32 v)
{
	memcpy(q, &v, 4);
}
/* ftrv xmtrx,fv, its fourth 1: nj_ftrv()'s, the matrix in doubles already */
static TYPES_INLINE void ct_ftrv(const double *xf, float *v)
{
	const double a = v[0], b = v[1], c = v[2];

	v[0] = nj_nan((float)(xf[0] * a + xf[4] * b + xf[8] * c + xf[12]));
	v[1] = nj_nan((float)(xf[1] * a + xf[5] * b + xf[9] * c + xf[13]));
	v[2] = nj_nan((float)(xf[2] * a + xf[6] * b + xf[10] * c + xf[14]));
	v[3] = nj_nan((float)(xf[3] * a + xf[7] * b + xf[11] * c + xf[15]));
}
/* the list's next word */
static TYPES_INLINE u32 ct_next(ct_cpu_t *s)
{
	u32 v;

	memcpy(&v, &s->m.ram[s->r4 & s->m.mask], 4);
	s->r4 += 4;
	return v;
}
/* where a vertex is, after its two words: r14 (or r1) */
static TYPES_INLINE u32 ct_vertex(ct_cpu_t *s, u32 to)
{
	s->t = (s->r0 & 1u) == 0;
	to += s->r4;
	if (!s->t)
	{
		to = s->r4 - 8;
		s->r4 += 24;
	}
	return to;
}
/* the first vertex */
static TYPES_INLINE void ct_first(ct_cpu_t *s)
{
	s->r0  = nj_r32(&s->m, s->r4);
	s->r14 = s->r4;
	s->r4 += 32;
	s->t   = (s->r0 & 1u) == 0;
	if (s->t)
	{
		s->r14 = nj_r32(&s->m, s->r14 + 4);
		s->r4 -= 24;
		s->r14 += s->r4;
	}
}

/* r8 odd: no light, the colours 1 and 0. One vertex: the last one, at (p),
 * divided and sent, and (n) loaded and transformed */
static TYPES_INLINE void ct_flat_step(ct_cpu_t *s, float *p, float *n)
{
	const pdc_ninja_mem_t *const m = &s->m;
	u8 *q = &m->sq[s->r6 & 32u];

	ct_rd2(m, s->r14, &n[0]);
	n[2] = nj_rf(m, s->r14 + 8);
	n[3] = 1.0f;
	s->r14 += 24;
	p[2] = nj_nan(p[2] * p[3]);
	p[1] = nj_nan(p[1] * p[3]);
	ct_wr2(&q[16], &s->a[0]);
	ct_wr2(&q[8], &p[2]);
	ct_ftrv(s->xf, n);
	ct_wr2(q, &p[0]);
	ct_wr1(q, s->r2);
	ct_rd2(m, s->r14, &s->a[0]);
	m->send(s->r6 - 24);
	s->r6 += 32;
}

static void ct_flat(ct_cpu_t *s)
{
	const pdc_ninja_mem_t *const m = &s->m;
	int ok = 1, second = 0;

	s->r3 = ct_next(s);
	s->a[2] = 1.0f;
	s->a[3] = 0.0f;
	ct_wr2(&m->sq[((s->r6 - 32) & 32u) + 24], &s->a[2]);
	ct_wr2(&m->sq[(s->r6 & 32u) + 24], &s->a[2]);
	s->r6 += 24;
	ct_first(s);
	if (!ct_main(m, s->r14, 32))
	{
		s->pc = 0x8C08122Eu;
		return;
	}
	ct_rd2(m, s->r14, &s->b[0]);
	s->b[2] = nj_rf(m, s->r14 + 8);
	s->b[3] = 1.0f;
	s->r14 += 24;
	ct_rd2(m, s->r14, &s->a[0]);
	ct_ftrv(s->xf, s->b);
	for (;;)
	{
		/* 0x8C08123A and 0x8C08127A: 1/w of the vertex loaded, and the next
		 * one's words */
		float *p = second ? s->c : s->b, *n = second ? s->b : s->c;

		p[3]   = nj_nan(1.0f / p[0]);
		s->r3--;
		s->r0  = ct_next(s);
		s->r14 = ct_next(s);
		if (s->r3)
		{
			s->r2  = s->r6;
			s->r14 = ct_vertex(s, s->r14);
		}
		else
		{
			s->t  = (s32)s->r0 > 0;
			s->r2 = ct_next(s);
			if (!s->t)
				break;
			s->t  = (s->r0 & 128u) == 0;
			s->r3 = s->r14;
			if (s->t)
				break;
			s->r0  = s->r2;
			s->r2  = 0xFFFFFFFFu;
			s->r14 = ct_next(s);
			ok     = ct_list(m, s->r4 - 12, s->r3, s->r6);
			s->r14 = ct_vertex(s, s->r14);
		}
		if (!ok || !ct_main(m, s->r14, 32))
		{
			s->pc = second ? 0x8C081290u : 0x8C081254u;
			return;
		}
		ct_flat_step(s, p, n);
		if (second)
			s->r5 += 64;
		second = !second;
	}
	/* the last vertex */
	s->r4 -= 12;
	if (second)
	{
		memcpy(s->b, s->c, sizeof(s->b));
		s->r5 += 32;
	}
	s->b[2] = nj_nan(s->b[2] * s->b[3]);
	s->r2   = 0xFFFFFFFFu;
	s->b[1] = nj_nan(s->b[1] * s->b[3]);
	s->r5  += 32;
	s->r6  -= 24;
	{
		u8 *q = &m->sq[s->r6 & 32u];

		ct_wr2(&q[16], &s->a[0]);
		ct_wr2(&q[8], &s->b[2]);
		ct_wr2(q, &s->b[0]);
		ct_wr1(q, s->r2);
	}
	m->send(s->r6);
	s->r6 += 32;
}

/* r8 0: one light, the ambient at the least */
static void ct_lit(ct_cpu_t *s)
{
	const pdc_ninja_mem_t *const m = &s->m;
	int ok = 1, second = 0;
	u32 *uv = &s->r14, *to = &s->r1;
	u8 *q;

	s->r3  = ct_next(s);
	s->r6 += 32;
	s->a[2] = 0.0f;
	ct_first(s);
	if (!ct_main(m, s->r14, 32))
	{
		s->pc = 0x8C081340u;
		return;
	}
	s->r2 = s->r6;
	ct_rd2(m, s->r14, &s->b[0]);
	ct_rd2(m, s->r14 + 8, &s->b[2]);
	ct_rd2(m, s->r14 + 16, &s->a[0]);
	s->r14 += 24;
	s->a[2] = nj_nan(s->a[2] + s->b[3]);
	s->b[3] = 1.0f;
	s->a[3] = 0.0f;
	ct_ftrv(s->xf, s->b);
	for (;;)
	{
		/* 0x8C081350 and 0x8C0813A6: p the vertex loaded, at uv its u and
		 * v; n the next one, at to */
		float *p = second ? s->c : s->b, *n = second ? s->b : s->c;

		uv = second ? &s->r1 : &s->r14;
		to = second ? &s->r14 : &s->r1;
		s->r0   = ct_next(s);
		s->r3--;
		s->fpul = nj_u(s->light[3]);
		p[3]    = nj_nan(1.0f / p[0]);
		*to     = ct_next(s);
		s->a[3] = nj_fipr(s->a, s->light);
		s->a[2] = s->light[3];
		if (s->r3)
			*to = ct_vertex(s, *to);
		else
		{
			s->t  = (s32)s->r0 > 0;
			s->r2 = 0xFFFFFFFFu;
			if (!s->t)
				break;
			s->t  = (s->r0 & 128u) == 0;
			s->r3 = *to;
			if (s->t)
				break;
			s->r0 = ct_next(s);
			*to   = ct_next(s);
			ok    = ct_list(m, s->r4 - 12, s->r3, s->r6);
			*to   = ct_vertex(s, *to);
		}
		if (!ok || !ct_main(m, *to, 32))
		{
			s->pc = second ? 0x8C0813C2u : 0x8C08136Eu;
			return;
		}
		s->t = s->a[3] > 0.0f;
		if (s->t)
			s->a[2] = nj_nan(s->a[2] + s->a[3]);
		q = &m->sq[(s->r6 - 32) & 32u];
		s->a[3] = 0.0f;
		ct_rd2(m, *uv, &s->a[0]);
		ct_wr2(&q[24], &s->a[2]);
		ct_wr2(&q[16], &s->a[0]);
		s->a[2] = nj_nan(s->a[2] - s->a[2]);
		ct_rd2(m, *to, &n[0]);
		ct_rd2(m, *to + 8, &n[2]);
		ct_rd2(m, *to + 16, &s->a[0]);
		*to += 24;
		p[2] = nj_nan(p[2] * p[3]);
		s->a[2] = nj_nan(s->a[2] + n[3]);
		n[3] = 1.0f;
		p[1] = nj_nan(p[1] * p[3]);
		s->r5 += 32;
		ct_wr2(&q[8], &p[2]);
		ct_ftrv(s->xf, n);
		ct_wr2(q, &p[0]);
		ct_wr1(q, s->r2);
		s->r6 -= 32;
		s->r2 = s->r6;
		m->send(s->r6);
		s->r6 += 64;
		second = !second;
	}
	/* the last vertex */
	if (second)
		memcpy(s->b, s->c, sizeof(s->b));
	else
		s->r1 = s->r14;
	s->a[0] = 0.0f;
	s->t = s->a[3] > 0.0f;
	ct_rd2(m, s->r1, &s->c[2]);
	if (s->t)
		s->a[2] = nj_nan(s->a[2] + s->a[3]);
	s->a[3] = 0.0f;
	s->b[2] = nj_nan(s->b[2] * s->b[3]);
	s->b[1] = nj_nan(s->b[1] * s->b[3]);
	s->r6 -= 32;
	q = &m->sq[s->r6 & 32u];
	ct_wr2(&q[24], &s->a[2]);
	ct_wr2(&q[16], &s->c[2]);
	s->r4 -= 8;
	ct_wr2(&q[8], &s->b[2]);
	s->r5 += 32;
	ct_wr2(q, &s->b[0]);
	ct_wr1(q, s->r2);
	m->send(s->r6);
	s->r6 += 32;
}

/* r8 a table: one light and a highlight, from the table at r8 by its
 * strength (fv8, the half way's direction), past 309 */
static void ct_shine(ct_cpu_t *s, u32 table)
{
	const pdc_ninja_mem_t *const m = &s->m;
	int ok = 1;

	s->r3  = ct_next(s);
	s->r6 -= 32;
	s->r2  = 309;
	ct_first(s);
	if (!ct_main(m, s->r14, 32))
	{
		s->pc = 0x8C081492u;
		return;
	}
	ct_rd2(m, s->r14, &s->b[0]);
	s->r14 += 8;
	for (;;)
	{
		u8 *q;

		/* 0x8C081494 */
		ct_rd2(m, s->r14, &s->b[2]);
		s->r7   = s->r6;
		s->a[2] = nj_nan(0.0f + s->b[3]);
		s->b[3] = 1.0f;
		s->r6  += 64;
		s->r5  += 32;
		ct_rd2(m, s->r14 + 8, &s->a[0]);
		s->r14 += 16;
		s->a[3] = 0.0f;
		ct_ftrv(s->xf, s->b);
		s->c[3] = 0.0f;
		s->r3--;
		s->r0   = ct_next(s);
		s->r1   = s->r14;
		s->a[3] = nj_fipr(s->a, s->light);
		s->b[3] = nj_nan(1.0f / s->b[0]);
		if (s->r3)
		{
			s->r14 = ct_next(s);
			s->r14 = ct_vertex(s, s->r14);
		}
		else
		{
			s->r7 = 0xFFFFFFFFu;
			if ((s32)s->r0 > 0 && (s->r0 & 128u) != 0)
			{
				s->r3  = ct_next(s);
				s->r0  = ct_next(s);
				s->r14 = ct_next(s);
				ok     = ct_list(m, s->r4 - 12, s->r3, s->r6);
				s->r14 = ct_vertex(s, s->r14);
			}
			else
			{
				/* (the end; r14 as if the vertex's words were here) */
				s->r4 -= 4;
				s->r14 = s->r4 - 32;
			}
		}
		/* 0x8C0814C0 and 0x8C0814DE */
		s->fpul = nj_u(s->light[3]);
		s->c[3] = nj_fipr(s->c, s->a);
		s->a[2] = s->light[3];
		if (s->a[3] > 0.0f)
		{
			s->a[2] = nj_nan(s->a[2] + s->a[3]);
			s->a[3] = 0.0f;
			s->fpul = nj_ftrc(s->c[3]);
			s->r0   = s->fpul << 2;
			if ((s32)s->fpul > (s32)s->r2)
			{
				if (!ct_main(m, s->r0 + table, 4))
				{
					s->t  = 1;
					s->pc = 0x8C0814FEu;
					return;
				}
				s->a[3] = nj_rf(m, s->r0 + table);
			}
		}
		else
			s->a[3] = 0.0f;
		/* 0x8C08150A */
		ct_rd2(m, s->r1, &s->a[0]);
		s->b[2] = nj_nan(s->b[2] * s->b[3]);
		s->b[1] = nj_nan(s->b[1] * s->b[3]);
		s->r6  -= 32;
		q = &m->sq[s->r6 & 32u];
		ct_wr2(&q[24], &s->a[2]);
		ct_wr2(&q[16], &s->a[0]);
		s->t = s->r3 == 0;
		ct_wr2(&q[8], &s->b[2]);
		ct_wr2(q, &s->b[0]);
		ct_wr1(q, s->r7);
		if (s->t)
			break;
		if (!ok || !ct_main(m, s->r14, 32))
		{
			s->pc = 0x8C08151Eu;
			return;
		}
		ct_rd2(m, s->r14, &s->b[0]);
		s->r14 += 8;
		m->send(s->r6);
	}
	m->send(s->r6);
	s->r6 += 32;
}

/* 0x8C081200, done here: 1, or 0 left to the game, nothing written */
static int ct_strips(Sh4Context *c, const pdc_ninja_mem_t *m)
{
	ct_cpu_t s;
	unsigned i;

	if (c->fpscr.PR || c->fpscr.SZ || !m->sq || (c->r[6] & 31u) || !nj_sq(m, c->r[6] - 32, 64)
			|| !ct_main(m, c->r[4], 4) || !ct_list(m, c->r[4], nj_r32(m, c->r[4]), c->r[6]))
		return 0;
	s.r0  = c->r[0];
	s.r1  = c->r[1];
	s.r2  = c->r[2];
	s.r3  = c->r[3];
	s.r4  = c->r[4];
	s.r5  = c->r[5];
	s.r6  = c->r[6];
	s.r7  = c->r[7];
	s.r14 = c->r[14];
	memcpy(s.a, &c->xffr[16], sizeof(s.a));
	memcpy(s.b, &c->xffr[20], sizeof(s.b));
	memcpy(s.c, &c->xffr[24], sizeof(s.c));
	s.fpul  = c->fpul;
	s.t     = 0;
	s.pc    = 0;
	s.m     = *m;
	for (i = 0; i < 16; i++)
		s.xf[i] = c->xffr[i];
	memcpy(s.light, &c->xffr[28], sizeof(s.light));
	if (!c->r[8])
		ct_lit(&s);
	else if (c->r[8] & 1u)
		ct_flat(&s);
	else
		ct_shine(&s, c->r[8]);
	c->r[0]  = s.r0;
	c->r[1]  = s.r1;
	c->r[2]  = s.r2;
	c->r[3]  = s.r3;
	c->r[4]  = s.r4;
	c->r[5]  = s.r5;
	c->r[6]  = s.r6;
	c->r[7]  = s.r7;
	c->r[14] = s.r14;
	memcpy(&c->xffr[16], s.a, sizeof(s.a));
	memcpy(&c->xffr[20], s.b, sizeof(s.b));
	memcpy(&c->xffr[24], s.c, sizeof(s.c));
	c->fpul = s.fpul;
	c->sr.T = s.t;
	if (s.pc)
	{
		/* (in the middle: the pairs moved, as the routine sets it) */
		c->fpscr.SZ = 1;
		c->pc = s.pc;
	}
	else
		c->pc = c->pr;
	return 1;
}

/* What the SH4 spends on the strips from (list), sent from (sq): its
 * instructions but the FPU's, by how many vertices it sent and how many of
 * them were in the list (32 bytes for 8); within 2 in a hundred of it */
static u32 ct_time(const Sh4Context *c, u32 list, u32 sq)
{
	const u32 n = (c->r[6] - sq) / 32, here = (c->r[4] - list - n * 8) / 24;

	return 15 + n * (!c->r[8] ? 34 : (c->r[8] & 1u) ? 33 : 41) / 2 + here * 3;
}

static int ct_strips_trap(u32 pc, Sh4Context *cpu)
{
	const u32 list = cpu->r[4], sq = cpu->r[6];
	pdc_ninja_mem_t m;

	if (((pc ^ CT_STRIPS) & 0x1FFFFFFFu) != 0)
		return 0;
	if (pdc_patch_manager_code())
	{
		pdc_ninja_mem_now(&m);
		if (ct_strips(cpu, &m))
		{
			if (pdc_patch_spend)
				pdc_patch_spend(ct_time(cpu, list, sq));
			return 1;
		}
	}
	/* the game's own: tst r8,r8 */
	cpu->sr.T = cpu->r[8] == 0;
	cpu->pc   = pc + 2;
	return 1;
}

/* ---- Fast I/O Enhancements: a load finished in the call ----
 *
 * docs/patch-ct.md; patch_cri.c has the traps. The game's loads, which
 * all wait for the disc and do nothing else: a file whole (0x8C02D4E2),
 * the voices' first piece (0x8C02E7B4) and the heads of a course's pieces
 * and of its land's (0x8C02F1A4, 0x8C02F25C). Left to the drive: the
 * pieces of a course and the voices the game asks for and goes on
 * (0x8C02DFC2, 0x8C02E0E8, 0x8C02E82A), and the music.
 *
 * And a wait for nothing before a course: the game gives back every
 * texture a course may have had (0x8C02EDFC), each until the free video
 * memory grows (0x8C02EDBC, r4 the texture), a hundred tries at the most.
 * One that is not loaded (its count in the table at 0x8C2AC120, 8 bytes
 * each, is 0) is given back by no try and changes nothing: 336 of them
 * are three seconds of counting the free blocks. The routine's first
 * instruction is a trap that answers 0, as it would, for such a one. */
#define CT_GIVE_BACK      0x8C02EDBCu
#define CT_GIVE_BACK_OWN  0x2FE6u /* mov.l r14,@-r15 */
#define CT_TEXTURES       0x8C2AC120u

static const u32 loads[] = { 0x8C02D53Au, 0x8C02E7B8u, 0x8C02F1A8u, 0x8C02F260u };

static const pdc_cri_t cri =
{
	0x8C15E040u, 0x8C150E30u, 0x8C1669F8u, 0x8C150EECu,
	loads, sizeof(loads) / sizeof(loads[0]), 0, 0
};

static const pdc_patch_write_t fast_off[] =
{
	{0x8C15E040u, PDC_CRI_REQUEST_OWN, 16}, {0x8C150E30u, PDC_CRI_BEGUN_OWN, 16},
	{CT_GIVE_BACK, CT_GIVE_BACK_OWN, 16}
};

static const pdc_patch_write_t fast_on[] =
{
	{0x8C15E040u, PDC_PATCH_TRAP, 16}, {0x8C150E30u, PDC_PATCH_TRAP, 16},
	{CT_GIVE_BACK, PDC_PATCH_TRAP, 16}
};

static const pdc_patch_write_t *fast_io(unsigned value, size_t *count)
{
	*count = sizeof(fast_on) / sizeof(fast_on[0]);
	return value > 1 ? NULL : value ? fast_on : fast_off;
}

static int give_back(u32 pc, struct Sh4Context *cpu)
{
	const u8 *p;

	if (((pc ^ CT_GIVE_BACK) & 0x1FFFFFFFu) != 0)
		return 0;
	p = pdc_cri_ram(CT_TEXTURES, 4);
	p = p ? pdc_cri_ram(pdc_cri_rd32(p) + cpu->r[4] * 8, 4) : NULL;
	if (pdc_patch_fast_io() && p && pdc_cri_rd32(p) == 0)
	{
		cpu->r[0] = 0;
		cpu->pc   = cpu->pr;
		return 1;
	}
	/* the game's own: mov.l r14,@-r15 */
	cpu->r[15] -= 4;
	WriteMem32_nommu(cpu->r[15], cpu->r[14]);
	cpu->pc = pc + 2;
	return 1;
}

static int trap(unsigned fps, u32 pc, struct Sh4Context *cpu)
{
	(void)fps;
	return ct_strips_trap(pc, cpu) || pdc_cri_trap(&cri, pc, cpu) || give_back(pc, cpu);
}

/* (the traps keep nothing: nothing to put back before a state is saved,
 * nothing to drop after one is loaded) */
static void settle(void)
{
}

static void loaded(unsigned fps)
{
	(void)fps;
}

/* The game's program is in memory: words of it next to the places the
 * table writes, and the empty callback */
static int ready(void)
{
	static const struct { u32 address, word; } own[] =
	{
		{ 0x8C1583F8u, 0x6232D321u },
		{ 0x8C158438u, 0x6232D311u },
		{ 0x8C156C30u, 0x0009000Bu },
		{ 0x8C1566D8u, 0x22127210u },
		{ 0x8C15E03Cu, 0x63E2E0F6u },
		{ 0x8C150E2Cu, 0x1EC20009u },
		{ 0x8C02EDC0u, 0x2FB62FC6u },
		{ 0x8C081204u, 0xA08F8B00u }
	};
	size_t i;

	for (i = 0; i < sizeof(own) / sizeof(own[0]); i++)
	{
		const u8 *b = pdc_patch_ram(own[i].address);

		if (((u32)b[0] | (u32)b[1] << 8 | (u32)b[2] << 16 | (u32)b[3] << 24) != own[i].word)
			return 0;
	}
	return 1;
}

const pdc_patch_title_t pdc_patch_title_ct =
{
	"MK-51035", "V1.004", NULL,
	fps_unlock, cpu_percent, idle_loops, "patch_ct_code_opt", NULL, NULL, trap,
	settle, loaded, ready, NULL, NULL, NULL, NULL, NULL, NULL, NULL, code, NULL,
	"patch_ct_fast_io", fast_io
};
