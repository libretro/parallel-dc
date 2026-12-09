#include <string.h>

#include "hle.h"
#include "hw/sh4/sh4_if.h"
#include "hw/sh4/sh4_mem.h"
#include "hw/sh4/sh4_opcode_list.h"
#include "patch/patch_manager.h"

/* HLE Emulation: docs/hle.md.
 *
 * The table. A routine is the bytes from its first instruction to the end
 * of its literal pool; the words listed in masked are the literals the
 * linker relocates (an address in the game), hashed as 0 and read from
 * the game's memory by the hook when it needs them. Every entry was
 * taken from the games named in docs/hle.md and is the same there byte
 * for byte, but for those words (tools/hle/hle_sigs.py makes the lines
 * from a game's boot file). */
static const pdc_hle_sig_t sigs[] =
{
	/* name      first   bytes  hash (lo, hi)              masked                          lib              hook          cycles */
	{"__divlu", 0x2008, 0xA8, 0x869D1439u, 0xB378A0F3u, {0xA0, 0xFFFF, 0xFFFF, 0xFFFF}, PDC_HLE_LIB_SHC, PDC_HLE_HOOK_DIVLU, 73},
	{"__divls", 0x2008, 0xB4, 0x10460F8Au, 0xF8868498u, {0xAC, 0xFFFF, 0xFFFF, 0xFFFF}, PDC_HLE_LIB_SHC, PDC_HLE_HOOK_DIVLS, 79},
	{"__modlu", 0x2008, 0xB8, 0x3DB07066u, 0x60FF8964u, {0xB0, 0xFFFF, 0xFFFF, 0xFFFF}, PDC_HLE_LIB_SHC, PDC_HLE_HOOK_MODLU, 76},
	{"__modls", 0x2008, 0xC8, 0xF44785C5u, 0x7C6B9723u, {0xC0, 0xFFFF, 0xFFFF, 0xFFFF}, PDC_HLE_LIB_SHC, PDC_HLE_HOOK_MODLS, 86},
	{"__divws", 0x600F, 0x50, 0xE571B30Cu, 0x35D97802u, {0x48, 0xFFFF, 0xFFFF, 0xFFFF}, PDC_HLE_LIB_SHC, PDC_HLE_HOOK_DIVWS, 31}
};
#define SIGS (sizeof(sigs) / sizeof(sigs[0]))

/* The versions a library's routines were taken from and checked against:
 * its version string's prefix in the game's memory, and the versions
 * after it. The SH C run-time has no string of its own: the Katana SDK's
 * Shinobi, which every program built with it links, stands for it. */
typedef struct hle_lib
{
	const char *prefix;
	const char *versions[8];
} hle_lib_t;

static const hle_lib_t libs[PDC_HLE_LIBS] =
{
	{"Shinobi Ver ", {"1.43", "1.62", "1.62zr", "1.68", "2.25", NULL}}
};

size_t pdc_hle_sigs(const pdc_hle_sig_t **out)
{
	*out = sigs;
	return SIGS;
}

void pdc_hle_hash(const u8 *code, const pdc_hle_sig_t *sig, u32 *lo, u32 *hi)
{
	/* FNV-1a twice, from two bases: 64 bits */
	u32 h_lo = 0x811C9DC5u, h_hi = 0x050C5D1Fu;
	u32 i;

	for (i = 0; i < sig->bytes; i++)
	{
		u32 k, b = code[i];

		for (k = 0; k < 4; k++)
			if (sig->masked[k] != 0xFFFF && i >= sig->masked[k] && i < (u32)sig->masked[k] + 4)
				b = 0;
		h_lo = (h_lo ^ b) * 0x01000193u;
		h_hi = (h_hi ^ b) * 0x01000193u;
	}
	*lo = h_lo;
	*hi = h_hi;
}

/* ---- the claims ---- */

static int hle_on;
/* the version each library was found at, by its index in libs[].versions
 * + 1; 0 not looked for yet, -1 looked for and not there (or another) */
static int lib_found[PDC_HLE_LIBS];

/* The routines claimed: their entries and hooks, until forgotten. Open
 * addressing by the address; full, nothing more is claimed. */
