#ifndef PDC_PATCH_NINJA_H
#define PDC_PATCH_NINJA_H

#include <string.h>
#include "types.h"
#include "hw/sh4/sh4_if.h"
#include "hw/sh4/sh4_fmac.h"

/* Sega's Ninja library's chunk models, done in C for Code Optimizations
 * (patch_ninja.c; docs/patch-jgr.md, "The models' geometry"): the routines
 * that transform, light and send a chunk model's vertices and strips. The
 * games built with the library have them as it compiled them, byte for
 * byte but for the addresses in their literal pools (Jet Grind Radio's
 * Ninja 01100111, ChuChu Rocket!'s 01100105): a title traps a routine at
 * its own address and calls the one here with that address, and the
 * routine's literals (where its counters and tables are) are read from the
 * game's memory there, as its code reads them.
 *
 * What a routine here leaves is what the SH4's code leaves: memory, the
 * store queues' words and what each pref sends, every register (both FPU
 * banks, FPUL, MACL, T), the words its pushes leave below r15. The
 * arithmetic is the core's: FTRV's and FIPR's products summed in doubles
 * and rounded once, FMAC rounded once, a NaN made the core's one NaN. For
 * anything else (memory not main memory in P1 or P2, the store queues
 * with the MMU on, a count of 0 or too many, a strip of fewer than three
 * vertices) it returns 0 having written nothing, and the title does the
 * routine's first instruction (pdc_ninja_own()) for the SH4 to go on. */

/* main memory, and the store queues (NULL with the MMU on) */
typedef struct pdc_ninja_mem
{
	u8 *ram;                     /* main memory */
	u32 mask;
	u8 *sq;                      /* the store queues' 64 bytes */
	void (*send)(u32 address);   /* a pref of a store queue's address */
} pdc_ninja_mem_t;

/* The instructions the traps stand for: each routine's first */
#define NJ_ADD20_R4   0x7414u  /* add #20,r4 (the vertices but the lit) */
#define NJ_PUSH_FR15  0xFFFBu  /* fmov fr15,@-r15 (the lit vertices) */
#define NJ_PUSH_R10   0x2FA6u  /* mov.l r10,@-r15 (the strips) */
#define NJ_LOAD_R1    0xD181u  /* mov.l @(0x204,pc),r1 (the strips near the eye) */

/* The routines, by what they are. The first instruction of each (what a
 * title's code table puts back) is pdc_ninja_first(). */
enum
{
	PDC_NINJA_CNK_V = 0,   /* a chunk's plain vertices: 16 bytes in, x, y, z and a word */
	PDC_NINJA_CNK_VN,      /* with normals: 24 bytes in, lit (FIPR) */
	PDC_NINJA_CNK_VC,      /* x, y, z: 12 bytes in, the intensity 1 */
	PDC_NINJA_CNK_VW,      /* x, y, z and a word, FMAC'd in another order */
	PDC_NINJA_CNK_STRIP,   /* a chunk's strips */
	PDC_NINJA_CNK_NEAR,    /* the strips near the eye, the near plane's cut */
	PDC_NINJA_KINDS
};

/* The routine of kind at entry (the title's address of it) from cpu's
 * registers, all at once: 1 done (cpu->pc is the title's to set: pr), 0
 * left to the game, nothing written. clip: for PDC_NINJA_CNK_NEAR, the
 * address of the cut of a triangle its literal has (0 for the others). */
int pdc_ninja_run(unsigned kind, u32 entry, u32 clip, Sh4Context *cpu, const pdc_ninja_mem_t *m);

/* The routine's first instruction, as the SH4 does it, cpu->pc then the
 * instruction after it: what a trap left to the game does */
void pdc_ninja_own(unsigned kind, u32 entry, Sh4Context *cpu);

/* The routine's first halfword (the game's own word at its trap) */
u16 pdc_ninja_first(unsigned kind);

/* main memory and the store queues as the core has them now */
void pdc_ninja_mem_now(pdc_ninja_mem_t *m);

/* ---- what the routines here and the titles' own are made of ---- */

/* the most vertices or triangles a call may have; past them it is the
 * game's */
#define NJ_GEO_MAX 65536u

#define NJ_IS_SQ(a) (((a) >> 26) == 0x38u)
#define NJ_SX16(h)  ((u32)(int)(short)(h))

