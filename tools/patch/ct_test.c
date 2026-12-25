/* The title MK-51035, Crazy Taxi (core/patch/patch_ct.c), with no disc:
 * Code Optimizations' routine as the game has it (its boot file's own
 * bytes, below; katana_disc.sh holds them to the disc's), the models'
 * strips (0x8C081200), run by the tests' small SH4 (gt_sh4.h) against its
 * trap, from the same memory and registers. Every byte of the first 8 MB
 * of memory, every register (both FPU banks, FPUL, MACL, T, FPSCR) and the
 * store queues' words and sends the same after, for each of its three
 * kinds of light; random strips, one after another, their vertices in
 * place and elsewhere, with the floats' odd values among them; what the
 * trap leaves in the middle (a vertex, a list or the highlights' table not
 * in main memory, the store queues' end) the routine on from there, and
 * what it leaves whole from its first instruction; the emulated time it
 * spends the routine's; and a broken result found. (sh tools/patch/ct_run.sh) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "patch/patch_manager.h"
#include "reios/reios.h"
#include "hw/mem/_vmem.h"
#include "hw/pvr/spg.h"
#include "hw/sh4/sh4_sched.h"
#include "hw/sh4/sh4_if.h"

ip_meta_t ip_meta;

#define MEM_SIZE (16 * 1024 * 1024)
static u8 *mem;
static u8 *at(u32 a) { return &mem[(a - 0x8C000000) % MEM_SIZE]; }
u8 DYNACALL _vmem_ReadMem8(u32 a) { return *at(a); }
u16 DYNACALL _vmem_ReadMem16(u32 a) { u16 v; memcpy(&v, at(a), 2); return v; }
u32 DYNACALL _vmem_ReadMem32(u32 a) { u32 v; memcpy(&v, at(a), 4); return v; }
void DYNACALL _vmem_WriteMem8(u32 a, u8 v) { *at(a) = v; }
void DYNACALL _vmem_WriteMem16(u32 a, u16 v) { memcpy(at(a), &v, 2); }
void DYNACALL _vmem_WriteMem32(u32 a, u32 v) { memcpy(at(a), &v, 4); }
u8 *GetMemPtr(u32 a, u32 size) { (void)size; return at(a); }
void spg_set_unlock_hz(u32 hz) { (void)hz; }
void sh4_set_cycle_percent(u32 percent) { (void)percent; }
u64 sh4_sched_now64(void) { return 0; }
unsigned RAM_SIZE = 16u * 1024u * 1024u, VRAM_SIZE = 8u * 1024u * 1024u;
VArray2 vram, aica_ram;

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static u32 rd(u32 a) { return _vmem_ReadMem32(a); }
static void wr(u32 a, u32 v) { _vmem_WriteMem32(a, v); }

#define CT_STRIPS 0x8C081200u

/* 0x8C081200 to 0x8C081548: the models' strips, lit by one light (at
 * 0x8C081328), by none (0x8C081210) and with highlights (0x8C081476) */
