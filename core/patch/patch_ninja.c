#include <string.h>

#include "patch_manager.h"
#include "patch_ninja.h"
#include "hw/sh4/sh4_mem.h"

/* Ninja's chunk models: its routines done here for the titles that have
 * them (patch_ninja.h; docs/patch-jgr.md, "The models' geometry", and
 * docs/patch-chu.md).
 *
 * - The vertices (four kinds): (x, y, z) by XMTRX, x and y over z by the
 *   view's scale and about its middle, 1/z, and a fourth word: the
 *   vertex's own, or the light on it (its direction taken into the model
 *   by XMTRX's columns, by FIPR, dotted with the normal, no less than the
 *   ambient), or 1. 16 bytes out each, to main memory or the store queues;
 *   r0 the vertices behind the eye.
 * - The strips: for each vertex an index into that table and u and v as
 *   halfwords, a vertex of 32 bytes to the store queues (x, y, 1/z, u, v,
 *   the intensity and the intensity less one).
 * - The strips near the eye, for a chunk with a vertex behind it: each
 *   triangle wholly in front (1/z in (0, 1]) goes out as the strips do,
 *   the strip cut where one is not, and one with a vertex in front cut
 *   through the near plane (z = 1) by the routine at the literal's
 *   address: its three vertices taken back into view, the polygon clipped
 *   (three or four vertices), projected again and sent as a strip of its
 *   own, with its colours interpolated, packed or not as the library is
 *   set. */

static u32 nj_lit(const pdc_ninja_mem_t *m, u32 a)
{
	return nj_r32(m, a);
}

/* ---- the vertices ---- */

/* PDC_NINJA_CNK_V and PDC_NINJA_CNK_VN: r4 their parameters. lit: the
 * second */
static int nj_cnk_v(Sh4Context *c, const pdc_ninja_mem_t *m, int lit)
{
	float *const fr = &c->xffr[16];
	const float *const xf = c->xffr;
	const int rz = c->fpscr.RM == 1;
	u32 r0 = 0, r1, r2, r3, r4 = c->r[4], r5, r6 = 0, r7, sp = c->r[15];
	const u32 p = r4 + 20;
	u32 n, step = lit ? 24u : 16u;
	int t;

	if (!nj_main(r4, 52) || (lit && !nj_main(sp - 16, 16)))
		return 0;
	n  = nj_r32(m, p);
	r3 = nj_r32(m, p + 4);
	r2 = nj_r32(m, p + 12);
	if (!n || n > NJ_GEO_MAX || !nj_main(r3, n * step) || !nj_out(m, r2, n * 16u))
		return 0;
	if (lit)
	{
		/* (its pushes; the light taken into the model: XMTRX's columns,
		 * by the pairs XD0 to XD10) */
		nj_wf(m, sp - 4, fr[15]);
		nj_wf(m, sp - 8, fr[14]);
		nj_wf(m, sp - 12, fr[13]);
		nj_wf(m, sp - 16, fr[12]);
		fr[12] = nj_rf(m, r4);
		fr[13] = nj_rf(m, r4 + 4);
		fr[14] = nj_rf(m, r4 + 8);
		r4 += 12;
		fr[15] = 0.0f;
		fr[0] = xf[0]; fr[1] = xf[1]; fr[2] = xf[2]; fr[3] = xf[3];
		fr[3] = nj_fipr(&fr[0], &fr[12]);
		fr[4] = xf[4]; fr[5] = xf[5]; fr[6] = xf[6]; fr[7] = xf[7];
		fr[7] = nj_fipr(&fr[4], &fr[12]);
		fr[8] = xf[8]; fr[9] = xf[9]; fr[10] = xf[10]; fr[11] = xf[11];
		fr[11] = nj_fipr(&fr[8], &fr[12]);
		fr[12] = fr[3];
		fr[13] = fr[7];
		fr[14] = fr[11];
		fr[0]  = nj_rf(m, r4);
		fr[15] = nj_rf(m, r4 + 4);
		r4 += 8;
		fr[12] = nj_nan(fr[12] * fr[0]);
		fr[13] = nj_nan(fr[13] * fr[0]);
		fr[14] = nj_nan(fr[14] * fr[0]);
	}
	else
		r4 += 20;
	r1 = nj_r32(m, r4);
	r3 = nj_r32(m, r4 + 4);
	r7 = nj_r32(m, r4 + 8);
	r2 = nj_r32(m, r4 + 12);
	r5 = r3 + (lit ? 24u : 16u);
	fr[8]  = nj_rf(m, r4 + 16);
	fr[9]  = nj_rf(m, r4 + 20);
	fr[10] = nj_rf(m, r4 + 24);
	fr[11] = nj_rf(m, r4 + 28);
	r4 += 32;
	do
	{
		fr[4] = nj_rf(m, r3);
		fr[5] = nj_rf(m, r3 + 4);
		fr[6] = nj_rf(m, r3 + 8);
		r3 += 12;
		fr[7] = 1.0f;
		nj_ftrv(xf, &fr[4]);
		if (lit)
		{
			fr[0] = nj_rf(m, r3);
			fr[1] = nj_rf(m, r3 + 4);
			fr[2] = nj_rf(m, r3 + 8);
			r3 += 12;
			fr[3] = 1.0f;
			fr[3] = nj_fipr(&fr[0], &fr[12]);
			r5 += 24;
		}
		else
			r5 += 16;
		fr[0] = nj_nan(1.0f / fr[6]);
		fr[1] = 1.0f;
		r2 += 16;
		if (lit)
		{
			if (!(fr[3] > fr[15]))
				fr[3] = fr[15];
			t = fr[6] > fr[1];
			fr[1] = fr[3];
		}
		else
		{
			t = fr[6] > fr[1];
			fr[1] = nj_rf(m, r3);
			r3 += 4;
		}
		if (!t)
			r6++;
		fr[2] = fr[10];
		fr[4] = nj_nan(fr[4] * fr[8]);
		fr[3] = fr[11];
		fr[5] = nj_nan(fr[5] * fr[9]);
		fr[2] = nj_fmac(fr[0], fr[4], fr[2], rz);
		r0++;
		fr[3] = nj_fmac(fr[0], fr[5], fr[3], rz);
		r2 = nj_wd(m, r2, fr[0], fr[1]);
		r2 = nj_wd(m, r2, fr[2], fr[3]);
		if (!(r0 & 1))
		{
			r7 += 32;     /* (ocbi @r7) */
			nj_pref(m, r2);
		}
		r2 += 16;
	} while (--r1);
	if (r0 & 1)
		nj_pref(m, r2);
	if (lit)
	{
		fr[12] = nj_rf(m, sp - 16);
		fr[13] = nj_rf(m, sp - 12);
		fr[14] = nj_rf(m, sp - 8);
		fr[15] = nj_rf(m, sp - 4);
	}
	c->r[0] = r6;
	c->r[1] = 0;
	c->r[2] = r2;
	c->r[3] = r3;
	c->r[4] = r4;
	c->r[5] = r5;
	c->r[6] = r6;
	c->r[7] = r7;
	c->sr.T = (r0 & 1) == 0;
	return 1;
}