#define CLAIMS 1024u
static u32 claim_at[CLAIMS];
static u8  claim_sig[CLAIMS];  /* the routine's index in sigs[], CLAIM_NONE */
#define CLAIM_NONE 0xFFu
static u32 claims;

void pdc_hle_set(int on)
{
	hle_on = on != 0;
	pdc_hle_forget();
}

int pdc_hle_on(void)
{
	return hle_on;
}

void pdc_hle_forget(void)
{
	memset(lib_found, 0, sizeof(lib_found));
	memset(claim_at, 0, sizeof(claim_at));
	claims = 0;
}

/* main memory at an SH4 address as the MMU-less SH4 reaches it (P0, P1,
 * P2 and P3, area 3), or NULL */
static u8 *hle_ram(u32 a, u32 bytes)
{
	u8 *ram;

	if ((a & 0x1C000000u) != 0x0C000000u || (a >> 29) == 6 || (a >> 29) == 7)
		return NULL;
	ram = pdc_patch_ram(0x8C000000u);
	if (!ram || (a & RAM_MASK) + bytes > RAM_SIZE)
		return NULL;
	return ram + (a & RAM_MASK);
}

/* The library's version string in main memory: whether it is one of the
 * versions its routines were checked with */
static int lib_ok(unsigned lib)
{
	const hle_lib_t *l = &libs[lib];
	const u8 *ram, *p, *end;
	const size_t plen = strlen(l->prefix);

	if (lib_found[lib])
		return lib_found[lib] > 0;
	lib_found[lib] = -1;
	ram = pdc_patch_ram(0x8C000000u);
	if (!ram)
		return 0;
	end = ram + RAM_SIZE - 16;
	for (p = ram + 0x10000u; p < end - plen; p++)
	{
		p = (const u8 *)memchr(p, l->prefix[0], (size_t)(end - plen - p));
		if (!p)
			break;
		if (!memcmp(p, l->prefix, plen))
		{
			unsigned v;

			for (v = 0; v < 8 && l->versions[v]; v++)
			{
				const size_t vl = strlen(l->versions[v]);

				if (!memcmp(p + plen, l->versions[v], vl) && p[plen + vl] == ' ')
				{
					lib_found[lib] = (int)v + 1;
					return 1;
				}
			}
			/* (another version: not taken) */
			return 0;
		}
	}
	return 0;
}

static int claim_find(u32 pc)
{
	u32 i, k;

	for (k = 0, i = (pc >> 1) & (CLAIMS - 1); k < CLAIMS; k++, i = (i + 1) & (CLAIMS - 1))
	{
		if (claim_at[i] == pc)
			return (int)i;
		if (claim_at[i] == 0)
			return -1;
	}
	return -1;
}

/* What was claimed at pc is no longer (another program there, a title's
 * table): its trap, if still compiled, does the routine's first
 * instruction (pdc_hle_trap()) */
static void claim_drop(u32 pc)
{
	const int i = claim_find(pc);

	if (i >= 0)
		claim_sig[i] = CLAIM_NONE;
}

int pdc_hle_claim(u32 pc, u32 *bytes, u32 *cycles)
{
	const u8 *code;
	u32 s, i;
	u16 first;

	if (!hle_on || (pc & 1))
		return 0;
	code = hle_ram(pc, 2);
	if (!code)
		return 0;
	claim_drop(pc);
	first = (u16)(code[0] | code[1] << 8);
	for (s = 0; s < SIGS; s++)
	{
		u32 lo, hi;

		if (sigs[s].first != first || !hle_ram(pc, sigs[s].bytes))
			continue;
		pdc_hle_hash(code, &sigs[s], &lo, &hi);
		if (lo != sigs[s].hash_lo || hi != sigs[s].hash_hi || !lib_ok(sigs[s].lib))
			continue;
		/* (a title of the Patch Manager writes there: its own) */
		if (pdc_patch_manager_writes_in(pc, pc + sigs[s].bytes))
			return 0;
		i = (u32)claim_find(pc);
		if (i == (u32)-1)
		{
			if (claims >= CLAIMS / 2)
				return 0;
			for (i = (pc >> 1) & (CLAIMS - 1); claim_at[i] != 0; i = (i + 1) & (CLAIMS - 1))
				;
			claims++;
		}
		claim_at[i]  = pc;
		claim_sig[i] = (u8)s;
		*bytes  = sigs[s].bytes;
		*cycles = sigs[s].cycles;
		return 1;
	}
	return 0;
}