static const u16 ct_code[421] =
{
	0x2888, 0x6083, 0x8B00, 0xA08F, 0xC801, 0x8B01, 0xA133, 0x0009, 0x6346, 0xF29D, 0xF3FD, 0xF38D,
	0xF62B, 0x7620, 0xF62A, 0x6042, 0x6E43, 0xC801, 0x7420, 0x8B02, 0x5EE1, 0x74E8, 0x3E4C, 0xF4E9,
	0xF6E8, 0x7E10, 0xF79D, 0xF0E8, 0xF5FD, 0xF79D, 0xF743, 0x4310, 0x6046, 0x8D51, 0x6E46, 0xC801,
	0x6263, 0x8D03, 0x3E4C, 0x6E43, 0x7418, 0x7EF8, 0xF8E9, 0x7420, 0x0483, 0xFAE8, 0x7E10, 0xFB9D,
	0xF672, 0xF60B, 0xF572, 0xF66B, 0xF9FD, 0xF64B, 0x74E0, 0x2622, 0xF0E8, 0x4310, 0x0683, 0x7638,
	0x6263, 0xFB9D, 0xFB83, 0x6046, 0x8D1A, 0x6E46, 0xC801, 0x8D03, 0x3E4C, 0x6E43, 0x7418, 0x7EF8,
	0x7420, 0xF4E9, 0x0483, 0xF6E8, 0x7E10, 0xF79D, 0xFAB2, 0x74E0, 0xF9B2, 0xF60B, 0xF6AB, 0xF5FD,
	0xF68B, 0x7540, 0x2622, 0xF0E8, 0x0683, 0xAFC2, 0x7638, 0x0009, 0x4015, 0x6246, 0x8B0C, 0xC880,
	0x63E3, 0x8909, 0x6023, 0xE2FF, 0x6E46, 0xC801, 0x8DE0, 0x3E4C, 0x6E43, 0x7418, 0xAFDC, 0x7EF8,
	0x742C, 0x0483, 0x74D0, 0xF48C, 0x7520, 0xA014, 0xF6AC, 0x0009, 0x4015, 0x6246, 0x8B0C, 0xC880,
	0x63E3, 0x8909, 0x6023, 0xE2FF, 0x6E46, 0xC801, 0x8DAA, 0x3E4C, 0x6E43, 0x7418, 0xAFA6, 0x7EF8,
	0x742C, 0x0483, 0x74D0, 0xF672, 0xE2FF, 0xF572, 0xF60B, 0x74F8, 0xF66B, 0x7520, 0xF64B, 0x2622,
	0xF3FD, 0x0683, 0x000B, 0x7620, 0x6346, 0x7620, 0xF3FD, 0x6042, 0x6E43, 0xF28D, 0xC801, 0x7420,
	0x8B02, 0x5EE1, 0x74E8, 0x3E4C, 0xF4E9, 0x6263, 0xF6E9, 0xF270, 0xF79D, 0xF38D, 0xF0E9, 0xF5FD,
	0x6046, 0x4310, 0xFF1D, 0xF79D, 0xF743, 0x6146, 0x8D64, 0xF3ED, 0xC801, 0x314C, 0x8D03, 0xF20D,
	0x6143, 0x7418, 0x71F8, 0xF08D, 0xF305, 0xF0E8, 0x7420, 0xF819, 0x8B00, 0xF230, 0xF38D, 0x4310,
	0xF62B, 0xF221, 0x0483, 0x74E0, 0xFA19, 0xF672, 0xF60B, 0xF2B0, 0xFB9D, 0xF572, 0xF019, 0x7520,
	0xF66B, 0xF9FD, 0xF64B, 0x2622, 0x6263, 0x0683, 0x7640, 0x6046, 0x6E46, 0xFF1D, 0xF3ED, 0xFB9D,
	0x8D24, 0xFB83, 0xC801, 0x3E4C, 0x8D03, 0xF20D, 0x6E43, 0x7418, 0x7EF8, 0xF08D, 0xF305, 0xF018,
	0x7420, 0xF4E9, 0x8B00, 0xF230, 0xF38D, 0xF62B, 0xF221, 0x0483, 0x74E0, 0xF6E9, 0xFAB2, 0xF60B,
	0xF270, 0xF79D, 0xF9B2, 0xF0E9, 0x7520, 0xF6AB, 0xF5FD, 0xF68B, 0x2622, 0x6263, 0x0683, 0xAFAB,
	0x7640, 0x0009, 0x4015, 0xF20D, 0x8F0C, 0xE2FF, 0xC880, 0x63E3, 0x8908, 0x6046, 0xC801, 0x6E46,
	0x8DD7, 0x3E4C, 0x6E43, 0x7418, 0xAFD3, 0x7EF8, 0x7430, 0x0483, 0x74D0, 0xF48C, 0xA014, 0xF6AC,
	0x4015, 0xF20D, 0x8F0C, 0xE2FF, 0xC880, 0x6313, 0x8908, 0x6046, 0xC801, 0x6146, 0x8D97, 0x314C,
	0x6143, 0x7418, 0xAF93, 0x71F8, 0x7430, 0x61E3, 0x0483, 0x74D0, 0xF08D, 0xF305, 0xFA18, 0x8B00,
	0xF230, 0xF38D, 0xF672, 0xF62B, 0xF572, 0xF6AB, 0x74F8, 0xF66B, 0x7520, 0xF64B, 0x2622, 0xF3FD,
	0x0683, 0x000B, 0x7620, 0xE27F, 0x6346, 0x76E0, 0x6042, 0x727F, 0xF3FD, 0x7237, 0xC801, 0x6E43,
	0x8F03, 0x7420, 0x5EE1, 0x74E8, 0x3E4C, 0xF4E9, 0xF6E9, 0x6763, 0xF28D, 0xF270, 0xF79D, 0x7640,
	0xF38D, 0x7520, 0xF0E9, 0xF5FD, 0xFB8D, 0x4310, 0x6046, 0x8D3D, 0x61E3, 0xF3ED, 0xC801, 0x6E46,
	0x8F10, 0xF79D, 0xF743, 0x0483, 0xF3B5, 0x3E4C, 0xFF1D, 0xF8ED, 0x0E83, 0x8F1D, 0xF20D, 0xF230,
	0xF38D, 0xA010, 0xFB3D, 0x0009, 0x74E4, 0xF79D, 0xF743, 0x7418, 0xF3B5, 0xFF1D, 0xF8ED, 0x6E43,
	0x7EE0, 0x0483, 0x8F0C, 0xF20D, 0xF230, 0xFB3D, 0xF38D, 0x005A, 0x3027, 0x4008, 0x8B05, 0xF3FD,
	0xF386, 0xA002, 0xF3FD, 0x0009, 0xF38D, 0xF018, 0xF672, 0xF62B, 0xF572, 0xF60B, 0x2338, 0xF66B,
	0xF64B, 0x8D02, 0x2672, 0xF4E9, 0xAFB8, 0x0683, 0x7620, 0x000B, 0xF3FD, 0x0009, 0x4015, 0xE7FF,
	0x8FD2, 0xF3ED, 0xC880, 0xF79D, 0x89CE, 0x6346, 0x6046, 0x6E46, 0xC801, 0xF743, 0x8BCB, 0xAFBB,
	0x0483
};