/* PDC_NINJA_CNK_VC: r4 its parameters; 12 bytes in, x and y by the scale
 * (fmul) over z and about the middle (fadd), 1/z and 1 out */
static int nj_cnk_vc(Sh4Context *c, const pdc_ninja_mem_t *m)
{
	float *const fr = &c->xffr[16];
	const float *const xf = c->xffr;
	u32 r0 = 0, r1, r2, r3, r4 = c->r[4], r5, r6 = 0, r7;

	if (!nj_main(r4, 52))
		return 0;
	r4 += 20;
	r1 = nj_r32(m, r4);
	r3 = nj_r32(m, r4 + 4);
	r7 = nj_r32(m, r4 + 8);
	r2 = nj_r32(m, r4 + 12);
	if (!r1 || r1 > NJ_GEO_MAX || !nj_main(r3, r1 * 12u) || !nj_out(m, r2, r1 * 16u))
		return 0;
	r5 = r3 + 12;
	fr[0] = nj_rf(m, r4 + 16);
	fr[1] = nj_rf(m, r4 + 20);
	fr[2] = nj_rf(m, r4 + 24);
	fr[3] = nj_rf(m, r4 + 28);
	r4 += 32;
	fr[11] = 1.0f;
	fr[9]  = 1.0f;
	do
	{
		fr[4] = nj_rf(m, r3);
		fr[5] = nj_rf(m, r3 + 4);
		fr[6] = nj_rf(m, r3 + 8);
		r3 += 12;
		fr[7] = 1.0f;
		nj_ftrv(xf, &fr[4]);
		fr[8] = 1.0f;
		r5 += 12;
		fr[8] = nj_nan(fr[8] / fr[6]);
		r2 += 16;
		r2 -= 4;
		nj_wf(m, r2, fr[9]);
		if (!(fr[6] > fr[11]))
			r6++;
		fr[5] = nj_nan(fr[5] * fr[1]);
		fr[4] = nj_nan(fr[4] * fr[0]);
		fr[5] = nj_nan(fr[5] * fr[8]);
		r2 -= 4;
		nj_wf(m, r2, fr[8]);
		fr[4] = nj_nan(fr[4] * fr[8]);
		fr[5] = nj_nan(fr[5] + fr[3]);
		r0++;
		r2 -= 4;
		nj_wf(m, r2, fr[5]);
		fr[4] = nj_nan(fr[4] + fr[2]);
		r2 -= 4;
		nj_wf(m, r2, fr[4]);
		if (!(r0 & 1))
		{
			r7 += 32;     /* (ocbi @r7) */
			nj_pref(m, r2);
		}
		r2 += 16;
	} while (--r1);
	if (r0 & 1)
		nj_pref(m, r2);
	c->r[0] = r6;
	c->r[1] = 0;
	c->r[2] = r2;
	c->r[3] = r3;
	c->r[4] = r4;
	c->r[5] = r5;
	c->r[6] = r6;
	c->r[7] = r7;
	c->sr.T = (r0 & 1) == 0;
	return 1;
}

/* PDC_NINJA_CNK_VW: r4 its parameters; 28 bytes in (x, y, z, a normal
 * not looked at, a word), x and y by FMAC, 1/z and the word out */
static int nj_cnk_vw(Sh4Context *c, const pdc_ninja_mem_t *m)
{
	float *const fr = &c->xffr[16];
	const float *const xf = c->xffr;
	const int rz = c->fpscr.RM == 1;
	u32 r0 = 0, r1, r2, r3, r4 = c->r[4], r5, r6 = 0, r7;

	if (!nj_main(r4, 52))
		return 0;
	r4 += 20;
	r1 = nj_r32(m, r4);
	r3 = nj_r32(m, r4 + 4);
	r7 = nj_r32(m, r4 + 8);
	r2 = nj_r32(m, r4 + 12);
	if (!r1 || r1 > NJ_GEO_MAX || !nj_main(r3, r1 * 28u) || !nj_out(m, r2, r1 * 16u))
		return 0;
	r5 = r3 + 16;
	fr[8]  = nj_rf(m, r4 + 16);
	fr[9]  = nj_rf(m, r4 + 20);
	fr[10] = nj_rf(m, r4 + 24);
	fr[11] = nj_rf(m, r4 + 28);
	r4 += 32;
	do
	{
		fr[4] = nj_rf(m, r3);
		fr[5] = nj_rf(m, r3 + 4);
		r5 += 28;
		fr[6] = nj_rf(m, r3 + 8);
		r3 += 12;
		fr[7] = 1.0f;
		nj_ftrv(xf, &fr[4]);
		fr[0] = 1.0f;
		r3 += 12;
		fr[0] = nj_nan(fr[0] / fr[6]);
		fr[2] = 1.0f;
		r2 += 16;
		fr[1] = nj_rf(m, r3);
		r3 += 4;
		if (!(fr[6] > fr[2]))
			r6++;
		fr[2] = fr[10];
		fr[4] = nj_nan(fr[4] * fr[8]);
		fr[3] = fr[11];
		fr[5] = nj_nan(fr[5] * fr[9]);
		fr[2] = nj_fmac(fr[0], fr[4], fr[2], rz);
		r0++;
		fr[3] = nj_fmac(fr[0], fr[5], fr[3], rz);
		r2 = nj_wd(m, r2, fr[0], fr[1]);
		r2 = nj_wd(m, r2, fr[2], fr[3]);
		if (!(r0 & 1))
		{
			r7 += 32;     /* (ocbi @r7) */
			nj_pref(m, r2);
		}
		r2 += 16;
	} while (--r1);
	if (r0 & 1)
		nj_pref(m, r2);
	c->r[0] = r6;
	c->r[1] = 0;
	c->r[2] = r2;
	c->r[3] = r3;
	c->r[4] = r4;
	c->r[5] = r5;
	c->r[6] = r6;
	c->r[7] = r7;
	c->sr.T = (r0 & 1) == 0;
	return 1;
}

/* ---- the strips ---- */

/* The stream of strips at p (count of them), each of three vertices or
 * more (an index, u and v; and extra bytes after each past the second),
 * within main memory: the vertices it has, 0 for a stream not taken */
static u32 nj_stream(const pdc_ninja_mem_t *m, u32 p, u32 count, u32 extra, u32 *tris)
{
	u32 n = 0, k, s;

	*tris = 0;
	for (s = count; s; s--)
	{
		if (!nj_main(p, 14))
			return 0;
		k = NJ_SX16(nj_r16(m, p));
		if ((s32)k < 0)
			k = 0u - k;
		if (k < 3)
			return 0;
		n += k;
		*tris += k - 2;
		if (n > NJ_GEO_MAX || !nj_main(p, 2 + 12 + (k - 2) * (6u + extra)))
			return 0;
		p += 2 + 12 + (k - 2) * (6u + extra);
	}
	return n;
}