static TYPES_INLINE u32 nj_r16(const pdc_ninja_mem_t *m, u32 a)
{
	const u8 *p = &m->ram[a & m->mask];
	return (u32)p[0] | (u32)p[1] << 8;
}
static TYPES_INLINE u32 nj_r32(const pdc_ninja_mem_t *m, u32 a)
{
	const u8 *p = &m->ram[a & m->mask];
	return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
}
static TYPES_INLINE u8 *nj_wp(const pdc_ninja_mem_t *m, u32 a)
{
	return NJ_IS_SQ(a) ? &m->sq[a & 63u] : &m->ram[a & m->mask];
}
static TYPES_INLINE void nj_w32(const pdc_ninja_mem_t *m, u32 a, u32 v)
{
	u8 *p = nj_wp(m, a);
	p[0] = (u8)v;
	p[1] = (u8)(v >> 8);
	p[2] = (u8)(v >> 16);
	p[3] = (u8)(v >> 24);
}
/* pref: a store queue's address sends it; anything else nothing here */
static TYPES_INLINE void nj_pref(const pdc_ninja_mem_t *m, u32 a)
{
	if (NJ_IS_SQ(a))
		m->send(a);
}
static TYPES_INLINE float nj_f(u32 v)  { float f; memcpy(&f, &v, 4); return f; }
static TYPES_INLINE u32 nj_u(float f)  { u32 v; memcpy(&v, &f, 4); return v; }
static TYPES_INLINE float nj_rf(const pdc_ninja_mem_t *m, u32 a) { return nj_f(nj_r32(m, a)); }
static TYPES_INLINE void nj_wf(const pdc_ninja_mem_t *m, u32 a, float f) { nj_w32(m, a, nj_u(f)); }
/* fmov DRn,@-Rn with pairs moved: the even register at the lower word */
static TYPES_INLINE u32 nj_wd(const pdc_ninja_mem_t *m, u32 a, float lo, float hi)
{
	a -= 8;
	nj_wf(m, a, lo);
	nj_wf(m, a + 4, hi);
	return a;
}

/* A NaN as the core leaves one (fixNaN(), hw/sh4/sh4_core.h) */
static TYPES_INLINE float nj_nan(float f)
{
#ifdef STRICT_MODE
	if (f != f)
		f = nj_f(0x7FBFFFFFu);
#elif HOST_CPU != CPU_ARM && HOST_CPU != CPU_ARM64
	if (f != f)
		f = nj_f(0x7FC00000u);
#endif
	return f;
}

/* ftrv xmtrx,fv: the core's (shil_canonical.h), the sums in doubles */
static TYPES_INLINE void nj_ftrv(const float *xf, float *v)
{
	const double v1 = (double)xf[0] * v[0] + (double)xf[4] * v[1]
		+ (double)xf[8] * v[2] + (double)xf[12] * v[3];
	const double v2 = (double)xf[1] * v[0] + (double)xf[5] * v[1]
		+ (double)xf[9] * v[2] + (double)xf[13] * v[3];
	const double v3 = (double)xf[2] * v[0] + (double)xf[6] * v[1]
		+ (double)xf[10] * v[2] + (double)xf[14] * v[3];
	const double v4 = (double)xf[3] * v[0] + (double)xf[7] * v[1]
		+ (double)xf[11] * v[2] + (double)xf[15] * v[3];

	v[0] = nj_nan((float)v1);
	v[1] = nj_nan((float)v2);
	v[2] = nj_nan((float)v3);
	v[3] = nj_nan((float)v4);
}

/* fipr fvm,fvn: its sum in doubles, into the fourth of n */
static TYPES_INLINE float nj_fipr(const float *n, const float *m)
{
	double s = (double)n[0] * m[0];

	s += (double)n[1] * m[1];
	s += (double)n[2] * m[2];
	s += (double)n[3] * m[3];
	return nj_nan((float)s);
}

/* fmac fr0,frm,frn: rounded once (sh4_fmac.h), as FPSCR.RM rounds */
static TYPES_INLINE float nj_fmac(float f0, float fm, float fn, int rz)
{
	return nj_nan(sh4_fmac(f0, fm, fn, rz != 0));
}

/* ftrc fr,fpul: the interpreter's, without its host's own conversion of
 * what does not fit (the largest or smallest by the sign, a NaN the
 * smallest) */
static TYPES_INLINE u32 nj_ftrc(float f)
{
	if (f != f)
		return 0x80000000u;
	if (f >= 2147483648.0f)
		return 0x7FFFFFFFu;
	if (f <= -2147483648.0f)
		return 0x80000000u;
	return (u32)(s32)f;
}

/* [a, a + len) in main memory in P1 or P2, short of its area's last 16 MB
 * (it mirrors through the rest) */
static TYPES_INLINE int nj_main(u32 a, u32 len)
{
	return (a & 0xDC000000u) == 0x8C000000u && len <= 0x01000000u
		&& (a & 0x03FFFFFFu) + len <= 0x03000000u;
}

/* [a, a + len) in the store queues' area */
static TYPES_INLINE int nj_sq(const pdc_ninja_mem_t *m, u32 a, u32 len)
{
	return m->sq && NJ_IS_SQ(a) && len <= 0x01000000u && (a & 0x03FFFFFFu) + len <= 0x04000000u;
}

/* A table written: main memory, or the store queues (the library writes
 * its vertices through them, each 32 bytes sent by a pref) */
static TYPES_INLINE int nj_out(const pdc_ninja_mem_t *m, u32 a, u32 len)
{
	return nj_main(a, len) || nj_sq(m, a, len);
}

/* the registers of a routine done here */
typedef struct nj_cpu
{
	u32 r[16];
	float fr[16];
	u32 fpul;
	int t;
} nj_cpu_t;

#endif