#define GT_ROUTINES 3
#include "gt_sh4.h"

enum { CT_LIT, CT_FLAT, CT_SHINE };
static const char *ct_names[GT_ROUTINES] = { "strips with a light", "strips with none", "strips with highlights" };

/* the game's program: the routine, and the words ready() looks at */
static void program(void)
{
	static const struct { u32 address, word; } own[] =
	{
		{ 0x8C1583F8u, 0x6232D321u }, { 0x8C158438u, 0x6232D311u }, { 0x8C156C30u, 0x0009000Bu },
		{ 0x8C1566D8u, 0x22127210u }, { 0x8C15E03Cu, 0x63E2E0F6u }, { 0x8C150E2Cu, 0x1EC20009u },
		{ 0x8C02EDC0u, 0x2FB62FC6u }
	};
	size_t i;

	for (i = 0; i < sizeof(own) / sizeof(own[0]); i++)
		wr(own[i].address, own[i].word);
	for (i = 0; i < sizeof(ct_code) / 2; i++)
		_vmem_WriteMem16(CT_STRIPS + (u32)i * 2, ct_code[i]);
}

/* a vertex's 32 bytes: x, y, z, the normal, u and v */
static void ct_vertex(u32 a, int here)
{
	u32 i;

	for (i = 0; i < 8; i++)
		gt_putf(a + i * 4, gt_float(i < 3 ? 300.0f : 1.0f));
	/* (x's lowest bit: the vertex is here) */
	if (here)
		wr(a, rd(a) | 1u);
}

/* what a case has that the trap leaves to the game in the middle */
enum { CT_ALL, CT_FAR_VERTEX, CT_FAR_LIST, CT_FAR_TABLE };

/* strips at GT_IN (P0's, as the game has them), their vertices there or in
 * the table at GT_TAB; bad: one of the above */
static void ct_case(gt_cpu_t *c, int k, int bad)
{
	const u32 strips = 1 + gt_rnd() % 4;
	u32 p = GT_IN & 0x1FFFFFFFu, s, v, i;

	gt_cpu(c, CT_STRIPS);
	/* (the interrupts' and the caller's: single precision, no pairs) */
	gt_touch = GT_IN;
	for (i = 0; i < 100; i++)
		ct_vertex(GT_TAB + i * 32, 0);
	c->r[4] = p;
	c->r[6] = GT_SQ + (gt_rnd() % 64) * 32;
	for (s = 0; s < strips; s++)
	{
		const u32 n = 1 + gt_rnd() % 18;

		if (s)
		{
			/* a word past 0 with bit 7: another strip */
			wr(p, (gt_rnd() & 0x7FFFFF7Fu) | 0x80u);
			p += 4;
		}
		wr(p, n);
		p += 4;
		for (v = 0; v < n; v++)
			if (gt_rnd() % 2)
			{
				ct_vertex(p, 1);
				p += 32;
			}
			else
			{
				u32 to = (GT_TAB & 0x1FFFFFFFu) + (gt_rnd() % 100) * 32;

				if (bad == CT_FAR_VERTEX && gt_rnd() % 8 == 0)
					to += 0x04000000u;
				wr(p, gt_rnd() & ~1u);
				wr(p + 4, to - (p + 8));
				p += 8;
			}
	}
	/* the end: 0 or less, or no bit 7 */
	wr(p, gt_rnd() % 2 ? 0x80000000u | gt_rnd() : gt_rnd() & 0x7FFFFF7Fu);
	wr(p + 4, gt_rnd());
	wr(p + 8, gt_rnd());
	if (bad == CT_FAR_LIST)
		c->r[6] = 0xE3000000u - (gt_rnd() % 3) * 32;
	c->r[8] = k == CT_LIT ? 0 : gt_rnd() | 1u;
	if (k == CT_SHINE)
	{
		/* the highlights' table, by the strength's words; the half way
		 * direction so that some are past 309 */
		c->r[8] = GT_TAB & 0x1FFFFFFFu;
		if (bad == CT_FAR_TABLE)
			c->r[8] += 0x04000000u;
		for (i = 8; i < 11; i++)
			c->fr[i] = gt_float(900.0f);
		for (i = 12; i < 15; i++)
			c->fr[i] = gt_float(2.0f);
	}
}