/* PDC_NINJA_CNK_STRIP: r4 the strips, r5 the table, r6 the count of
 * strips (and in bits 14 and 15 the halfwords after each vertex past a
 * strip's second), r7 the store queue, fr4 the scale of u and v */
static int nj_cnk_strip(Sh4Context *c, const pdc_ninja_mem_t *m, u32 e)
{
	float *const fr = &c->xffr[16];
	u32 r0 = 0, r1 = 0, r2, r3, r4 = c->r[4], r6 = c->r[6], r7 = c->r[7], r8, r9, r10;
	const u32 r5 = c->r[5], sp = c->r[15];
	const u32 count_v = nj_lit(m, e + 0x10C), count_i = nj_lit(m, e + 0x110);
	u32 fpul = c->fpul, n, tris;

	r3 = r6 & nj_lit(m, e + 0x100);
	r6 = ((r6 >> 14) & 3u) << 1;
	if (!r3 || r3 > NJ_GEO_MAX || !nj_main(sp - 12, 12) || !nj_main(r5 - 0x80000u, 0x100000u + 16u)
			|| !nj_main(count_v, 4) || !nj_main(count_i, 4))
		return 0;
	/* (the stream, its strips of three vertices or more, all within main
	 * memory; and the vertices it sends within the store queues) */
	n = nj_stream(m, r4, r3, r6, &tris);
	if (!n || !nj_sq(m, r7, n * 32u))
		return 0;
	/* (its pushes) */
	nj_w32(m, sp - 4, c->r[10]);
	nj_w32(m, sp - 8, c->r[9]);
	nj_w32(m, sp - 12, c->r[8]);
	fr[5]  = nj_rf(m, e + 0x104);
	fr[10] = nj_rf(m, e + 0x108);
	fr[11] = 1.0f;
	do
	{
		r2 = NJ_SX16(nj_r16(m, r4));
		r8 = (NJ_SX16(nj_r16(m, r4 + 2)) << 4) + r5;
		fpul = NJ_SX16(nj_r16(m, r4 + 4));
		fr[6] = nj_nan((float)(s32)fpul * fr[4]);
		if ((s32)r2 < 0)
			r2 = 0u - r2;
		fpul = NJ_SX16(nj_r16(m, r4 + 6));
		r4 += 8;
		r0 += r2;
		fr[1] = nj_rf(m, r8);
		fr[7] = (float)(s32)fpul;
		fr[2] = nj_rf(m, r8 + 4);
		fr[7] = nj_nan(fr[7] * fr[4]);
		r1 += r2;
		fr[3] = nj_rf(m, r8 + 8);
		r2 -= 2;
		fr[8] = nj_rf(m, r8 + 12);
		r8 = (NJ_SX16(nj_r16(m, r4)) << 4) + r5;
		fr[0] = fr[5];
		fr[9] = fr[8];
		fr[9] = nj_nan(fr[9] - fr[11]);
		r7 += 32;
		r7 = nj_wd(m, r7, fr[8], fr[9]);
		r9 = NJ_SX16(nj_r16(m, r4 + 2));
		r7 = nj_wd(m, r7, fr[6], fr[7]);
		fpul = r9;
		r7 = nj_wd(m, r7, fr[2], fr[3]);
		fr[6] = (float)(s32)fpul;
		r7 = nj_wd(m, r7, fr[0], fr[1]);
		fr[6] = nj_nan(fr[6] * fr[4]);
		nj_pref(m, r7);
		r7 += 32;
		r9 = NJ_SX16(nj_r16(m, r4 + 4));
		r4 += 6;
		fr[1] = nj_rf(m, r8);
		fpul = r9;
		fr[2] = nj_rf(m, r8 + 4);
		fr[7] = (float)(s32)fpul;
		fr[3] = nj_rf(m, r8 + 8);
		fr[7] = nj_nan(fr[7] * fr[4]);
		fr[8] = nj_rf(m, r8 + 12);
		r8 += 16;
		fr[9] = fr[8];
		do
		{
			r8  = (NJ_SX16(nj_r16(m, r4)) << 4) + r5;
			r9  = NJ_SX16(nj_r16(m, r4 + 2));
			r10 = NJ_SX16(nj_r16(m, r4 + 4));
			r4 += 6;
			fr[9] = nj_nan(fr[9] - fr[11]);
			r7 += 32;
			r7 = nj_wd(m, r7, fr[8], fr[9]);
			fpul = r9;
			r7 = nj_wd(m, r7, fr[6], fr[7]);
			fr[6] = (float)(s32)fpul;
			r7 = nj_wd(m, r7, fr[2], fr[3]);
			fr[6] = nj_nan(fr[6] * fr[4]);
			r7 = nj_wd(m, r7, fr[0], fr[1]);
			fpul = r10;
			fr[7] = (float)(s32)fpul;
			nj_pref(m, r7);
			r4 += r6;
			fr[1] = nj_rf(m, r8);
			r7 += 32;
			fr[2] = nj_rf(m, r8 + 4);
			fr[7] = nj_nan(fr[7] * fr[4]);
			fr[3] = nj_rf(m, r8 + 8);
			fr[8] = nj_rf(m, r8 + 12);
			r8 += 16;
			fr[9] = fr[8];
		} while (--r2);
		r7 += 32;
		fr[0] = fr[10];
		fr[9] = nj_nan(fr[9] - fr[11]);
		r7 = nj_wd(m, r7, fr[8], fr[9]);
		r7 = nj_wd(m, r7, fr[6], fr[7]);
		r7 = nj_wd(m, r7, fr[2], fr[3]);
		r7 = nj_wd(m, r7, fr[0], fr[1]);
		nj_pref(m, r7);
		r7 += 32;
	} while (--r3);
	r2 = count_v;
	r3 = count_i;
	r4 = nj_r32(m, r2) + r0;
	c->r[5] = nj_r32(m, r3) + r1;
	nj_w32(m, r2, r4);
	nj_w32(m, r3, c->r[5]);
	c->r[0] = r7;
	c->r[1] = r1;
	c->r[2] = r2;
	c->r[3] = r3;
	c->r[4] = r4;
	c->r[6] = r6;
	c->r[7] = r7;
	c->fpul = fpul;
	c->sr.T = 1;
	return 1;
}

/* ---- the strips near the eye ---- */

/* Bytes below sp the strips near the eye write: their pushes (48), what
 * they keep around a cut (36), and the cut's pushes and frame (44 and
 * 264) */
#define NJ_NEAR_STACK (48u + 36u + 44u + 264u)

/* fmov DRn,@-r7 and fmov FRn,@-r7, as the routines step down */
static void nj_down(const pdc_ninja_mem_t *m, nj_cpu_t *x, unsigned reg, u32 v)
{
	x->r[reg] -= 4;
	nj_w32(m, x->r[reg], v);
}