/* ---- the routines ----
 *
 * Each is the SH4's code instruction by instruction on the registers'
 * values, the status register's T, Q and M as the recompiler's own steps
 * leave them (shil_canonical.h's div1, the interpreter's rotcl, subc,
 * addc, div0s), the stack words its pushes leave below r15. */

typedef struct hle_cpu
{
	u32 r[16];
	u32 T, Q, M;
} hle_cpu_t;

static void op_rotcl(hle_cpu_t *c, unsigned n)
{
	const u32 t = c->r[n] >> 31;

	c->r[n] = (c->r[n] << 1) | c->T;
	c->T = t;
}

static void op_rotcr(hle_cpu_t *c, unsigned n)
{
	const u32 t = c->r[n] & 1;

	c->r[n] = (c->r[n] >> 1) | (c->T << 31);
	c->T = t;
}

/* div1 rm,rn */
static void op_div1(hle_cpu_t *c, unsigned m, unsigned n)
{
	const u32 qxm = c->Q ^ c->M;
	const u32 b = c->r[m];
	u32 a = c->r[n], old;

	c->Q = a >> 31;
	a = (a << 1) | c->T;
	old = a;
	a += qxm ? b : 0u - b;
	c->Q ^= c->M ^ (u32)(qxm ? a < old : a > old);
	c->T = !(c->Q ^ c->M);
	c->r[n] = a;
}

/* div0s rm,rn */
static void op_div0s(hle_cpu_t *c, unsigned m, unsigned n)
{
	c->Q = c->r[n] >> 31;
	c->M = c->r[m] >> 31;
	c->T = c->M ^ c->Q;
}

/* subc rm,rn */
static void op_subc(hle_cpu_t *c, unsigned m, unsigned n)
{
	const u32 tmp1 = c->r[n] - c->r[m], tmp0 = c->r[n];

	c->r[n] = tmp1 - c->T;
	c->T = tmp0 < tmp1 || tmp1 < c->r[n];
}

/* addc rm,rn */
static void op_addc(hle_cpu_t *c, unsigned m, unsigned n)
{
	const u32 tmp1 = c->r[n] + c->r[m], tmp0 = c->r[n];

	c->r[n] = tmp1 + c->T;
	c->T = tmp0 > tmp1 || tmp1 > c->r[n];
}

static void put32(u8 *p, u32 v)
{
	p[0] = (u8)v;
	p[1] = (u8)(v >> 8);
	p[2] = (u8)(v >> 16);
	p[3] = (u8)(v >> 24);
}

static u32 get32(const u8 *p)
{
	return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
}

/* The division by zero of every one of them: 0x44E (the run-time's
 * error number, the literal after the relocated word) to the error word
 * the relocated literal names */
static int err_word(u8 *ram, u32 mask, u32 entry, const pdc_hle_sig_t *sig, u32 *addr, u32 *value)
{
	const u32 at = entry + sig->masked[0];

	*addr  = get32(&ram[at & mask]);
	*value = get32(&ram[(at + 4) & mask]);
	return hle_ram(*addr, 4) != NULL;
}

