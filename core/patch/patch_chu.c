#include <stddef.h>
#include <math.h>

#include "patch_manager.h"
#include "patch_ninja.h"
#include "hw/sh4/sh4_if.h"
#include "hw/sh4/sh4_mem.h"

/* MK-51049 V1.007, ChuChu Rocket!: Code Optimizations (docs/patch-chu.md).
 *
 * The waits of the display library (KAMUI Ver 1.11.0.0 and the display library around it) spin: each turn
 * calls a callback the game leaves empty and looks at words the interrupt
 * handlers set. The call (jsr) becomes SLEEP: the SH4 stands still until
 * an interrupt, the instruction after it (the call's delay slot, which
 * loads the callback's argument) runs as before, and the loop looks at
 * the words again. Nothing else reads the registers the empty callback
 * would have left (it changes none) or pr, which the function sets again
 * before its next return.
 * - 0x8C0FE59C: the wait for the scene to be drawn (0x8C0FE440): the callback at 0x8C2D192C (0x8C0ECB50: rts, nop); the flag 0x8C2D1A38, the count 0x8C2D1A34.
 */
static const pdc_patch_write_t idle_off[] =
{
	{0x8C0FE59Cu, 0x420Bu, 16}
};

static const pdc_patch_write_t idle_on[] =
{
	{0x8C0FE59Cu, 0x001Bu, 16}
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


/* ---- Code Optimizations: the models' geometry (docs/patch-chu.md) ----
 *
 * The board, the mice and the cats are Ninja's chunk models (its build
 * 01100105, a few months before Jet Grind Radio's 01100111): its routines
 * are the same code as Jet Grind Radio's but for the addresses in their
 * literal pools, and are done by patch_ninja.c, at this game's addresses:
 * a chunk's vertices (plain, lit, and two more kinds), its strips and its
 * strips near the eye with the cut through the near plane.
 *
 * And a routine of this build alone, 0x8C0F9CCC: a list of strips sent
 * as they are stored, each vertex transformed (FTRV), lit (FIPR, no less
 * than the ambient), 1/z by FSRRA of z squared, x and y by the view's
 * scale and middle (FMAC), and in one kind u and v from the normal turned
 * into view (FTRV again): 32 bytes a vertex to the store queues, each
 * list's header of one or two blocks before it.
 *
 * Each is a trap at its first instruction, as Jet Grind Radio's: what the
 * hook leaves is what the SH4's code leaves, and what it does not take
 * (docs/patch-chu.md) goes on as the game's. */
#define CHU_CNK_V      0x8C0FBB68u
#define CHU_CNK_VN     0x8C0FC094u
#define CHU_CNK_VC     0x8C0FC154u
#define CHU_CNK_VW     0x8C0FBD20u
#define CHU_CNK_STRIP  0x8C0FB8B0u
#define CHU_CNK_NEAR   0x8C0FB168u
#define CHU_CNK_CLIP   0x8C0FB38Cu  /* (the near strips' cut: in their work) */
#define CHU_DIRECT     0x8C0F9CCCu

/* The code table */
static const struct { u32 pc; u8 kind; } chu_ninja[] =
{
	{CHU_CNK_STRIP, PDC_NINJA_CNK_STRIP},
	{CHU_CNK_V, PDC_NINJA_CNK_V}, {CHU_CNK_VN, PDC_NINJA_CNK_VN}, {CHU_CNK_VC, PDC_NINJA_CNK_VC},
	{CHU_CNK_VW, PDC_NINJA_CNK_VW}, {CHU_CNK_NEAR, PDC_NINJA_CNK_NEAR}
};
#define CHU_NINJA (sizeof(chu_ninja) / sizeof(chu_ninja[0]))

static const pdc_patch_write_t chu_code_off[] =
{
	/* LAB: off */
	{CHU_CNK_STRIP, NJ_PUSH_R10, 16},
	{CHU_CNK_V, NJ_ADD20_R4, 16}, {CHU_CNK_VN, NJ_PUSH_FR15, 16}, {CHU_CNK_VC, NJ_ADD20_R4, 16},
	{CHU_CNK_VW, NJ_ADD20_R4, 16}, {CHU_CNK_NEAR, NJ_LOAD_R1, 16}, {CHU_DIRECT, NJ_PUSH_FR15, 16}
};
static const pdc_patch_write_t chu_code_on[] =
{
	/* LAB: on */
	{CHU_CNK_STRIP, PDC_PATCH_TRAP, 16},
	{CHU_CNK_V, PDC_PATCH_TRAP, 16}, {CHU_CNK_VN, PDC_PATCH_TRAP, 16}, {CHU_CNK_VC, PDC_PATCH_TRAP, 16},
	{CHU_CNK_VW, PDC_PATCH_TRAP, 16}, {CHU_CNK_NEAR, PDC_PATCH_TRAP, 16}, {CHU_DIRECT, PDC_PATCH_TRAP, 16}
};

static const pdc_patch_write_t *code(int on, size_t *count)
{
	*count = sizeof(chu_code_on) / sizeof(chu_code_on[0]);
	return on ? chu_code_on : chu_code_off;
}

/* the Ninja routine at pc, -1 for none */
static int chu_ninja_kind(u32 pc)
{
	size_t i;

	for (i = 0; i < CHU_NINJA; i++)
		if (chu_ninja[i].pc == pc)
			return chu_ninja[i].kind;
	return -1;
}

/* fsrra frn: 1 over the square root, as the core has it */
static float chu_fsrra(float f)
{
	return nj_nan(1.0f / (float)sqrt((double)f));
}

/* fmov DRn,@-rN, the pairs moved: rN down 8, the even register first */
static void chu_down2(const pdc_ninja_mem_t *m, nj_cpu_t *x, unsigned reg, const float *pair)
{
	x->r[reg] -= 8;
	nj_wf(m, x->r[reg], pair[0]);
	nj_wf(m, x->r[reg] + 4, pair[1]);
}
static void chu_down(const pdc_ninja_mem_t *m, nj_cpu_t *x, unsigned reg, u32 v)
{
	x->r[reg] -= 4;
	nj_w32(m, x->r[reg], v);
}
/* fmov @rN+,DRn, the pairs moved */
static void chu_load2(const pdc_ninja_mem_t *m, nj_cpu_t *x, unsigned reg, float *pair)
{
	pair[0] = nj_rf(m, x->r[reg]);
	pair[1] = nj_rf(m, x->r[reg] + 4);
	x->r[reg] += 8;
}

/* 0x8C0F9CCC: r4 its parameters (the light's direction, its scale, the
 * ambient, the view's scale and middle, a word, the scale of the normal's
 * u and v, and u's and v's and the light's scales of a header), r5 where
 * the lists' place is kept (it is left past them), r6 the store queue,
 * r7 how many lists. Each list: a header (+0 its flags: 4, a header of
 * two blocks; +4 0 for the lit vertices, else the mapped; +8 to +56 the
 * header's words; +56 how many vertices) and 32 bytes a vertex (x, y, z,
 * the normal, and two words). */
static int chu_direct(Sh4Context *c, const pdc_ninja_mem_t *m)
{
	nj_cpu_t z;
	nj_cpu_t *const x = &z;
	u32 *const r = x->r;
	float *const fr = x->fr;
	const float *const xf = c->xffr;
	const int rz = c->fpscr.RM == 1;
	const u32 sp = c->r[15], p = c->r[4], s = c->r[5];
	u32 h, k, blocks = 0, i;

	/* (what it reaches: the parameters, the lists, the stack, and the
	 * store queues for every block it can send) */
	if (!nj_main(sp - 24, 24) || !nj_main(p, 52) || !nj_main(s, 4))
		return 0;
	k = c->r[7];
	if (!k || k > NJ_GEO_MAX)
		return 0;
	for (h = nj_r32(m, s); k; k--)
	{
		u32 n;

		if (!nj_main(h, 64))
			return 0;
		n = nj_r32(m, h + 56);
		if (!n || n > NJ_GEO_MAX || !nj_main(h, 64 + n * 32u))
			return 0;
		blocks += 2 + n;
		if (blocks > NJ_GEO_MAX)
			return 0;
		h += 64 + n * 32u;
	}
	if (!nj_sq(m, c->r[6], blocks * 32u))
		return 0;
	for (i = 0; i < 16; i++)
	{
		r[i] = c->r[i];
		fr[i] = c->xffr[16 + i];
	}
	x->fpul = c->fpul;
	/* its pushes */
	chu_down(m, x, 15, nj_u(fr[15]));
	chu_down(m, x, 15, nj_u(fr[14]));
	chu_down(m, x, 15, nj_u(fr[13]));
	chu_down(m, x, 15, nj_u(fr[12]));
	chu_down(m, x, 15, r[9]);
	chu_down(m, x, 15, r[8]);
	/* the light taken into the model: XMTRX's columns, by the pairs XD0
	 * to XD10 */
	fr[12] = nj_rf(m, r[4]);
	fr[13] = nj_rf(m, r[4] + 4);
	fr[14] = nj_rf(m, r[4] + 8);
	r[4] += 12;
	fr[15] = 0.0f;
	r[9] = nj_r32(m, r[5]);
	fr[0] = xf[0]; fr[1] = xf[1]; fr[2] = xf[2]; fr[3] = xf[3];
	fr[3] = nj_fipr(&fr[0], &fr[12]);
	fr[4] = xf[4]; fr[5] = xf[5]; fr[6] = xf[6]; fr[7] = xf[7];
	fr[7] = nj_fipr(&fr[4], &fr[12]);
	fr[8] = xf[8]; fr[9] = xf[9]; fr[10] = xf[10]; fr[11] = xf[11];
	fr[11] = nj_fipr(&fr[8], &fr[12]);
	fr[12] = fr[3];
	fr[13] = fr[7];
	fr[14] = fr[11];
	fr[4]  = nj_rf(m, r[4]);
	fr[15] = nj_rf(m, r[4] + 4);
	fr[8]  = nj_rf(m, r[4] + 8);
	fr[12] = nj_nan(fr[12] * fr[4]);
	fr[9]  = nj_rf(m, r[4] + 12);
	fr[13] = nj_nan(fr[13] * fr[4]);
	fr[10] = nj_rf(m, r[4] + 16);
	fr[14] = nj_nan(fr[14] * fr[4]);
	fr[11] = nj_rf(m, r[4] + 20);
	r[4] += 24;
	do
	{
		/* a list's header */
		fr[6] = nj_rf(m, r[4] + 4);
		fr[4] = nj_rf(m, r[4] + 8);
		r[6] += 32;
		fr[5] = nj_rf(m, r[4] + 12);
		r[0] = nj_r32(m, r[9]);
		x->t = (r[0] & 4u) == 0;
		r[0] = nj_r32(m, r[9] + 4);
		r[9] += 8;
		if (!x->t)
		{
			r[9] += 32;
			r[6] -= 16;
			chu_load2(m, x, 9, &fr[0]);
			chu_load2(m, x, 9, &fr[2]);
			chu_down2(m, x, 6, &fr[0]);
			chu_down2(m, x, 6, &fr[2]);
			nj_pref(m, r[6]);
			r[9] -= 48;
			r[6] += 64;
			chu_load2(m, x, 9, &fr[0]);
			chu_load2(m, x, 9, &fr[2]);
			chu_down2(m, x, 6, &fr[0]);
			chu_down2(m, x, 6, &fr[2]);
			chu_load2(m, x, 9, &fr[0]);
			fr[0] = nj_nan(fr[0] * fr[4]);
			chu_load2(m, x, 9, &fr[2]);
			fr[1] = nj_nan(fr[1] * fr[5]);
			fr[3] = nj_nan(fr[3] * fr[6]);
			chu_down2(m, x, 6, &fr[0]);
			chu_down2(m, x, 6, &fr[2]);
			r[9] += 16;
		}
		else
		{
			r[9] += 16;
			chu_load2(m, x, 9, &fr[0]);
			fr[0] = nj_nan(fr[0] * fr[4]);
			chu_load2(m, x, 9, &fr[2]);
			fr[1] = nj_nan(fr[1] * fr[5]);
			chu_load2(m, x, 9, &fr[4]);
			fr[3] = nj_nan(fr[3] * fr[6]);
			chu_load2(m, x, 9, &fr[6]);
			chu_down2(m, x, 6, &fr[0]);
			chu_down2(m, x, 6, &fr[2]);
			chu_down2(m, x, 6, &fr[4]);
			chu_down2(m, x, 6, &fr[6]);
		}
		nj_pref(m, r[6]);
		x->t = r[0] == 0;
		r[8] = nj_r32(m, r[9]);
		r[9] += 8;
		r[6] += 32;
		if (x->t)
		{
			/* lit vertices */
			do
			{
				chu_load2(m, x, 9, &fr[4]);
				chu_load2(m, x, 9, &fr[6]);
				chu_load2(m, x, 9, &fr[0]);
				fr[2] = fr[7];
				fr[7] = 1.0f;
				nj_ftrv(xf, &fr[4]);
				fr[3] = 1.0f;
				r[1] = nj_r32(m, r[9]);
				fr[3] = nj_fipr(&fr[0], &fr[12]);
				fr[2] = nj_rf(m, r[9] + 4);
				r[9] += 8;
				fr[6] = nj_nan(fr[6] * fr[6]);
				x->t = fr[3] > fr[15];
				fr[6] = chu_fsrra(fr[6]);
				r[6] += 32;
				fr[1] = 1.0f;
				chu_down(m, x, 6, nj_u(fr[3]));
				if (!x->t)
					fr[3] = fr[15];
				fr[7] = fr[11];
				fr[1] = nj_nan(fr[1] + fr[3]);
				fr[3] = fr[10];
				chu_down(m, x, 6, nj_u(fr[1]));
				r[6] -= 4;
				fr[5] = nj_nan(fr[5] * fr[9]);
				fr[0] = fr[6];
				fr[4] = nj_nan(fr[4] * fr[8]);
				chu_down(m, x, 6, r[1]);
				fr[7] = nj_fmac(fr[0], fr[5], fr[7], rz);
				chu_down(m, x, 6, nj_u(fr[6]));
				fr[3] = nj_fmac(fr[0], fr[4], fr[3], rz);
				chu_down(m, x, 6, nj_u(fr[7]));
				r[8]--;
				x->t = r[8] == 0;
				chu_down2(m, x, 6, &fr[2]);
				nj_pref(m, r[6]);
				r[6] += 32;
			} while (!x->t);
		}
		else
		{
			/* vertices with u and v from the normal */
			do
			{
				chu_load2(m, x, 9, &fr[4]);
				chu_load2(m, x, 9, &fr[6]);
				chu_load2(m, x, 9, &fr[0]);
				fr[2] = fr[7];
				fr[7] = 1.0f;
				nj_ftrv(xf, &fr[4]);
				fr[3] = 1.0f;
				r[9] += 4;
				fr[3] = nj_fipr(&fr[0], &fr[12]);
				x->fpul = nj_r32(m, r[9]);
				r[9] += 4;
				fr[6] = nj_nan(fr[6] * fr[6]);
				x->t = fr[3] > fr[15];
				fr[7] = fr[3];
				fr[6] = chu_fsrra(fr[6]);
				fr[3] = 0.0f;
				r[6] += 32;
				nj_ftrv(xf, &fr[0]);
				chu_down(m, x, 6, nj_u(fr[7]));
				if (!x->t)
					fr[7] = fr[15];
				fr[3] = 1.0f;
				fr[2] = fr[0];
				fr[7] = nj_nan(fr[7] + fr[3]);
				fr[0] = nj_rf(m, r[4]);
				chu_down(m, x, 6, nj_u(fr[7]));
				fr[1] = nj_nan(fr[1] * fr[0]);
				fr[7] = fr[11];
				fr[1] = nj_nan(fr[1] + fr[0]);
				fr[3] = fr[10];
				fr[0] = nj_fmac(fr[0], fr[2], fr[0], rz);
				chu_down(m, x, 6, nj_u(fr[1]));
				fr[5] = nj_nan(fr[5] * fr[9]);
				chu_down(m, x, 6, nj_u(fr[0]));
				fr[4] = nj_nan(fr[4] * fr[8]);
				fr[0] = fr[6];
				r[8]--;
				x->t = r[8] == 0;
				fr[2] = nj_f(x->fpul);
				fr[7] = nj_fmac(fr[0], fr[5], fr[7], rz);
				chu_down(m, x, 6, nj_u(fr[6]));
				fr[3] = nj_fmac(fr[0], fr[4], fr[3], rz);
				chu_down(m, x, 6, nj_u(fr[7]));
				chu_down2(m, x, 6, &fr[2]);
				nj_pref(m, r[6]);
				r[6] += 32;
			} while (!x->t);
		}
		r[7]--;
		x->t = r[7] == 0;
	} while (!x->t);
	nj_w32(m, r[5], r[9]);
	r[8] = nj_r32(m, sp - 24);
	r[9] = nj_r32(m, sp - 20);
	fr[12] = nj_rf(m, sp - 16);
	fr[13] = nj_rf(m, sp - 12);
	fr[14] = nj_rf(m, sp - 8);
	fr[15] = nj_rf(m, sp - 4);
	r[15] = sp;
	r[0] = r[6];
	for (i = 0; i < 16; i++)
	{
		c->r[i] = r[i];
		c->xffr[16 + i] = fr[i];
	}
	c->fpul = x->fpul;
	c->sr.T = 1;
	return 1;
}

/* The routine at pc, done here: 1, or 0 left to the game */
static int chu_run(u32 pc, Sh4Context *cpu, const pdc_ninja_mem_t *m)
{
	const int kind = chu_ninja_kind(pc);

	if (kind >= 0)
		return pdc_ninja_run((unsigned)kind, pc, kind == PDC_NINJA_CNK_NEAR ? CHU_CNK_CLIP : 0, cpu, m);
	if (pc == CHU_DIRECT && !cpu->fpscr.PR && !cpu->fpscr.SZ)
		return chu_direct(cpu, m);
	return 0;
}

/* LAB: run */
static int chu_geo_pc(u32 pc)
{
	return chu_ninja_kind(pc) >= 0 || pc == CHU_DIRECT;
}

/* The instruction a trap stands for, and the routine on from it */
static void chu_geo_own(u32 pc, Sh4Context *cpu)
{
	const int kind = chu_ninja_kind(pc);

	/* (0x8C0F9CCC begins as the lit vertices do: fmov fr15,@-r15) */
	pdc_ninja_own(kind >= 0 ? (unsigned)kind : PDC_NINJA_CNK_VN, pc, cpu);
}

static int chu_geo_trap(u32 pc, Sh4Context *cpu)
{
	pdc_ninja_mem_t m;

	if (pdc_patch_manager_code())
	{
		pdc_ninja_mem_now(&m);
		if (chu_run(pc, cpu, &m))
		{
			cpu->pc = cpu->pr;
			return 1;
		}
	}
	chu_geo_own(pc, cpu);
	return 1;
}

static int trap(unsigned fps, u32 pc, Sh4Context *cpu)
{
	(void)fps;
	if (!chu_geo_pc(pc))
		return 0;
	return chu_geo_trap(pc, cpu);
}

/* (nothing is kept on the host) */
static void settle(void)
{
}

static void loaded(unsigned fps)
{
	(void)fps;
}

/* The game's program is in memory: words of it next to the places the
 * tables write, and the empty callback */
static int ready(void)
{
	static const struct { u32 address, word; } own[] =
	{
		{ 0x8C0FE598u, 0x6232D321u },
		{ 0x8C0FE5B8u, 0x6232D318u },
		{ 0x8C0ECB50u, 0x0009000Bu },
		{ 0x8C0FE440u, 0x2FD62FE6u },
		/* (and of Code Optimizations' routines, next to their traps) */
		{ 0x8C0FBB6Cu, 0x67466346u },
		{ 0x8C0FC098u, 0xFFCBFFDBu },
		{ 0x8C0FC158u, 0x67466346u },
		{ 0x8C0FBD24u, 0x67466346u },
		{ 0x8C0FB8B4u, 0x63632F86u },
		{ 0x8C0FB16Cu, 0xFFDBFFEBu },
		{ 0x8C0FB390u, 0x2FB62FC6u },
		{ 0x8C0F9CD0u, 0xFFCBFFDBu }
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

const pdc_patch_title_t pdc_patch_title_chu =
{
	"MK-51049", "V1.007", NULL,
	fps_unlock, cpu_percent, idle_loops, "patch_chu_code_opt", NULL, NULL, trap,
	settle, loaded, ready, NULL, NULL, NULL, NULL, NULL, NULL, NULL, code
};