/* A table vertex (16 bytes: x, y, 1/z, the intensity) at v sent as the
 * strips near the eye send one: its x and y loaded into rx and ry (ry's
 * pair has the vertex's 1/z already), the pair ru its u and v, the header
 * pcw; r0 and fr0 and fr1 as the code leaves them */
static void nj_near_vertex(const pdc_ninja_mem_t *m, nj_cpu_t *x, u32 v, unsigned rx, unsigned ry,
		unsigned ru, u32 pcw)
{
	float *const fr = x->fr;

	/* mov rV,r0; fmov @r0+,frX; fmov @r0+,frY; add #4,r0; fmov @r0+,fr0;
	 * fmov fr0,fr1; fsub fr2,fr1; and with pairs moved DR0, DRu, DRy,
	 * frX and the header down from r7, and sent */
	fr[rx] = nj_rf(m, v);
	fr[ry] = nj_rf(m, v + 4);
	x->r[0] = v + 16;
	fr[0] = nj_rf(m, v + 12);
	fr[1] = fr[0];
	fr[1] = nj_nan(fr[1] - fr[2]);
	nj_down(m, x, 7, nj_u(fr[1]));
	nj_down(m, x, 7, nj_u(fr[0]));
	nj_down(m, x, 7, nj_u(fr[ru + 1]));
	nj_down(m, x, 7, nj_u(fr[ru]));
	nj_down(m, x, 7, nj_u(fr[ry + 1]));
	nj_down(m, x, 7, nj_u(fr[ry]));
	nj_down(m, x, 7, nj_u(fr[rx]));
	nj_down(m, x, 7, pcw);
	nj_pref(m, x->r[7]);
}

/* The cut of a triangle through the near plane (the routine at C, as the
 * strips near the eye call it): r4, r5, r6 the triangle's three vertices
 * in the table (fr4 and fr5, fr6 and fr7, fr8 and fr9 their u and v), r7
 * the store queue; r0 where the next goes. Its pushes and its frame
 * below sp; pr is the caller's. */