static int run(const pdc_hle_sig_t *sig, u32 entry, Sh4Context *cpu, u8 *ram, u32 mask)
{
	hle_cpu_t c;
	u32 sp = cpu->r[15], i, ea = 0, ev = 0;

	/* the stack, four words below it at most, and the error word */
	if (!hle_ram(sp - 16, 16) || !err_word(ram, mask, entry, sig, &ea, &ev))
		return 0;
	memcpy(c.r, cpu->r, sizeof(c.r));
	c.T = cpu->sr.T;
	c.Q = cpu->sr.Q;
	c.M = cpu->sr.M;
	switch (sig->hook)
	{
		case PDC_HLE_HOOK_DIVLU:
			/* tst r0,r0; mov.l r2,@-r15; bt zero */
			c.T = c.r[0] == 0;
			put32(&ram[(sp - 4) & mask], c.r[2]);
			if (c.T)
			{
				c.r[1] = ev;
				c.r[0] = 0;
				put32(&ram[ea & mask], ev);
				break;
			}
			/* mov #0,r2; div0u; (rotcl r1; div1 r0,r2) x32; rotcl r1;
			 * mov r1,r0 */
			c.r[2] = 0;
			c.Q = c.M = c.T = 0;
			for (i = 0; i < 32; i++)
			{
				op_rotcl(&c, 1);
				op_div1(&c, 0, 2);
			}
			op_rotcl(&c, 1);
			c.r[0] = c.r[1];
			break;
		case PDC_HLE_HOOK_DIVLS:
			/* tst r0,r0; mov.l r2,@-r15; bt zero; mov.l r3,@-r15 */
			c.T = c.r[0] == 0;
			put32(&ram[(sp - 4) & mask], c.r[2]);
			if (c.T)
			{
				c.r[1] = ea;
				c.r[2] = ev;
				c.r[0] = 0;
				put32(&ram[ea & mask], ev);
				break;
			}
			put32(&ram[(sp - 8) & mask], c.r[3]);
			/* mov #0,r2; div0s r2,r1; subc r3,r3; subc r2,r1;
			 * div0s r0,r3; (rotcl r1; div1 r0,r3) x32; rotcl r1;
			 * addc r2,r1; mov r1,r0; mov.l @r15+,r3 */
			c.r[2] = 0;
			op_div0s(&c, 2, 1);
			op_subc(&c, 3, 3);
			op_subc(&c, 2, 1);
			op_div0s(&c, 0, 3);
			for (i = 0; i < 32; i++)
			{
				op_rotcl(&c, 1);
				op_div1(&c, 0, 3);
			}
			op_rotcl(&c, 1);
			op_addc(&c, 2, 1);
			c.r[0] = c.r[1];
			c.r[3] = cpu->r[3];
			break;
		case PDC_HLE_HOOK_MODLU:
			/* tst r0,r0; bt zero */
			c.T = c.r[0] == 0;
			if (c.T)
			{
				/* mov.l r2,@-r15 ... */
				put32(&ram[(sp - 4) & mask], c.r[2]);
				c.r[1] = ea;
				c.r[0] = 0;
				put32(&ram[ea & mask], ev);
				break;
			}
			/* mov.l r3,@-r15; mov #0,r3; mov.l r4,@-r15; mov r0,r4; div0u;
			 * (rotcl r1; div1 r4,r3) x32; bf add; mov r3,r0 / add: add r3,r0 */
			put32(&ram[(sp - 4) & mask], c.r[3]);
			put32(&ram[(sp - 8) & mask], c.r[4]);
			c.r[3] = 0;
			c.r[4] = c.r[0];
			c.Q = c.M = c.T = 0;
			for (i = 0; i < 32; i++)
			{
				op_rotcl(&c, 1);
				op_div1(&c, 4, 3);
			}
			if (c.T)
				c.r[0] = c.r[3];
			else
				c.r[0] += c.r[3];
			c.r[3] = cpu->r[3];
			c.r[4] = cpu->r[4];
			break;
		case PDC_HLE_HOOK_MODLS:
			/* tst r0,r0; mov.l r2,@-r15; bt zero */
			c.T = c.r[0] == 0;
			put32(&ram[(sp - 4) & mask], c.r[2]);
			if (c.T)
			{
				c.r[1] = ea;
				c.r[2] = ev;
				c.r[0] = 0;
				put32(&ram[ea & mask], ev);
				break;
			}
			/* mov.l r3,@-r15; mov #0,r2; mov.l r4,@-r15; div0s r2,r1;
			 * movt r4; subc r3,r3; subc r2,r1; div0s r0,r3;
			 * (rotcl r1; div1 r0,r3) x32; div0s r2,r3; movt r2;
			 * xor r4,r2; rotcr r2; bf skip; div0s r0,r3; shar r3;
			 * div1 r0,r3; skip: add r4,r3; mov r3,r0 */
			put32(&ram[(sp - 8) & mask], c.r[3]);
			c.r[2] = 0;
			put32(&ram[(sp - 12) & mask], c.r[4]);
			op_div0s(&c, 2, 1);
			c.r[4] = c.T;
			op_subc(&c, 3, 3);
			op_subc(&c, 2, 1);
			op_div0s(&c, 0, 3);
			for (i = 0; i < 32; i++)
			{
				op_rotcl(&c, 1);
				op_div1(&c, 0, 3);
			}
			op_div0s(&c, 2, 3);
			c.r[2] = c.T;
			c.r[2] ^= c.r[4];
			op_rotcr(&c, 2);
			if (c.T)
			{
				op_div0s(&c, 0, 3);
				c.T = c.r[3] & 1;
				c.r[3] = (u32)((s32)c.r[3] >> 1);
				op_div1(&c, 0, 3);
			}
			c.r[3] += c.r[4];
			c.r[0] = c.r[3];
			c.r[4] = cpu->r[4];
			c.r[3] = cpu->r[3];
			break;
		case PDC_HLE_HOOK_DIVWS:
			/* exts.w r0,r0; tst r0,r0; bt.s zero; mov.l r2,@-r15 */
			c.r[0] = (u32)(s32)(s16)c.r[0];
			c.T = c.r[0] == 0;
			put32(&ram[(sp - 4) & mask], c.r[2]);
			if (c.T)
			{
				c.r[2] = ea;
				c.r[1] = ev;
				put32(&ram[ea & mask], ev);
				break;
			}
			/* exts.w r1,r1; mov #0,r2; div0s r2,r1; subc r2,r1; shll16 r0;
			 * div0s r0,r1; (div1 r0,r1) x16; exts.w r1,r0; rotcl r0;
			 * addc r2,r0 */
			c.r[1] = (u32)(s32)(s16)c.r[1];
			c.r[2] = 0;
			op_div0s(&c, 2, 1);
			op_subc(&c, 2, 1);
			c.r[0] <<= 16;
			op_div0s(&c, 0, 1);
			for (i = 0; i < 16; i++)
				op_div1(&c, 0, 1);
			c.r[0] = (u32)(s32)(s16)c.r[1];
			op_rotcl(&c, 0);
			op_addc(&c, 2, 0);
			break;
		default:
			return 0;
	}
	/* mov.l @r15+,r2 in the delay slot of every return */
	c.r[2] = cpu->r[2];
	memcpy(cpu->r, c.r, sizeof(c.r));
	cpu->sr.T = c.T;
	cpu->sr.Q = c.Q;
	cpu->sr.M = c.M;
	cpu->pc = cpu->pr;
	return 1;
}

