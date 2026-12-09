/* HLE Emulation (core/hle/), by itself: each routine of its table is put
 * together here from its instructions (an assembler of the few the
 * routines use), and has to be what the table knows by its hash; then
 * the routine is run by a small SH4 of the test's own, written from the
 * processor's manual, and by the hook, from the same registers and
 * memory, and the two compared: every register, T, Q, M, the stack words
 * and the error word, over edge and random operands. The claims are
 * checked too: a routine is claimed with its library's version in memory
 * and not without it, nor with another version, nor with a byte of it
 * changed, nor where a Patch Manager title writes.
 * (sh tools/hle/hle_run.sh) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "hle/hle.h"
#include "hw/sh4/sh4_if.h"
#include "hw/sh4/sh4_opcode_list.h"
#include "patch/patch_manager.h"

/* ---- what the core gives hle.c ---- */

#define MEM_SIZE (16u * 1024u * 1024u)
static u8 *mem;
unsigned RAM_SIZE = MEM_SIZE, RAM_MASK = MEM_SIZE - 1;
OpCallFP *OpPtr[0x10000];
static int title_writes;
static unsigned fallbacks;

/* the interpreter's handler of the routines' first instruction (tst, or
 * exts.w), as pdc_hle_trap() does it for a call it leaves to the game */
static void fallback_op(u32 op)
{
	(void)op;
	fallbacks++;
}

u8 *pdc_patch_ram(u32 address)
{
	return &mem[address & (MEM_SIZE - 1)];
}

int pdc_patch_manager_writes_in(u32 lo, u32 hi)
{
	(void)lo;
	(void)hi;
	return title_writes;
}

u16 DYNACALL _vmem_ReadMem16(u32 a)
{
	return (u16)(mem[a & (MEM_SIZE - 1)] | mem[(a + 1) & (MEM_SIZE - 1)] << 8);
}

/* ---- an assembler ---- */

typedef struct asm_t
{
	u16 w[160];
	unsigned n;
	int label[8];
	unsigned fix_at[8], fix_label[8], fixes;
	unsigned lit_at[4], lits;   /* mov.l @(disp,pc) of literal k */
	u32 lit[4];
} asm_t;

static void E(asm_t *a, u32 w) { a->w[a->n++] = (u16)w; }
static void L(asm_t *a, unsigned l) { a->label[l] = (int)a->n; }
/* bt/bf/bt.s to a label */
static void B(asm_t *a, u32 op, unsigned l) { a->fix_at[a->fixes] = a->n; a->fix_label[a->fixes++] = l; E(a, op); }
/* mov.l @(disp,pc),Rn of literal k */
static void LIT(asm_t *a, unsigned n, unsigned k) { a->lit_at[k] = a->n; E(a, 0xD000u | n << 8); }

#define TST(m, n)    (0x2008u | (n) << 8 | (m) << 4)
#define PUSH(m)      (0x2F06u | (m) << 4)
#define POP(n)       (0x60F6u | (n) << 8)
#define BT           0x8900u
#define BF           0x8B00u
#define BTS          0x8D00u
#define MOVI(i, n)   (0xE000u | (n) << 8 | ((i) & 0xFF))
#define DIV0U        0x0019u
#define DIV0S(m, n)  (0x2007u | (n) << 8 | (m) << 4)
#define DIV1(m, n)   (0x3004u | (n) << 8 | (m) << 4)
#define ROTCL(n)     (0x4024u | (n) << 8)
#define ROTCR(n)     (0x4025u | (n) << 8)
#define MOV(m, n)    (0x6003u | (n) << 8 | (m) << 4)
#define RTS          0x000Bu
#define NOP          0x0009u
#define STL(m, n)    (0x2002u | (n) << 8 | (m) << 4)
#define EXTSW(m, n)  (0x600Fu | (n) << 8 | (m) << 4)
#define SUBC(m, n)   (0x300Au | (n) << 8 | (m) << 4)
#define ADDC(m, n)   (0x300Eu | (n) << 8 | (m) << 4)
#define ADD(m, n)    (0x300Cu | (n) << 8 | (m) << 4)
#define SHLL16(n)    (0x4028u | (n) << 8)
#define MOVT(n)      (0x0029u | (n) << 8)
#define XOR(m, n)    (0x200Au | (n) << 8 | (m) << 4)
#define SHAR(n)      (0x4021u | (n) << 8)