static void nj_clip(const pdc_ninja_mem_t *m, nj_cpu_t *x, u32 C, int rz)
{
	u32 *const r = x->r;
	float *const fr = x->fr;
	u32 sp;
	int k;

	/* (its pushes and its frame) */
	nj_down(m, x, 15, r[14]);
	nj_down(m, x, 15, r[13]);
	nj_down(m, x, 15, r[12]);
	nj_down(m, x, 15, r[11]);
	nj_down(m, x, 15, r[10]);
	nj_down(m, x, 15, r[9]);
	nj_down(m, x, 15, r[8]);
	nj_down(m, x, 15, nj_u(fr[15]));
	nj_down(m, x, 15, nj_u(fr[14]));
	r[0] = NJ_SX16(nj_r16(m, C + 0x162));
	nj_down(m, x, 15, nj_u(fr[13]));
	nj_down(m, x, 15, nj_u(fr[12]));
	r[15] += r[0];
	r[1] = nj_lit(m, C + 0x16C);
	r[3] = nj_lit(m, C + 0x168);
	r[2] = nj_r32(m, r[1]);
	x->t = (r[2] & r[3]) == 0;
	if (x->t)
	{
		/* the three vertices taken back into view: [+0] the intensity,
		 * [+4] v, [+8] u, [+12] 1/z, [+16] y, [+20] x on the screen,
		 * [+24] and [+28] x and y in view, [+32] z */
		static const u8 uv[3] = { 4, 6, 8 };
		u32 tri[3];

		tri[0] = r[4];
		tri[1] = r[5];
		tri[2] = r[6];
		r[14] = nj_lit(m, C + 0x170);
		r[3] = nj_lit(m, C + 0x174);
		r[2] = nj_lit(m, C + 0x178);
		fr[10] = nj_rf(m, r[14]);
		fr[14] = nj_rf(m, r[14] + 12);
		fr[3] = nj_rf(m, r[3]);
		fr[12] = nj_rf(m, r[14] + 16);
		fr[2] = nj_rf(m, r[2]);
		fr[15] = fr[10];
		fr[15] = nj_nan(fr[15] * fr[3]);
		fr[13] = fr[10];
		fr[13] = nj_nan(fr[13] * fr[2]);
		fr[3] = nj_rf(m, r[4] + 8);
		fr[2] = 1.0f;
		fr[2] = nj_nan(fr[2] / fr[3]);
		fr[11] = 1.0f;
		fr[10] = 1.0f;
		fr[10] = nj_nan(fr[10] / fr[15]);
		fr[11] = nj_nan(fr[11] / fr[13]);
		r[13] = NJ_SX16(nj_r16(m, C + 0x164)) + r[15];
		r[14] = r[13];
		for (k = 0; k < 3; k++)
		{
			const u32 v = tri[k];
			const u32 o = r[13] + 36u * (u32)k;

			if (k == 0)
				nj_wf(m, o + 32, fr[2]);
			else
			{
				if (k == 1)
				{
					fr[2] = 1.0f;
					fr[3] = nj_rf(m, v + 8);
					fr[2] = nj_nan(fr[2] / fr[3]);
				}
				else
				{
					fr[3] = nj_rf(m, v + 8);
					r[4] = r[14];
					fr[2] = nj_nan(fr[2] / fr[3]);
					r[4] += 72;
				}
				nj_wf(m, o + 32, fr[2]);
			}
			fr[3] = nj_rf(m, v + 12);
			nj_wf(m, o, fr[3]);
			nj_wf(m, o + 8, fr[uv[k]]);
			nj_wf(m, o + 4, fr[uv[k] + 1]);
			fr[3] = nj_rf(m, v);
			nj_wf(m, o + 20, fr[3]);
			fr[3] = nj_rf(m, v + 4);
			nj_wf(m, o + 16, fr[3]);
			fr[3] = nj_rf(m, v + 8);
			if (k == 2)
			{
				r[8] = r[15];
				r[9] = nj_lit(m, C + 0x17C);
			}
			nj_wf(m, o + 12, fr[3]);
			fr[3] = nj_rf(m, v);
			if (k == 2)
				r[8] += 12;
			fr[2] = nj_rf(m, o + 32);
			fr[3] = nj_nan(fr[3] - fr[14]);
			fr[3] = nj_nan(fr[3] * fr[2]);
			fr[3] = nj_nan(fr[3] * fr[10]);
			nj_wf(m, o + 24, fr[3]);
			fr[3] = nj_rf(m, v + 4);
			fr[2] = nj_rf(m, o + 32);
			if (k == 0)
			{
				r[4] = r[14];
				r[4] += 36;
			}
			fr[3] = nj_nan(fr[3] - fr[12]);
			if (k == 2)
			{
				r[6] = 0;
				r[14] = 0;
				r[5] = 0;
			}
			fr[3] = nj_nan(fr[3] * fr[2]);
			if (k == 1)
				fr[2] = 1.0f;
			fr[3] = nj_nan(fr[3] * fr[11]);
			nj_wf(m, o + 28, fr[3]);
			r[0] = 28;
		}
		r[4] = 2;
		r[10] = 3;
		/* the polygon clipped at z = 1, edge by edge (r4 the edge's first
		 * vertex, r5 its second): the outcome's vertices at r8, 36 bytes
		 * each, r14 of them */
		for (;;)
		{
			x->t = (s32)r[5] >= (s32)r[10];
			if (x->t)
				break;
			r[12] = r[4] * 36u + r[13];
			r[3] = r[5];
			fr[3] = 1.0f;
			r[0] = 32;
			fr[2] = nj_rf(m, r[12] + 32);
			r[11] = r[5] * 36u + r[13];
			x->t = fr[2] > fr[3];
			r[1] = r[11] + 32;
			fr[2] = nj_rf(m, r[1]);
			r[0] = (u32)x->t ^ 1u;
			x->t = fr[2] > fr[3];
			r[2] = 0u - ((u32)x->t - 1u);
			r[0] ^= r[2];
			x->t = r[0] == 0;
			if (!x->t)
			{
				/* the edge crosses the plane: the point on it, t from the
				 * first */
				r[0] = 32;
				fr[2] = 1.0f;
				fr[4] = nj_rf(m, r[12] + 32);
				r[3] = r[14];
				fr[1] = nj_rf(m, r[11] + 32);
				r[0] = 24;
				fr[3] = fr[4];
				r[6] = r[14];
				fr[3] = nj_f(nj_u(fr[3]) ^ 0x80000000u);
				fr[3] = nj_nan(fr[3] + fr[2]);
				fr[1] = nj_nan(fr[1] - fr[4]);
				fr[5] = nj_rf(m, r[12] + 24);
				fr[4] = fr[3];
				fr[4] = nj_nan(fr[4] / fr[1]);
				fr[3] = nj_rf(m, r[11] + 24);
				fr[1] = fr[5];
				r[0] = 28;
				fr[3] = nj_nan(fr[3] - fr[5]);
				fr[6] = nj_rf(m, r[12] + 28);
				fr[5] = fr[14];
				fr[0] = fr[4];
				fr[1] = nj_fmac(fr[0], fr[3], fr[1], rz);
				fr[3] = nj_rf(m, r[11] + 28);
				fr[0] = fr[15];
				fr[3] = nj_nan(fr[3] - fr[6]);
				fr[5] = nj_fmac(fr[0], fr[1], fr[5], rz);
				fr[1] = fr[6];
				fr[0] = fr[4];
				fr[6] = fr[12];
				fr[1] = nj_fmac(fr[0], fr[3], fr[1], rz);
				fr[0] = fr[13];
				fr[6] = nj_fmac(fr[0], fr[1], fr[6], rz);
				fr[0] = fr[4];
				r[6] = r[6] * 36u + r[8] + 24;
				r[3] = r[4];
				r[0] = 8;
				nj_down(m, x, 6, nj_u(fr[5]));
				nj_down(m, x, 6, nj_u(fr[6]));
				nj_down(m, x, 6, nj_u(fr[2]));
				fr[5] = nj_rf(m, r[12] + 8);
				fr[3] = nj_rf(m, r[11] + 8);
				r[0] = 4;
				fr[2] = fr[5];
				fr[3] = nj_nan(fr[3] - fr[5]);
				fr[2] = nj_fmac(fr[0], fr[3], fr[2], rz);
				nj_down(m, x, 6, nj_u(fr[2]));
				fr[3] = nj_rf(m, r[11] + 4);
				fr[5] = nj_rf(m, r[12] + 4);
				r[12] = r[4] * 36u;
				fr[3] = nj_nan(fr[3] - fr[5]);
				fr[2] = fr[5];
				fr[2] = nj_fmac(fr[0], fr[3], fr[2], rz);
				nj_down(m, x, 6, nj_u(fr[2]));
				r[0] = nj_r32(m, r[9]);
				x->t = r[0] == 35;
				r[12] += r[13];
				if (!x->t)
				{
					/* the intensity */
					r[3] = r[5] * 36u;
					r[2] = r[5];
					fr[0] = fr[4];
					nj_w32(m, r[15] + 4, r[12]);
					r[3] += r[13];
					fr[5] = nj_rf(m, r[12]);
					fr[3] = nj_rf(m, r[3]);
					fr[2] = fr[5];
					fr[3] = nj_nan(fr[3] - fr[5]);
					fr[2] = nj_fmac(fr[0], fr[3], fr[2], rz);
					nj_down(m, x, 6, nj_u(fr[2]));
				}
				else
				{
					/* a packed colour: each byte as a float, interpolated,
					 * and packed again */
					static const u8 at[3] = { 5, 6, 7 };
					const float big = nj_rf(m, C + 0x33C);
					int b;

					r[4] = nj_r32(m, r[12]);
					for (b = 0; b < 3; b++)
					{
						fr[2] = 0.0f;
						r[2] = (r[4] >> (24 - 8 * b)) & 0xFFu;
						x->fpul = r[2];
						fr[3] = (float)(s32)x->fpul;
						x->t = fr[2] > fr[3];
						fr[at[b]] = fr[3];
						if (x->t)
						{
							r[0] = C + 0x33C;
							fr[3] = big;
							fr[at[b]] = nj_nan(fr[at[b]] + fr[3]);
						}
					}
					r[4] &= 0xFFu;
					fr[2] = 0.0f;
					x->fpul = r[4];
					fr[3] = (float)(s32)x->fpul;
					x->t = fr[2] > fr[3];
					fr[8] = fr[3];
					fr[9] = fr[8];
					if (x->t)
					{
						r[0] = C + 0x33C;
						fr[3] = big;
						fr[9] = nj_nan(fr[9] + fr[3]);
					}
					r[3] = r[5];
					r[4] = r[5] * 36u;
					fr[2] = 0.0f;
					r[4] += r[13];
					r[4] = nj_r32(m, r[4]);
					{
						static const u8 at2[3] = { 8, 10, 11 };

						for (b = 0; b < 3; b++)
						{
							r[2] = (r[4] >> (24 - 8 * b)) & 0xFFu;
							if (b)
								fr[2] = 0.0f;
							x->fpul = r[2];
							fr[3] = (float)(s32)x->fpul;
							x->t = fr[2] > fr[3];
							fr[at2[b]] = fr[3];
							if (x->t)
							{
								r[0] = C + 0x33C;
								fr[3] = big;
								fr[at2[b]] = nj_nan(fr[at2[b]] + fr[3]);
							}
						}
					}
					r[4] &= 0xFFu;
					fr[3] = 0.0f;
					x->fpul = r[4];
					fr[2] = (float)(s32)x->fpul;
					x->t = fr[3] > fr[2];
					nj_wf(m, r[15], fr[2]);
					if (x->t)
					{
						r[0] = C + 0x33C;
						fr[3] = nj_rf(m, r[15]);
						fr[2] = big;
						fr[3] = nj_nan(fr[3] + fr[2]);
					}
					else
						fr[3] = nj_rf(m, r[15]);
					fr[8] = nj_nan(fr[8] - fr[5]);
					fr[2] = fr[5];
					fr[0] = fr[4];
					r[0] = 8;
					nj_wf(m, r[15] + 8, fr[3]);
					fr[3] = nj_nan(fr[3] - fr[9]);
					r[3] = nj_lit(m, C + 0x510);
					fr[10] = nj_nan(fr[10] - fr[6]);
					fr[2] = nj_fmac(fr[0], fr[8], fr[2], rz);
					fr[1] = fr[6];
					x->fpul = r[3];
					fr[11] = nj_nan(fr[11] - fr[7]);
					fr[5] = fr[7];
					fr[1] = nj_fmac(fr[0], fr[10], fr[1], rz);
					fr[8] = fr[2];
					fr[2] = fr[9];
					fr[2] = nj_fmac(fr[0], fr[3], fr[2], rz);
					fr[3] = fr[8];
					fr[6] = fr[1];
					fr[4] = fr[2];
					fr[2] = nj_f(x->fpul);
					x->t = fr[2] > fr[3];
					fr[5] = nj_fmac(fr[0], fr[11], fr[5], rz);
					if (!x->t)
					{
						fr[2] = nj_nan(fr[2] + fr[2]);
						fr[3] = nj_nan(fr[3] - fr[2]);
					}
					x->fpul = nj_ftrc(fr[3]);
					r[2] = nj_lit(m, C + 0x510);
					r[4] = x->fpul;
					x->fpul = r[2];
					r[4] <<= 16;
					fr[3] = nj_f(x->fpul);
					x->t = fr[3] > fr[6];
					r[4] <<= 8;
					if (!x->t)
					{
						fr[3] = nj_nan(fr[3] + fr[3]);
						fr[6] = nj_nan(fr[6] - fr[3]);
					}
					x->fpul = nj_ftrc(fr[6]);
					r[2] = nj_lit(m, C + 0x510);
					r[3] = x->fpul;
					x->fpul = r[2];
					r[3] <<= 16;
					fr[3] = nj_f(x->fpul);
					x->t = fr[3] > fr[5];
					r[4] |= r[3];
					if (!x->t)
					{
						fr[3] = nj_nan(fr[3] + fr[3]);
						fr[5] = nj_nan(fr[5] - fr[3]);
					}
					x->fpul = nj_ftrc(fr[5]);
					r[2] = nj_lit(m, C + 0x510);
					r[3] = x->fpul;
					x->fpul = r[2];
					r[3] <<= 8;
					fr[3] = nj_f(x->fpul);
					x->t = fr[3] > fr[4];
					r[4] |= r[3];
					if (!x->t)
					{
						fr[3] = nj_nan(fr[3] + fr[3]);
						fr[4] = nj_nan(fr[4] - fr[3]);
					}
					x->fpul = nj_ftrc(fr[4]);
					r[3] = x->fpul;
					r[4] |= r[3];
					nj_down(m, x, 6, r[4]);
				}
				r[14]++;
			}
			/* the edge's second vertex, if it is in front */
			r[6] = r[5] * 36u;
			r[3] = r[5];
			fr[3] = 1.0f;
			r[0] = 32;
			r[6] += r[13];
			fr[2] = nj_rf(m, r[6] + 32);
			x->t = fr[2] > fr[3];
			if (x->t)
			{
				r[4] = r[14] * 36u;
				r[3] = r[14];
				r[6] += 20;
				fr[2] = nj_rf(m, r[6]);
				r[4] += r[8];
				r[4] += 24;
				r[6] -= 4;
				nj_down(m, x, 4, nj_u(fr[2]));
				fr[2] = nj_rf(m, r[6]);
				r[6] -= 4;
				r[14]++;
				nj_down(m, x, 4, nj_u(fr[2]));
				fr[2] = nj_rf(m, r[6]);
				r[6] -= 4;
				nj_down(m, x, 4, nj_u(fr[2]));
				fr[2] = nj_rf(m, r[6]);
				r[6] -= 4;
				nj_down(m, x, 4, nj_u(fr[2]));
				fr[2] = nj_rf(m, r[6]);
				r[6] -= 4;
				nj_down(m, x, 4, nj_u(fr[2]));
				fr[1] = nj_rf(m, r[6]);
				nj_down(m, x, 4, nj_u(fr[1]));
			}
			r[4] = r[5];
			r[5]++;
		}
		/* (the flat-shaded: the third vertex's colour for all) */
		r[3] = nj_lit(m, C + 0x514);
		r[2] = nj_r32(m, r[3]);
		x->t = r[2] == 0;
		if (!x->t)
		{
			r[4] = r[13] + 72;
			fr[3] = nj_rf(m, r[4]);
			r[0] = 72;
			nj_wf(m, r[8] + 72, fr[3]);
			r[0] = 108;
			fr[3] = nj_rf(m, r[4]);
			nj_wf(m, r[8] + 108, fr[3]);
		}
		/* the outcome as a strip: its first, second, fourth (if there are
		 * not three) and third */
		{
			static const u8 slot[4] = { 0, 1, 3, 2 };
			int s;

			fr[5] = 1.0f;
			fr[5] = nj_f(nj_u(fr[5]) ^ 0x80000000u);
			r[5] = nj_lit(m, C + 0x518);
			for (s = 0; s < 4; s++)
			{
				u32 w, pcw = r[5];

				if (s == 2)
				{
					r[0] = r[14];
					x->t = r[0] == 3;
					if (x->t)
						continue;
				}
				if (s == 3)
				{
					r[3] = nj_lit(m, C + 0x51C);
					pcw = r[3];
				}
				r[4] = r[8] + 36u * slot[s];
				fr[4] = nj_rf(m, r[4]);
				r[4] += 4;
				r[7] += 32;
				fr[3] = fr[4];
				fr[3] = nj_nan(fr[3] + fr[5]);
				nj_down(m, x, 7, nj_u(fr[3]));
				nj_down(m, x, 7, nj_u(fr[4]));
				for (w = 0; w < 4; w++)
				{
					fr[3] = nj_rf(m, r[4]);
					r[4] += 4;
					nj_down(m, x, 7, nj_u(fr[3]));
				}
				fr[3] = nj_rf(m, r[4]);
				nj_down(m, x, 7, nj_u(fr[3]));
				nj_down(m, x, 7, pcw);
				nj_pref(m, r[7]);
				r[7] += 32;
			}
		}
		r[4] = nj_lit(m, C + 0x520);
		r[2] = nj_r32(m, r[4]) + r[14];
		nj_w32(m, r[4], r[2]);
	}
	/* its frame and pushes undone */
	r[1] = NJ_SX16(nj_r16(m, C + 0x50C));
	r[0] = r[7];
	r[15] += r[1];
	sp = r[15];
	fr[12] = nj_rf(m, sp);
	fr[13] = nj_rf(m, sp + 4);
	fr[14] = nj_rf(m, sp + 8);
	fr[15] = nj_rf(m, sp + 12);
	r[8]  = nj_r32(m, sp + 16);
	r[9]  = nj_r32(m, sp + 20);
	r[10] = nj_r32(m, sp + 24);
	r[11] = nj_r32(m, sp + 28);
	r[12] = nj_r32(m, sp + 32);
	r[13] = nj_r32(m, sp + 36);
	r[14] = nj_r32(m, sp + 40);
	r[15] = sp + 44;
}