int pdc_hle_run(unsigned hook, u32 entry, Sh4Context *cpu, u8 *ram, u32 mask)
{
	u32 s;

	for (s = 0; s < SIGS; s++)
		if (sigs[s].hook == hook)
			return run(&sigs[s], entry, cpu, ram, mask);
	return 0;
}

int pdc_hle_trap(u32 pc, Sh4Context *cpu)
{
	const int i = claim_find(pc);
	u8 *ram;
	u16 op;

	/* (not claimed, or no longer: a trap of ours is never in memory, so
	 * the trap opcode there is somebody else's) */
	op = ReadMem16_nommu(pc);
	if ((i < 0 || claim_sig[i] == CLAIM_NONE) && op == PDC_PATCH_TRAP)
		return 0;
	ram = pdc_patch_ram(0x8C000000u);
	if (i >= 0 && claim_sig[i] != CLAIM_NONE && hle_on && ram
			&& run(&sigs[claim_sig[i]], pc, cpu, ram, RAM_SIZE - 1))
		return 1;
	/* Not taken (or the option turned off since): the routine's first
	 * instruction, as the interpreter does it, and the SH4 goes on with
	 * the rest. (The table has no routine whose first instruction is a
	 * branch or reads the PC.) */
	cpu->pc = pc + 2;
	OpPtr[op](op);
	return 1;
}