static unsigned long ct_mid;

/* the emulated time the trap says it did the work of */
static unsigned long ct_spent;
static void ct_spend(u32 cycles) { ct_spent += cycles; }

static void strips_check(void)
{
	const pdc_patch_title_t *title = &pdc_patch_title_ct;
	gt_cpu_t c;
	int k, brk, took, bad;
	u32 j;

	gt_title = title;
	gt_other = (u8 *)malloc(GT_SPAN);
	gt_kept  = (u8 *)malloc(GT_SPAN);
	if (!gt_other || !gt_kept)
	{
		fails++;
		return;
	}
	memset(mem, 0, MEM_SIZE);
	program();
	CHECK(title->ready && title->ready());
	pdc_patch_manager_start(0, 1);
	CHECK(pdc_patch_manager_code());
	pdc_patch_sq = gt_q;
	pdc_patch_sq_send = gt_send;
	pdc_patch_spend = ct_spend;
	/* the table: the trap on, the routine's own first word off */
	{
		const pdc_patch_write_t *on, *off;
		size_t on_n = 0, off_n = 0;

		on  = title->code(1, &on_n);
		off = title->code(0, &off_n);
		CHECK(on && off && on_n == 1 && off_n == 1);
		CHECK(on[0].address == CT_STRIPS && on[0].bits == 16 && on[0].value == PDC_PATCH_TRAP);
		CHECK(off[0].address == CT_STRIPS && off[0].bits == 16 && off[0].value == ct_code[0]);
	}
	for (k = 0; k < GT_ROUTINES; k++)
	{
		for (bad = CT_ALL; bad <= CT_FAR_TABLE; bad++)
		{
			unsigned long mid = 0, ran = 0, said = 0;

			gt_seed = 0xC70000u + (u32)k * 977u + (u32)bad * 131u;
			for (j = 0; j < GT_CASES * 5; j++)
			{
				const unsigned long time = gt_time, spent = ct_spent;

				if (bad == CT_FAR_TABLE && k != CT_SHINE)
					break;
				ct_case(&c, k, bad);
				if (!gt_same(&c, CT_STRIPS, k, GT_WHOLE, &took))
				{
					printf("FAIL: %s, case %u (%d)\n", ct_names[k], j, bad);
					fails++;
				}
				gt_calls[k]++;
				gt_fell[k] += !took;
				mid += !took;
				/* (all of it done where all of it can be) */
				CHECK(took || bad != CT_ALL);
				if (took)
				{
					ran += gt_time - time;
					said += ct_spent - spent;
				}
			}
			CHECK(mid || bad == CT_ALL || j == 0);
			/* (the time it spends: the routine's, within 5 in a hundred) */
			CHECK(said * 20 >= ran * 19 && said * 20 <= ran * 21);
			ct_mid += mid;
		}
		/* each way of breaking the trap's result is found */
		for (brk = GT_BREAK_REG; brk < GT_BREAKS; brk++)
		{
			gt_seed = 0xC71000u + (u32)k * 31u + (u32)brk;
			ct_case(&c, k, CT_ALL);
			CHECK(!gt_same(&c, CT_STRIPS, k, brk, &took));
		}
		/* what the trap leaves whole: the routine goes on from its first
		 * instruction done, nothing written */
		for (j = 0; j < 7; j++)
		{
			Sh4Context x;

			gt_seed = 0xC72000u + (u32)k * 7u + j;
			ct_case(&c, k, CT_ALL);
			gt_to_x(&c, &x);
			switch (j)
			{
				case 0: x.r[4] += 0x04000000u; break;        /* the strips not in main memory */
				case 1: wr(GT_IN, 0); break;                 /* no vertices */
				case 2: wr(GT_IN, NJ_GEO_MAX + 1); break;    /* too many */
				case 3: x.r[6] = GT_OUT; break;              /* not to the store queues */
				case 4: pdc_patch_sq = NULL; break;          /* none (the MMU on) */
				case 5: x.fpscr.SZ = 1; break;
				case 6: x.fpscr.PR = 1; break;
			}
			memcpy(gt_kept, mem, GT_SPAN);
			gt_sq_now = &gt_sq_b;
			gt_sq_b.n = 0;
			CHECK(title->trap(0, CT_STRIPS, &x) == 1 && x.pc == CT_STRIPS + 2);
			CHECK(x.sr.T == (u32)(c.r[8] == 0) && gt_sq_b.n == 0 && !memcmp(gt_kept, mem, GT_SPAN));
			pdc_patch_sq = gt_q;
		}
		printf("ct_test: %s: %lu calls, %lu left to the game in the middle, the routine %lu instructions, %lu blocks sent\n",
				ct_names[k], gt_calls[k], gt_fell[k], gt_instr[k], gt_sends[k]);
	}
	CHECK(ct_mid);
	/* off: the routine's first instruction, and on */
	pdc_patch_manager_start(0, 0);
	{
		Sh4Context x;

		ct_case(&c, CT_LIT, CT_ALL);
		gt_to_x(&c, &x);
		CHECK(title->trap(0, CT_STRIPS, &x) == 1 && x.pc == CT_STRIPS + 2 && x.sr.T == 1);
		/* (another address is not the title's) */
		CHECK(title->trap(0, CT_STRIPS + 8, &x) == 0);
	}
	pdc_patch_sq = NULL;
	pdc_patch_sq_send = NULL;
	pdc_patch_spend = NULL;
	free(gt_other);
	free(gt_kept);
}