/* PDC_NINJA_CNK_NEAR: as the strips (r4 the strips, r5 the table, r6 the
 * count and the extra halfwords, r7 the store queue, fr4 u's and v's
 * scale), the triangles tested one by one; C the cut's address */
static int nj_cnk_near(Sh4Context *c, const pdc_ninja_mem_t *m, u32 e, u32 C)
{
	nj_cpu_t z;
	nj_cpu_t *const x = &z;
	u32 *const r = x->r;
	float *const fr = x->fr;
	const int rz = c->fpscr.RM == 1;
	const u32 sp0 = c->r[15], pr = c->pr;
	u32 n, tris, i;

	/* (what it reaches: the stream, the table, the stack, the counts and
	 * the cut's words, and the store queues for every vertex it can send:
	 * a triangle's strip closed and its cut's four) */
	if (nj_lit(m, e + 0x21C) != C || !nj_main(sp0 - NJ_NEAR_STACK, NJ_NEAR_STACK)
			|| !nj_main(c->r[5] - 0x80000u, 0x100000u + 16u)
			|| !nj_main(nj_lit(m, e + 0x214), 4) || !nj_main(nj_lit(m, e + 0x218), 4)
			|| !nj_main(nj_lit(m, C + 0x16C), 4) || !nj_main(nj_lit(m, C + 0x170), 20)
			|| !nj_main(nj_lit(m, C + 0x174), 4) || !nj_main(nj_lit(m, C + 0x178), 4)
			|| !nj_main(nj_lit(m, C + 0x17C), 4) || !nj_main(nj_lit(m, C + 0x514), 4)
			|| !nj_main(nj_lit(m, C + 0x520), 4))
		return 0;
	n = c->r[6] & nj_lit(m, e + 0x208);
	if (!n || n > NJ_GEO_MAX)
		return 0;
	n = nj_stream(m, c->r[4], n, ((c->r[6] >> 14) & 3u) << 1, &tris);
	if (!n || tris > NJ_GEO_MAX / 8u || !nj_sq(m, c->r[7], tris * 6u * 32u))
		return 0;
	for (i = 0; i < 16; i++)
	{
		r[i] = c->r[i];
		fr[i] = c->xffr[16 + i];
	}
	x->fpul = c->fpul;
	x->t = c->sr.T;
	/* its pushes */
	r[1] = nj_lit(m, e + 0x208);
	nj_down(m, x, 15, nj_u(fr[15]));
	nj_down(m, x, 15, nj_u(fr[14]));
	nj_down(m, x, 15, nj_u(fr[13]));
	nj_down(m, x, 15, nj_u(fr[12]));
	for (i = 14; i >= 8; i--)
		nj_down(m, x, 15, r[i]);
	nj_down(m, x, 15, pr);
	r[2] = r[4] + 6;
	r[3] = r[6] & r[1];
	r[6] = ((r[6] >> 14) & 3u) << 1;
	r[1] = 0;
	r[2] = 0;
	r[8] = nj_lit(m, e + 0x20C);
	r[9] = nj_lit(m, e + 0x210);
	fr[3] = fr[4];
	fr[2] = 1.0f;
	do
	{
		/* a strip: its first two vertices */
		r[10] = NJ_SX16(nj_r16(m, r[4]));
		r[11] = (NJ_SX16(nj_r16(m, r[4] + 2)) << 4) + r[5];
		x->fpul = NJ_SX16(nj_r16(m, r[4] + 4));
		r[0] = NJ_SX16(nj_r16(m, r[4] + 6));
		r[4] += 8;
		if ((s32)r[10] < 0)
			r[10] = 0u - r[10];
		r[2] += r[10];
		r[10] -= 2;
		r[14] = 0;
		fr[10] = (float)(s32)x->fpul;
		fr[10] = nj_nan(fr[10] * fr[3]);
		x->fpul = r[0];
		fr[11] = (float)(s32)x->fpul;
		fr[11] = nj_nan(fr[11] * fr[3]);
		r[0] = 8;
		fr[5] = nj_rf(m, r[11] + 8);
		r[12] = (NJ_SX16(nj_r16(m, r[4])) << 4) + r[5];
		x->fpul = NJ_SX16(nj_r16(m, r[4] + 2));
		r[0] = NJ_SX16(nj_r16(m, r[4] + 4));
		r[4] += 6;
		fr[12] = (float)(s32)x->fpul;
		fr[12] = nj_nan(fr[12] * fr[3]);
		x->fpul = r[0];
		fr[13] = (float)(s32)x->fpul;
		fr[13] = nj_nan(fr[13] * fr[3]);
		r[0] = 8;
		fr[7] = nj_rf(m, r[12] + 8);
		do
		{
			/* a triangle: its third vertex */
			r[13] = (NJ_SX16(nj_r16(m, r[4])) << 4) + r[5];
			x->fpul = NJ_SX16(nj_r16(m, r[4] + 2));
			r[0] = NJ_SX16(nj_r16(m, r[4] + 4));
			r[4] += 6;
			fr[14] = (float)(s32)x->fpul;
			fr[14] = nj_nan(fr[14] * fr[3]);
			fr[0] = 0.0f;
			x->fpul = r[0];
			x->t = fr[5] > fr[0];
			fr[15] = (float)(s32)x->fpul;
			r[0] = 8;
			fr[15] = nj_nan(fr[15] * fr[3]);
			fr[9] = nj_rf(m, r[13] + 8);
			if (x->t && (x->t = fr[7] > fr[0]) != 0 && (x->t = fr[9] > fr[0]) != 0
					&& (x->t = fr[5] > fr[2]) == 0 && (x->t = fr[7] > fr[2]) == 0
					&& (x->t = fr[9] > fr[2]) == 0)
			{
				/* wholly in front: on the strip */
				x->t = r[14] == 0;
				r[7] += 32;
				if (x->t)
				{
					nj_near_vertex(m, x, r[11], 6, 4, 10, r[8]);
					r[14]++;
					r[7] += 64;
				}
				nj_near_vertex(m, x, r[12], 4, 6, 12, r[8]);
				r[14]++;
				r[7] += 32;
			}
			else
			{
				x->t = r[14] == 0;
				if (!x->t)
				{
					/* the strip so far ends with the second vertex */
					r[7] += 32;
					nj_near_vertex(m, x, r[12], 4, 6, 12, r[9]);
					r[1] += r[14];
					r[14] = 0;
					r[1]++;
					r[7] += 32;
				}
				fr[0] = 0.0f;
				if (((x->t = fr[5] > fr[0]) != 0 && (x->t = fr[2] > fr[5]) != 0)
						|| ((x->t = fr[7] > fr[0]) != 0 && (x->t = fr[2] > fr[7]) != 0)
						|| ((x->t = fr[9] > fr[0]) != 0 && (x->t = fr[2] > fr[9]) != 0))
				{
					/* a vertex in front: the triangle cut */
					const u32 keep = r[15];
					float f3 = fr[3], f7 = fr[7], f9 = fr[9];
					u32 k6[6];

					for (i = 0; i < 6; i++)
						k6[i] = r[6 - i];
					for (i = 0; i < 6; i++)
						nj_down(m, x, 15, k6[i]);
					nj_down(m, x, 15, nj_u(fr[3]));
					nj_down(m, x, 15, nj_u(fr[7]));
					nj_down(m, x, 15, nj_u(fr[9]));
					r[0] = C;
					fr[4] = fr[10];
					fr[5] = fr[11];
					fr[6] = fr[12];
					fr[7] = fr[13];
					fr[8] = fr[14];
					fr[9] = fr[15];
					r[4] = r[11];
					r[5] = r[12];
					r[6] = r[13];
					nj_clip(m, x, C, rz);
					fr[9] = f9;
					fr[7] = f7;
					fr[3] = f3;
					for (i = 1; i <= 6; i++)
						r[i] = k6[6 - i];
					r[15] = keep;
					fr[2] = 1.0f;
					r[7] = r[0];
				}
			}
			/* on to the next triangle */
			r[11] = r[12];
			r[4] += r[6];
			r[12] = r[13];
			fr[10] = fr[12];
			fr[11] = fr[13];
			fr[12] = fr[14];
			fr[13] = fr[15];
			r[10]--;
			x->t = r[10] == 0;
			fr[5] = fr[7];
			fr[7] = fr[9];
		} while (!x->t);
		x->t = r[14] == 0;
		if (!x->t)
		{
			/* the strip's last vertex ends it */
			r[7] += 32;
			nj_near_vertex(m, x, r[13], 4, 8, 14, r[9]);
			r[1] += r[14];
			r[1]++;
			r[7] += 32;
		}
		r[3]--;
		x->t = r[3] == 0;
	} while (!x->t);
	r[3] = nj_lit(m, e + 0x214);
	r[4] = nj_lit(m, e + 0x218);
	r[5] = nj_r32(m, r[3]) + r[1];
	r[6] = nj_r32(m, r[4]) + r[2];
	nj_w32(m, r[3], r[5]);
	nj_w32(m, r[4], r[6]);
	r[0] = r[7];
	/* its pushes undone (pr is the caller's still) */
	r[8]  = nj_r32(m, sp0 - 44);
	r[9]  = nj_r32(m, sp0 - 40);
	r[10] = nj_r32(m, sp0 - 36);
	r[11] = nj_r32(m, sp0 - 32);
	r[12] = nj_r32(m, sp0 - 28);
	r[13] = nj_r32(m, sp0 - 24);
	r[14] = nj_r32(m, sp0 - 20);
	fr[12] = nj_rf(m, sp0 - 16);
	fr[13] = nj_rf(m, sp0 - 12);
	fr[14] = nj_rf(m, sp0 - 8);
	fr[15] = nj_rf(m, sp0 - 4);
	r[15] = sp0;
	for (i = 0; i < 16; i++)
	{
		c->r[i] = r[i];
		c->xffr[16 + i] = fr[i];
	}
	c->fpul = x->fpul;
	c->sr.T = 1;
	return 1;
}