/* the literals after the code, from a word boundary (a nop before them
 * where the code ends half way), and every displacement filled in; the
 * bytes into out, how many returned */
static unsigned finish(asm_t *a, u8 *out)
{
	unsigned i, base;

	for (i = 0; i < a->fixes; i++)
	{
		const int d = (a->label[a->fix_label[i]] - (int)a->fix_at[i] - 2);

		a->w[a->fix_at[i]] |= (u16)(d & 0xFF);
	}
	if (a->n & 1)
		E(a, NOP);
	base = a->n;
	for (i = 0; i < a->lits; i++)
	{
		const unsigned at = a->lit_at[i];
		const unsigned to = base + 2 * i;     /* in halfwords */

		a->w[at] |= (u16)((to * 2 - ((at * 2) & ~3u) - 4) / 4);
		E(a, a->lit[i] & 0xFFFF);
		E(a, a->lit[i] >> 16);
	}
	for (i = 0; i < a->n; i++)
	{
		out[2 * i] = (u8)a->w[i];
		out[2 * i + 1] = (u8)(a->w[i] >> 8);
	}
	return 2 * a->n;
}

/* The run-time's error word: an address, relocated in a game */
#define ERRNO_AT 0x8C2AE140u

static void lits(asm_t *a)
{
	a->lits = 2;
	a->lit[0] = ERRNO_AT;
	a->lit[1] = 0x44E;
}

static unsigned build(unsigned hook, u8 *out)
{
	asm_t a;
	unsigned i;

	memset(&a, 0, sizeof(a));
	lits(&a);
	switch (hook)
	{
		case PDC_HLE_HOOK_DIVLU:
			E(&a, TST(0, 0)); E(&a, PUSH(2)); B(&a, BT, 0);
			E(&a, MOVI(0, 2)); E(&a, DIV0U);
			for (i = 0; i < 32; i++) { E(&a, ROTCL(1)); E(&a, DIV1(0, 2)); }
			E(&a, ROTCL(1)); E(&a, MOV(1, 0)); E(&a, RTS); E(&a, POP(2));
			L(&a, 0); LIT(&a, 2, 0); LIT(&a, 1, 1); E(&a, MOVI(0, 0)); E(&a, STL(1, 2));
			E(&a, RTS); E(&a, POP(2));
			break;
		case PDC_HLE_HOOK_DIVLS:
			E(&a, TST(0, 0)); E(&a, PUSH(2)); B(&a, BT, 0); E(&a, PUSH(3));
			E(&a, MOVI(0, 2)); E(&a, DIV0S(2, 1)); E(&a, SUBC(3, 3)); E(&a, SUBC(2, 1)); E(&a, DIV0S(0, 3));
			for (i = 0; i < 32; i++) { E(&a, ROTCL(1)); E(&a, DIV1(0, 3)); }
			E(&a, ROTCL(1)); E(&a, ADDC(2, 1)); E(&a, MOV(1, 0)); E(&a, POP(3)); E(&a, RTS); E(&a, POP(2));
			L(&a, 0); LIT(&a, 1, 0); LIT(&a, 2, 1); E(&a, MOVI(0, 0)); E(&a, STL(2, 1));
			E(&a, RTS); E(&a, POP(2));
			break;
		case PDC_HLE_HOOK_MODLU:
			E(&a, TST(0, 0)); B(&a, BT, 0); E(&a, PUSH(3)); E(&a, MOVI(0, 3)); E(&a, PUSH(4)); E(&a, MOV(0, 4));
			E(&a, DIV0U);
			for (i = 0; i < 32; i++) { E(&a, ROTCL(1)); E(&a, DIV1(4, 3)); }
			B(&a, BF, 1); E(&a, MOV(3, 0)); E(&a, POP(4)); E(&a, RTS); E(&a, POP(3));
			L(&a, 1); E(&a, ADD(3, 0)); E(&a, POP(4)); E(&a, RTS); E(&a, POP(3));
			L(&a, 0); E(&a, PUSH(2)); LIT(&a, 1, 0); LIT(&a, 2, 1); E(&a, MOVI(0, 0)); E(&a, STL(2, 1));
			E(&a, RTS); E(&a, POP(2));
			break;
		case PDC_HLE_HOOK_MODLS:
			E(&a, TST(0, 0)); E(&a, PUSH(2)); B(&a, BT, 0); E(&a, PUSH(3)); E(&a, MOVI(0, 2)); E(&a, PUSH(4));
			E(&a, DIV0S(2, 1)); E(&a, MOVT(4)); E(&a, SUBC(3, 3)); E(&a, SUBC(2, 1)); E(&a, DIV0S(0, 3));
			for (i = 0; i < 32; i++) { E(&a, ROTCL(1)); E(&a, DIV1(0, 3)); }
			E(&a, DIV0S(2, 3)); E(&a, MOVT(2)); E(&a, XOR(4, 2)); E(&a, ROTCR(2)); B(&a, BF, 1);
			E(&a, DIV0S(0, 3)); E(&a, SHAR(3)); E(&a, DIV1(0, 3));
			L(&a, 1); E(&a, ADD(4, 3)); E(&a, MOV(3, 0)); E(&a, POP(4)); E(&a, POP(3)); E(&a, RTS); E(&a, POP(2));
			L(&a, 0); LIT(&a, 1, 0); LIT(&a, 2, 1); E(&a, MOVI(0, 0)); E(&a, STL(2, 1));
			E(&a, RTS); E(&a, POP(2));
			break;
		case PDC_HLE_HOOK_DIVWS:
			E(&a, EXTSW(0, 0)); E(&a, TST(0, 0)); B(&a, BTS, 0); E(&a, PUSH(2));
			E(&a, EXTSW(1, 1)); E(&a, MOVI(0, 2)); E(&a, DIV0S(2, 1)); E(&a, SUBC(2, 1)); E(&a, SHLL16(0)); E(&a, DIV0S(0, 1));
			for (i = 0; i < 16; i++) E(&a, DIV1(0, 1));
			E(&a, EXTSW(1, 0)); E(&a, ROTCL(0)); E(&a, ADDC(2, 0)); E(&a, RTS); E(&a, POP(2));
			L(&a, 0); LIT(&a, 2, 0); LIT(&a, 1, 1); E(&a, STL(1, 2)); E(&a, RTS); E(&a, POP(2));
			break;
	}
	return finish(&a, out);
}