/* (with the disc's boot file: the routine above is its own, loaded at
 * 0x8C010000; katana_disc.sh) */
static int boot(const char *path)
{
	FILE *f = fopen(path, "rb");
	size_t i;
	int ok = f != NULL && !fseek(f, (long)(CT_STRIPS - 0x8C010000u), SEEK_SET);

	for (i = 0; ok && i < sizeof(ct_code) / 2; i++)
	{
		const int lo = fgetc(f), hi = fgetc(f);

		ok = lo != EOF && hi != EOF && (u16)(lo | hi << 8) == ct_code[i];
	}
	if (f)
		fclose(f);
	printf("ct_test boot: the strips' routine %s the disc's\n", ok ? "is" : "is NOT");
	return ok ? 0 : 1;
}

#if HOST_CPU == CPU_ARM
/* The core runs the SH4 with the host's FPSCR.DN set (sh4_core_regs.c):
 * a NaN is the one default NaN */
static void host_default_nan(void)
{
	unsigned long v;
	__asm__ __volatile__ ("fmrx %0, fpscr" : "=r"(v));
	v |= 0x02000000;
	__asm__ __volatile__ ("fmxr fpscr, %0" : : "r"(v));
}
#else
static void host_default_nan(void) { }
#endif

int main(int argc, char **argv)
{
	const pdc_patch_title_t *title = &pdc_patch_title_ct;

	host_default_nan();
	mem = (u8 *)malloc(MEM_SIZE);
	if (!mem)
		return 1;
	memset(mem, 0, MEM_SIZE);
	memset(&ip_meta, ' ', sizeof(ip_meta));
	memcpy(ip_meta.product_number, title->product, strlen(title->product));
	memcpy(ip_meta.product_version, title->version, strlen(title->version));
	if (argc == 3 && !strcmp(argv[1], "boot"))
		return boot(argv[2]);

	/* The title has what a title with a hook has to have, and its code
	 * table only once its program is there */
	CHECK(title->trap && title->settle && title->loaded && title->code && title->ready);
	CHECK(!title->ready());
	strips_check();

	free(mem);
	if (fails)
	{
		printf("ct_test: %d failed\n", fails);
		return 1;
	}
	printf("ct_test: ok\n");
	return 0;
}