/* ---- the titles' way in ---- */

int pdc_ninja_run(unsigned kind, u32 entry, u32 clip, Sh4Context *cpu, const pdc_ninja_mem_t *m)
{
	if (cpu->fpscr.PR || cpu->fpscr.SZ)
		return 0;
	switch (kind)
	{
		case PDC_NINJA_CNK_V:     return nj_cnk_v(cpu, m, 0);
		case PDC_NINJA_CNK_VN:    return nj_cnk_v(cpu, m, 1);
		case PDC_NINJA_CNK_VC:    return nj_cnk_vc(cpu, m);
		case PDC_NINJA_CNK_VW:    return nj_cnk_vw(cpu, m);
		case PDC_NINJA_CNK_STRIP: return nj_cnk_strip(cpu, m, entry);
		case PDC_NINJA_CNK_NEAR:  return clip ? nj_cnk_near(cpu, m, entry, clip) : 0;
	}
	return 0;
}

u16 pdc_ninja_first(unsigned kind)
{
	switch (kind)
	{
		case PDC_NINJA_CNK_VN:    return NJ_PUSH_FR15;
		case PDC_NINJA_CNK_STRIP: return NJ_PUSH_R10;
		case PDC_NINJA_CNK_NEAR:  return NJ_LOAD_R1;
	}
	return NJ_ADD20_R4;
}