/* ---- an SH4, from the manual: the instructions above ---- */

typedef struct mini
{
	u32 r[16], pc, pr, T, Q, M;
} mini_t;

static u32 rd32(u32 a) { const u8 *p = &mem[a & (MEM_SIZE - 1)]; return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static void wr32(u32 a, u32 v) { u8 *p = &mem[a & (MEM_SIZE - 1)]; p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }

/* one instruction at c->pc; the delay slot's for a branch with one. 0 at
 * an instruction it does not know */
static unsigned steps;
static int step(mini_t *c, int *returned)
{
	const u32 pc = c->pc;
	const u32 op = _vmem_ReadMem16(pc);
	const u32 n = (op >> 8) & 15, m = (op >> 4) & 15;
	u32 t;

	c->pc = pc + 2;
	steps++;
	if ((op & 0xF00F) == 0x2008) c->T = (c->r[n] & c->r[m]) == 0;
	else if ((op & 0xF00F) == 0x2006) { c->r[n] -= 4; wr32(c->r[n], c->r[m]); }
	else if ((op & 0xF00F) == 0x6006) { t = rd32(c->r[m]); if (n != m) c->r[m] += 4; c->r[n] = t; }
	else if ((op & 0xF00F) == 0x2002) wr32(c->r[n], c->r[m]);
	else if ((op & 0xF000) == 0xE000) c->r[n] = (u32)(s32)(s8)(op & 0xFF);
	else if ((op & 0xF000) == 0xD000) c->r[n] = rd32((pc & ~3u) + 4 + (op & 0xFF) * 4);
	else if (op == 0x0019) c->Q = c->M = c->T = 0;
	else if ((op & 0xF00F) == 0x2007) { c->Q = c->r[n] >> 31; c->M = c->r[m] >> 31; c->T = c->Q ^ c->M; }
	else if ((op & 0xF00F) == 0x3004)
	{
		/* the manual's: Q's old value, the shift, then by Q and M */
		const u32 old_q = c->Q, rm = c->r[m];
		u32 tmp0, tmp1;

		c->Q = c->r[n] >> 31;
		c->r[n] = (c->r[n] << 1) | c->T;
		tmp0 = c->r[n];
		if (old_q == c->M)
		{
			c->r[n] -= rm;
			tmp1 = c->r[n] > tmp0;
		}
		else
		{
			c->r[n] += rm;
			tmp1 = c->r[n] < tmp0;
		}
		c->Q = c->M == 0 ? c->Q ^ tmp1 : !(c->Q ^ tmp1);
		c->T = c->Q == c->M;
	}
	else if ((op & 0xF0FF) == 0x4024) { t = c->r[n] >> 31; c->r[n] = c->r[n] << 1 | c->T; c->T = t; }
	else if ((op & 0xF0FF) == 0x4025) { t = c->r[n] & 1; c->r[n] = c->r[n] >> 1 | c->T << 31; c->T = t; }
	else if ((op & 0xF00F) == 0x6003) c->r[n] = c->r[m];
	else if ((op & 0xF00F) == 0x600F) c->r[n] = (u32)(s32)(s16)c->r[m];
	else if ((op & 0xF00F) == 0x300A)
	{
		const u64 d = (u64)c->r[n] - c->r[m] - c->T;

		c->r[n] = (u32)d;
		c->T = (u32)(d >> 32) & 1;
	}
	else if ((op & 0xF00F) == 0x300E)
	{
		const u64 s = (u64)c->r[n] + c->r[m] + c->T;

		c->r[n] = (u32)s;
		c->T = (u32)(s >> 32);
	}
	else if ((op & 0xF00F) == 0x300C) c->r[n] += c->r[m];
	else if ((op & 0xF0FF) == 0x4028) c->r[n] <<= 16;
	else if ((op & 0xF0FF) == 0x0029) c->r[n] = c->T;
	else if ((op & 0xF00F) == 0x200A) c->r[n] ^= c->r[m];
	else if ((op & 0xF0FF) == 0x4021) { c->T = c->r[n] & 1; c->r[n] = (u32)((s32)c->r[n] >> 1); }
	else if (op == 0x0009) ;
	else if ((op & 0xFF00) == 0x8900 || (op & 0xFF00) == 0x8B00)
	{
		if (c->T == ((op & 0xFF00) == 0x8900))
			c->pc = pc + 4 + 2 * (u32)(s32)(s8)(op & 0xFF);
	}
	else if ((op & 0xFF00) == 0x8D00)
	{
		const u32 to = pc + 4 + 2 * (u32)(s32)(s8)(op & 0xFF), taken = c->T;

		if (!step(c, returned))
			return 0;
		if (taken)
			c->pc = to;
	}
	else if (op == 0x000B)
	{
		if (!step(c, returned))
			return 0;
		c->pc = c->pr;
		*returned = 1;
	}
	else
		return 0;
	return 1;
}

/* ---- the checks ---- */

static unsigned failures;

#define CODE_AT  0x8C010100u
#define STACK_AT 0x8CFF0000u
#define RETURN_TO 0x8C020000u

static u32 rnd_state = 12345;
static u32 rnd(void)
{
	rnd_state = rnd_state * 1103515245u + 12345u;
	return (rnd_state >> 16) | ((rnd_state * 1103515245u + 12345u) & 0xFFFF0000u);
}

/* both runs from the same registers; what differs is printed */
static void compare(const pdc_hle_sig_t *sig, u32 r0, u32 r1, u32 sr_bits)
{
	static u8 stack_a[32], stack_b[32];
	mini_t c;
	Sh4Context h;
	u32 i, err_a, err_b;
	int returned = 0, k;
	const char *bad = NULL;

	memset(&c, 0, sizeof(c));
	for (i = 0; i < 16; i++)
		c.r[i] = rnd();
	c.r[0] = r0;
	c.r[1] = r1;
	c.r[15] = STACK_AT;
	c.pr = RETURN_TO;
	c.pc = CODE_AT;
	c.T = sr_bits & 1;
	c.Q = (sr_bits >> 1) & 1;
	c.M = (sr_bits >> 2) & 1;
	memset(&h, 0, sizeof(h));
	for (i = 0; i < 16; i++)
		h.r[i] = c.r[i];
	h.pr = c.pr;
	h.sr.T = c.T;
	h.sr.Q = c.Q;
	h.sr.M = c.M;

	/* the SH4 */
	memset(&mem[(STACK_AT - 32) & (MEM_SIZE - 1)], 0xA5, 32);
	wr32(ERRNO_AT, 0);
	steps = 0;
	for (k = 0; k < 1000 && !returned; k++)
		if (!step(&c, &returned))
		{
			printf("hle_test: %s: the test's SH4 does not know %04x\n", sig->name, (unsigned)_vmem_ReadMem16(c.pc - 2));
			failures++;
			return;
		}
	memcpy(stack_a, &mem[(STACK_AT - 32) & (MEM_SIZE - 1)], 32);
	err_a = rd32(ERRNO_AT);
	/* the hook */
	memset(&mem[(STACK_AT - 32) & (MEM_SIZE - 1)], 0xA5, 32);
	wr32(ERRNO_AT, 0);
	if (!pdc_hle_run(sig->hook, CODE_AT, &h, mem, MEM_SIZE - 1))
		bad = "not taken";
	memcpy(stack_b, &mem[(STACK_AT - 32) & (MEM_SIZE - 1)], 32);
	err_b = rd32(ERRNO_AT);
	for (i = 0; i < 16 && !bad; i++)
		if (c.r[i] != h.r[i])
			bad = "a register";
	if (!bad && (c.T != h.sr.T || c.Q != h.sr.Q || c.M != h.sr.M))
		bad = "T, Q or M";
	if (!bad && h.pc != c.pc)
		bad = "the return";
	if (!bad && memcmp(stack_a, stack_b, 32))
		bad = "the stack";
	if (!bad && err_a != err_b)
		bad = "the error word";
	/* (the time the block is charged: the usual path's instructions; a
	 * remainder's fix-up step is three more, a division by 0 fewer) */
	if (!bad && (sig->hook == PDC_HLE_HOOK_DIVWS ? (r0 & 0xFFFF) != 0 : r0 != 0)
			&& steps != sig->cycles && !(sig->hook == PDC_HLE_HOOK_MODLS && steps == sig->cycles + 3u))
		bad = "the count of instructions";
	if (bad)
	{
		if (failures < 20)
			printf("hle_test: %s %08x, %08x (T Q M %u): %s differs\n", sig->name, (unsigned)r0, (unsigned)r1, (unsigned)sr_bits, bad);
		failures++;
	}
}

static void put_version(const char *v)
{
	char s[64];

	sprintf(s, "Shinobi Ver %s Build:Mar 02 2000 14:42:43", v);
	memcpy(&mem[0x00300000], s, strlen(s) + 1);
}

int main(void)
{
	static const u32 edge[] = { 0, 1, 2, 3, 7, 0x7FFF, 0x8000, 0xFFFF, 0x10000, 0x7FFFFFFF,
		0x80000000u, 0x80000001u, 0xFFFFFFFFu, 0xFFFFFFFEu, 0x12345678u, 0xFFFF8000u, 100, 10 };
	const pdc_hle_sig_t *sigs;
	const size_t count = pdc_hle_sigs(&sigs);
	size_t s;
	u32 i, j, f, bytes, cyc;
	unsigned runs = 0;

	mem = (u8 *)calloc(MEM_SIZE, 1);
	if (!mem)
		return 1;
	for (s = 0; s < count; s++)
	{
		u8 code[400];
		const unsigned n = build(sigs[s].hook, code);
		u32 lo, hi;

		/* the routine as the games have it */
		pdc_hle_hash(code, &sigs[s], &lo, &hi);
		if (n != sigs[s].bytes || lo != sigs[s].hash_lo || hi != sigs[s].hash_hi)
		{
			printf("hle_test: %s: put together, %u bytes, hash %08x %08x; the table has %u, %08x %08x\n",
					sigs[s].name, n, (unsigned)lo, (unsigned)hi, (unsigned)sigs[s].bytes,
					(unsigned)sigs[s].hash_lo, (unsigned)sigs[s].hash_hi);
			failures++;
			continue;
		}
		memset(&mem[CODE_AT & (MEM_SIZE - 1)], 0, 0x400);
		memcpy(&mem[CODE_AT & (MEM_SIZE - 1)], code, n);

		/* the claims */
		memset(&mem[0x00300000], 0, 64);
		pdc_hle_set(1);
		if (pdc_hle_claim(CODE_AT, &bytes, &cyc))
			printf("hle_test: %s claimed with no version string\n", sigs[s].name), failures++;
		put_version("1.55");
		pdc_hle_forget();
		if (pdc_hle_claim(CODE_AT, &bytes, &cyc))
			printf("hle_test: %s claimed with another version\n", sigs[s].name), failures++;
		put_version("1.68");
		pdc_hle_forget();
		if (!pdc_hle_claim(CODE_AT, &bytes, &cyc) || bytes != sigs[s].bytes)
			printf("hle_test: %s not claimed\n", sigs[s].name), failures++;
		pdc_hle_set(0);
		if (pdc_hle_claim(CODE_AT, &bytes, &cyc))
			printf("hle_test: %s claimed with the option off\n", sigs[s].name), failures++;
		pdc_hle_set(1);
		title_writes = 1;
		if (pdc_hle_claim(CODE_AT, &bytes, &cyc))
			printf("hle_test: %s claimed where a title writes\n", sigs[s].name), failures++;
		title_writes = 0;
		/* a relocated word is the game's own; any other byte is not */
		mem[(CODE_AT + sigs[s].masked[0]) & (MEM_SIZE - 1)] ^= 0x40;
		mem[(CODE_AT + 2) & (MEM_SIZE - 1)] ^= 0x01;
		pdc_hle_forget();
		if (pdc_hle_claim(CODE_AT, &bytes, &cyc))
			printf("hle_test: %s claimed with a byte changed\n", sigs[s].name), failures++;
		mem[(CODE_AT + 2) & (MEM_SIZE - 1)] ^= 0x01;
		if (!pdc_hle_claim(CODE_AT, &bytes, &cyc))
			printf("hle_test: %s not claimed with its relocated word another\n", sigs[s].name), failures++;
		mem[(CODE_AT + sigs[s].masked[0]) & (MEM_SIZE - 1)] ^= 0x40;
		wr32(CODE_AT + sigs[s].masked[0], ERRNO_AT);

		/* the trap: the hook while claimed; the routine's first instruction
		 * once the code there is another (its block still compiled); and
		 * a trap opcode in memory nobody's */
		{
			Sh4Context t;
			const u16 first = (u16)(code[0] | code[1] << 8);

			memset(&t, 0, sizeof(t));
			t.r[0] = 7;
			t.r[1] = 100;
			t.r[15] = STACK_AT;
			t.pr = RETURN_TO;
			OpPtr[first] = fallback_op;
			fallbacks = 0;
			pdc_hle_forget();
			if (!pdc_hle_claim(CODE_AT, &bytes, &cyc) || !pdc_hle_trap(CODE_AT, &t) || t.pc != RETURN_TO || fallbacks)
				printf("hle_test: %s: the trap did not run the hook\n", sigs[s].name), failures++;
			mem[(CODE_AT + 2) & (MEM_SIZE - 1)] ^= 0x01;
			if (pdc_hle_claim(CODE_AT, &bytes, &cyc) || !pdc_hle_trap(CODE_AT, &t) || t.pc != CODE_AT + 2 || fallbacks != 1)
				printf("hle_test: %s: the trap of code no longer the routine's not left to the game\n", sigs[s].name), failures++;
			mem[(CODE_AT + 2) & (MEM_SIZE - 1)] ^= 0x01;
			mem[CODE_AT & (MEM_SIZE - 1)] = (u8)PDC_PATCH_TRAP;
			mem[(CODE_AT + 1) & (MEM_SIZE - 1)] = (u8)(PDC_PATCH_TRAP >> 8);
			pdc_hle_forget();
			if (pdc_hle_trap(CODE_AT, &t))
				printf("hle_test: %s: a trap opcode in memory taken\n", sigs[s].name), failures++;
			memcpy(&mem[CODE_AT & (MEM_SIZE - 1)], code, 2);
			OpPtr[first] = NULL;
			pdc_hle_forget();
		}

		/* the work, against the test's SH4 */
		for (f = 0; f < 8; f++)
			for (i = 0; i < sizeof(edge) / sizeof(edge[0]); i++)
				for (j = 0; j < sizeof(edge) / sizeof(edge[0]); j++, runs++)
					compare(&sigs[s], edge[i], edge[j], f);
		for (i = 0; i < 20000; i++, runs++)
			compare(&sigs[s], (i & 3) == 0 ? rnd() >> (rnd() & 31) : rnd(), rnd() >> ((i & 1) ? 0 : rnd() & 31), rnd() & 7);
	}
	if (failures)
	{
		printf("hle_test: %u of %u failed\n", failures, runs);
		return 1;
	}
	printf("hle_test: %u routines, %u runs, each the same as the test's SH4; the claims as they should be\n", (unsigned)count, runs);
	free(mem);
	return 0;
}