void pdc_ninja_own(unsigned kind, u32 entry, Sh4Context *cpu)
{
	switch (kind)
	{
		case PDC_NINJA_CNK_VN:
			/* fmov fr15,@-r15; with pairs moved, XD14 */
			if (cpu->fpscr.SZ)
			{
				u32 lo, hi;

				memcpy(&lo, &cpu->xffr[14], 4);
				memcpy(&hi, &cpu->xffr[15], 4);
				cpu->r[15] -= 8;
				WriteMem32_nommu(cpu->r[15], lo);
				WriteMem32_nommu(cpu->r[15] + 4, hi);
			}
			else
			{
				u32 v;

				memcpy(&v, &cpu->xffr[16 + 15], 4);
				cpu->r[15] -= 4;
				WriteMem32_nommu(cpu->r[15], v);
			}
			break;
		case PDC_NINJA_CNK_STRIP:
			cpu->r[15] -= 4;
			WriteMem32_nommu(cpu->r[15], cpu->r[10]);
			break;
		case PDC_NINJA_CNK_NEAR:
			/* mov.l @(disp,pc),r1 */
			cpu->r[1] = ReadMem32_nommu((entry & ~3u) + 4 + (NJ_LOAD_R1 & 0xFFu) * 4);
			break;
		default:    /* add #20,r4 */
			cpu->r[4] += 20;
			break;
	}
	cpu->pc = entry + 2;
}

void pdc_ninja_mem_now(pdc_ninja_mem_t *m)
{
	m->ram  = pdc_patch_ram(0x8C000000u);
	m->mask = RAM_SIZE - 1;
	m->sq   = pdc_patch_sq ? pdc_patch_sq() : NULL;
	m->send = pdc_patch_sq_send;
}
