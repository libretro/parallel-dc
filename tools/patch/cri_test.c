/* The titles whose files CRI's library reads, MK-51035 and T3601N
 * (core/patch/patch_cri.c, patch_ct.c, patch_doa2.c), with no disc: a
 * load as the games' own code does it (cri_code.h, run by the small SH4
 * below, with a drive of the test's own that answers a vertical blank
 * later) against the same load with Fast I/O Enhancements' traps, from
 * the same memory. Every word of memory after the two is the same, but
 * for the stack below the call and the traps' own words. Then: what must
 * stay the drive's stays there (streams, the reads a game goes on
 * beside, every setting and disc without the option), a load goes past a
 * stream's request under way and leaves it alone, a load the image
 * cannot give is the drive's, and one cut short between two steps (a
 * state saved there, loaded with the option off) ends as it should. And
 * MK-51035's textures given back.
 * (sh tools/patch/cri_run.sh) */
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
#include "cri_code.h"

ip_meta_t ip_meta;

#define MEM_SIZE (16u * 1024u * 1024u)
static u8 *mem, *kept;
static u8 *at(u32 a) { return &mem[a & (MEM_SIZE - 1u)]; }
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
unsigned RAM_SIZE = MEM_SIZE, VRAM_SIZE = 8u * 1024u * 1024u;
VArray2 vram, aica_ram;

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #c, game ? game->product : ""); fails++; } } while (0)

static u32 rd(u32 a) { return _vmem_ReadMem32(a); }
static u32 rd16(u32 a) { return _vmem_ReadMem16(a); }
static void wr(u32 a, u32 v) { _vmem_WriteMem32(a, v); }
static void wr16(u32 a, u32 v) { _vmem_WriteMem16(a, (u16)v); }

/* ---- the games ---- */

typedef struct
{
	const char *product, *version, *option;
	int doa2;
	u32 region;       /* where the game sees main memory */
	u32 adxf, lock, stream, gdfs, server;   /* the parts' distance from MK-51035's */
	u32 loads[4];     /* where its loads go on after ADXF_ReadNw32 */
	unsigned load_count;
	u32 beside[3];    /* and the reads it goes on beside */
	unsigned beside_count;
	u32 waited;       /* where its loads by gdFsRead go on, 0 for none */
	u32 open, clear, copy, modulo, move, timer, timer_past, log, name;   /* what the test does itself */
} game_t;

static const game_t games[2] =
{
	{
		"MK-51035", "V1.004", "patch_ct_fast_io", 0, 0x0C000000u, 0, 0, 0, 0, 0,
		{ 0x02D53Au, 0x02E7B8u, 0x02F1A8u, 0x02F260u }, 4, { 0x02DFC6u, 0x02E0ECu, 0x02E82Eu }, 3, 0,
		0x14C21Cu, 0x080C1Cu, 0x0809B0u, 0x080830u, 0x080BD8u, 0x15F27Eu, 0x15F288u, 0x150504u, 0x087608u
	},
	{
		"T3601N", "V1.100", "patch_doa2_fast_io", 1, 0x8C000000u,
		0x114858u - 0x150BBCu, 0x11E384u - 0x1659D0u, 0x11F06Au - 0x1666B6u, 0x11653Cu - 0x15DC88u, 0x1152D6u - 0x14AE86u,
		{ 0x015A78u, 0, 0, 0 }, 1, { 0x11425Cu, 0, 0 }, 1, 0x01597Eu,
		0x116F50u, 0x107864u, 0x10E5CCu, 0x10751Cu, 0x1077A4u, 0x123A7Eu, 0x123A88u, 0x1141A0u, 0x10F8F0u
	}
};
static const game_t *game;
static const pdc_patch_title_t *title;

/* the functions a load calls, by MK-51035's addresses */
#define READ_NW   (0x150D68u + game->adxf)
#define FILE_STEP (0x150EECu + game->adxf)
#define STREAM    (0x1669F8u + game->stream)
#define REQUEST   (0x15E040u + game->gdfs)
#define BEGUN     (0x150E30u + game->adxf)
#define GDFS_READ (0x15DEB6u + game->gdfs)
#define DONE      (0x14AE86u + game->server)
#define DONE_END  (0x14B07Cu + game->server)

/* ---- the game's memory ---- */

#define FILE_AT   0x700000u   /* ADXF's handle */
#define HANDLE    0x701000u   /* the console's file library's */
#define OTHER     0x701100u   /* one of a stream's */
#define WORK      0x702000u   /* that library's own words: +12 and +60 the drive's functions, +28 whose request */
#define WORK_AT   0x702100u
#define TABLE     0x702200u
#define ANSWER    0x702300u
#define DEST      0x500000u
#define STACK     0x7F0000u
#define STACK_LOW 0x7EE000u
/* (functions of the drive's, the test's own: anywhere nothing is) */
#define DRIVE_READ 0x7F8000u
#define DRIVE_TURN 0x7F8010u
#define DRIVE_WAIT 0x7F8020u
#define RETURNED   0x7F8030u

#define FILE_FAD  45300u
#define FILE_SIZE 200u        /* sectors */

static u32 there(u32 a) { return game->region | a; }

static u8 disc_byte(u32 fad, u32 i) { return (u8)((fad * 131u + i * 7u + (i >> 8)) ^ 0x5Au); }

/* the test's drive */
static struct { int busy; u32 n, to, fad; unsigned long asked, turned; } drive;
static unsigned long image_reads, sh4_ran, traps;
static unsigned long image_most = ~0ul;   /* the image gives as many reads and no more */
static unsigned long trap_most;   /* traps until the option goes off (0: never) */

static int disc_read(u8 *to, u32 fad, u32 n)
{
	u32 s, i;

	image_reads++;
	if (image_reads > image_most)
		return 0;
	for (s = 0; s < n; s++)
		for (i = 0; i < 2048; i++)
			to[s * 2048u + i] = disc_byte(fad + s, i);
	return 1;
}

static void record(u8 *r, u32 lba, u32 size, int dir, const char *name, size_t n)
{
	r[0]  = (u8)((33 + n + 1) & ~1u);
	r[2]  = (u8)lba; r[3] = (u8)(lba >> 8); r[4] = (u8)(lba >> 16);
	r[10] = (u8)size; r[11] = (u8)(size >> 8); r[12] = (u8)(size >> 16);
	r[25] = dir ? 2 : 0;
	r[32] = (u8)n;
	memcpy(r + 33, name, n);
}

static int disc_sector(void *from, u8 *to, u32 fad)
{
	(void)from;
	memset(to, 0, 2048);
	if (fad == 45150u + 16u)
	{
		to[0] = 1;
		memcpy(to + 1, "CD001", 5);
		record(to + 156, 45020u, 2048, 1, "\0", 1);
	}
	else if (fad == 45170u)
		record(to, FILE_FAD - 150u, FILE_SIZE * 2048u, 0, "LOAD.BIN;1", 10);
	return 1;
}

/* ---- the SH4 ---- */

static Sh4Context cpu;

static u32 sh4_sr(void) { return (cpu.sr.status & ~1u) | (cpu.sr.T != 0); }

/* a function that is the test's own: whether pc is one */
static int own_function(u32 pc)
{
	u32 *r = cpu.r;

	if (pc == game->open)
	{
		wr(HANDLE + 8, r[4]);
		wr(HANDLE + 12, r[5] * 2048u);
		wr(HANDLE + 16, r[5]);
		wr(HANDLE + 20, 0);
		wr16(HANDLE + 76, 1);
		wr16(HANDLE + 80, 0);
		r[0] = there(HANDLE);
	}
	else if (pc == game->clear)
		memset(at(r[4]), (int)r[5], r[6]);
	else if (pc == game->copy)
		memcpy(at(r[1]), at(r[2]), r[0]);
	else if (pc == game->modulo)
		r[0] = r[0] ? (u32)((s32)r[1] % (s32)r[0]) : 0;
	else if (pc == game->move)
		memmove(at(r[4]), at(r[5]), r[6]);
	else if (pc == game->log || pc == game->name)
		r[0] = 0;
	else if (!game->doa2 && pc == 0x072E80u)
		r[0] = 0;   /* (a texture's number free again) */
	else if (pc == game->timer || pc == game->timer_past)
		r[0] = 0;
	else if (pc == DRIVE_READ)
	{
		/* (a request, r7 1 by DMA: its number) */
		CHECK(!drive.busy && r[7] == 1);
		drive.busy = 1;
		drive.fad  = r[4];
		drive.n    = r[5];
		drive.to   = r[6];
		drive.asked++;
		r[0] = 77;
	}
	else if (pc == DRIVE_TURN)
		drive.turned++;
	else
		return 0;
	cpu.pc = cpu.pr;
	return 1;
}

static void run(u32 end);

/* the drive has done: the sectors there, and the library's server's own
 * words for it */
static void drive_done(void)
{
	Sh4Context was = cpu;
	u32 s, i;

	CHECK(drive.busy);
	for (s = 0; s < drive.n; s++)
		for (i = 0; i < 2048; i++)
			*at(drive.to + s * 2048u + i) = disc_byte(drive.fad + s, i);
	drive.busy = 0;
	wr(ANSWER, drive.n * 2048u);
	cpu.r[14] = rd(WORK + 28);
	cpu.r[13] = there(WORK_AT);
	cpu.r[12] = 0;
	cpu.r[11] = 1;
	cpu.r[10] = there(ANSWER);
	cpu.r[9]  = 2;
	cpu.pc    = there(DONE);
	run(DONE_END);
	wr(ANSWER, 0);
	cpu = was;
}

static int step_simple(u32 pc, u16 op)
{
	const unsigned hi = op >> 12, n = (op >> 8) & 15, m = (op >> 4) & 15, lo = op & 15;
	const u32 imm = (u32)(s32)(s8)(op & 0xFF);
	u32 *r = cpu.r;

	sh4_ran++;
	switch (hi)
	{
	case 0x0:
		if (op == 0x0009) return 1;
		if ((op & 0xFF) == 0x02) { r[n] = sh4_sr(); return 1; }
		if ((op & 0xFF) == 0x1A) { r[n] = cpu.mac.l; return 1; }
		if ((op & 0xFF) == 0x29) { r[n] = cpu.sr.T != 0; return 1; }
		if (lo == 0x4) { _vmem_WriteMem8(r[0] + r[n], (u8)r[m]); return 1; }
		if (lo == 0x5) { wr16(r[0] + r[n], r[m]); return 1; }
		if (lo == 0x6) { wr(r[0] + r[n], r[m]); return 1; }
		if (lo == 0x7) { cpu.mac.l = r[n] * r[m]; return 1; }
		if (lo == 0xD) { r[n] = (u32)(s32)(s16)rd16(r[0] + r[m]); return 1; }
		if (lo == 0xE) { r[n] = rd(r[0] + r[m]); return 1; }
		break;
	case 0x1: wr(r[n] + lo * 4, r[m]); return 1;
	case 0x2:
		if (lo == 0) { _vmem_WriteMem8(r[n], (u8)r[m]); return 1; }
		if (lo == 1) { wr16(r[n], r[m]); return 1; }
		if (lo == 2) { wr(r[n], r[m]); return 1; }
		if (lo == 6) { const u32 v = r[m]; r[n] -= 4; wr(r[n], v); return 1; }
		if (lo == 8) { cpu.sr.T = (r[n] & r[m]) == 0; return 1; }
		if (lo == 9) { r[n] &= r[m]; return 1; }
		if (lo == 0xB) { r[n] |= r[m]; return 1; }
		break;
	case 0x3:
		if (lo == 0) { cpu.sr.T = r[n] == r[m]; return 1; }
		if (lo == 2) { cpu.sr.T = r[n] >= r[m]; return 1; }
		if (lo == 3) { cpu.sr.T = (s32)r[n] >= (s32)r[m]; return 1; }
		if (lo == 6) { cpu.sr.T = r[n] > r[m]; return 1; }
		if (lo == 7) { cpu.sr.T = (s32)r[n] > (s32)r[m]; return 1; }
		if (lo == 8) { r[n] -= r[m]; return 1; }
		if (lo == 0xC) { r[n] += r[m]; return 1; }
		break;
	case 0x4:
		switch (op & 0xFF)
		{
		case 0x00: cpu.sr.T = r[n] >> 31; r[n] <<= 1; return 1;
		case 0x08: r[n] <<= 2; return 1;
		case 0x09: r[n] >>= 2; return 1;
		case 0x0E: cpu.sr.status = r[n] & ~1u; cpu.sr.T = r[n] & 1u; return 1;
		case 0x10: r[n]--; cpu.sr.T = r[n] == 0; return 1;
		case 0x11: cpu.sr.T = (s32)r[n] >= 0; return 1;
		case 0x12: r[n] -= 4; wr(r[n], cpu.mac.l); return 1;
		case 0x15: cpu.sr.T = (s32)r[n] > 0; return 1;
		case 0x16: cpu.mac.l = rd(r[n]); r[n] += 4; return 1;
		case 0x18: r[n] <<= 8; return 1;
		case 0x22: r[n] -= 4; wr(r[n], cpu.pr); return 1;
		case 0x26: cpu.pr = rd(r[n]); r[n] += 4; return 1;
		default: break;
		}
		if (lo == 0xC)
		{
			const s32 by = (s32)r[m];

			if (by >= 0)
				r[n] <<= by & 31;
			else if ((by & 31) == 0)
				r[n] = (s32)r[n] < 0 ? 0xFFFFFFFFu : 0;
			else
				r[n] = (u32)((s32)r[n] >> (32 - (by & 31)));
			return 1;
		}
		break;
	case 0x5: r[n] = rd(r[m] + lo * 4); return 1;
	case 0x6:
		if (lo == 0) { r[n] = (u32)(s32)(s8)_vmem_ReadMem8(r[m]); return 1; }
		if (lo == 1) { r[n] = (u32)(s32)(s16)rd16(r[m]); return 1; }
		if (lo == 2) { r[n] = rd(r[m]); return 1; }
		if (lo == 3) { r[n] = r[m]; return 1; }
		if (lo == 6) { const u32 v = rd(r[m]); r[m] += 4; r[n] = v; return 1; }
		if (lo == 7) { r[n] = ~r[m]; return 1; }
		if (lo == 0xB) { r[n] = 0u - r[m]; return 1; }
		if (lo == 0xD) { r[n] = r[m] & 0xFFFFu; return 1; }
		break;
	case 0x7: r[n] += imm; return 1;
	case 0x8:
		if (n == 0) { _vmem_WriteMem8(r[m] + lo, (u8)r[0]); return 1; }
		if (n == 4) { r[0] = (u32)(s32)(s8)_vmem_ReadMem8(r[m] + lo); return 1; }
		if (n == 8) { cpu.sr.T = r[0] == imm; return 1; }
		break;
	case 0x9: r[n] = (u32)(s32)(s16)rd16(pc + 4 + (op & 0xFFu) * 2); return 1;
	case 0xC:
		if (n == 0x9) { r[0] &= op & 0xFFu; return 1; }
		if (n == 0xB) { r[0] |= op & 0xFFu; return 1; }
		break;
	case 0xD: r[n] = rd((pc & ~3u) + 4 + (op & 0xFFu) * 4); return 1;
	case 0xE: r[n] = imm; return 1;
	default: break;
	}
	printf("FAIL: the test's SH4 does not know %04X at %08X\n", op, (unsigned)pc);
	fails++;
	return 0;
}

/* The SH4 from cpu.pc until it comes to end */
static void run(u32 end)
{
	unsigned long k;

	for (k = 0; k < 20000000ul && (cpu.pc & 0xFFFFFFu) != end; k++)
	{
		const u32 pc = cpu.pc;
		const u16 op = _vmem_ReadMem16(pc);
		const unsigned hi = op >> 12, n = (op >> 8) & 15;
		u32 to = pc + 2;
		int delayed = 1;

		if (op == PDC_PATCH_TRAP)
		{
			traps++;
			if (trap_most && traps >= trap_most)
			{
				/* (a state saved here, loaded with the option off: the
				 * game's own words are back) */
				size_t count, i;
				const pdc_patch_write_t *off = title->fast_io(0, &count);

				for (i = 0; i < count; i++)
					wr16(off[i].address, off[i].value);
				trap_most = 0;
				pdc_patch_manager_set_fast_io(0);
				pdc_patch_manager_start(0, 0);
				continue;
			}
			if (!title->trap(0, pc, &cpu))
			{
				printf("FAIL: the trap at %08X is nobody's\n", (unsigned)pc);
				fails++;
				return;
			}
			continue;
		}
		if ((pc & 0xFFFFFFu) == DRIVE_WAIT)
		{
			/* (gdFsRead's wait looks at the drive: it has done) */
			if (drive.busy)
				drive_done();
			cpu.pc = cpu.pr;
			continue;
		}
		if (own_function(pc & 0xFFFFFFu))
			continue;
		if (hi == 0x8 && (n == 9 || n == 0xB || n == 0xD || n == 0xF))
		{
			const int taken = (n == 9 || n == 0xD) ? cpu.sr.T != 0 : cpu.sr.T == 0;

			delayed = n == 0xD || n == 0xF;
			to = taken ? pc + 4 + (u32)((s32)(s8)(op & 0xFF) * 2) : pc + (delayed ? 4u : 2u);
		}
		else if (hi == 0xA || hi == 0xB)
		{
			to = pc + 4 + (u32)(((s32)((op & 0xFFFu) ^ 0x800u) - 0x800) * 2);
			if (hi == 0xB)
				cpu.pr = pc + 4;
		}
		else if (op == 0x000B)
			to = cpu.pr;
		else if (hi == 0x4 && ((op & 0xFF) == 0x0B || (op & 0xFF) == 0x2B))
		{
			to = cpu.r[n];
			if ((op & 0xFF) == 0x0B)
				cpu.pr = pc + 4;
		}
		else
		{
			if (!step_simple(pc, op))
				return;
			cpu.pc = to;
			continue;
		}
		if (delayed && !step_simple(pc + 2, _vmem_ReadMem16(pc + 2)))
			return;
		cpu.pc = to;
	}
	CHECK((cpu.pc & 0xFFFFFFu) == end);
}

/* a call of the game's that goes back to @back: r0 */
static u32 call(u32 fn, u32 back, u32 r4, u32 r5, u32 r6)
{
	unsigned i;

	memset(&cpu, 0, sizeof(cpu));
	for (i = 8; i < 15; i++)
		cpu.r[i] = 0xBEEF0000u + i;
	cpu.r[4]  = r4;
	cpu.r[5]  = r5;
	cpu.r[6]  = r6;
	cpu.r[15] = there(STACK);
	cpu.pr    = there(back);
	cpu.pc    = there(fn);
	run(back);
	for (i = 8; i < 15; i++)
		CHECK(cpu.r[i] == 0xBEEF0000u + i);
	CHECK(cpu.r[15] == there(STACK) && (cpu.sr.status & 0xF0u) == 0);
	return cpu.r[0];
}

/* ---- the loads ---- */

static void code_in(const cri_part_t *parts, size_t count, const u16 *words, int doa2)
{
	size_t p, i;

	for (p = 0; p < count; p++)
		for (i = 0; i < parts[p].words; i++)
			wr16((doa2 ? parts[p].doa2 : parts[p].ct) + (u32)i * 2, words[parts[p].first + i]);
}

/* the manager with the option at @value (2: a disc that is no image) */
static void option(int value)
{
	memset(&ip_meta, ' ', sizeof(ip_meta));
	memcpy(ip_meta.product_number, game->product, strlen(game->product));
	memcpy(ip_meta.product_version, game->version, strlen(game->version));
	pdc_patch_disc_opened(disc_sector, NULL, 45150u, 46000u, value == 2);
	pdc_patch_manager_set_fast_io(value != 0);
	pdc_patch_manager_start(0, 0);
	CHECK(pdc_patch_manager_current() == title && pdc_patch_fast_io() == (value == 1));
}

/* the game's memory before a load of @n sectors from sector @place of its
 * file, and the option's table there (the traps in the game's memory
 * whatever the manager says: a hook must hold with the option off too) */
static void machine(u32 place, int with_traps)
{
	static u16 words[sizeof(cri_code) / sizeof(cri_code[0])];
	const pdc_patch_write_t *w;
	size_t i, count;

	memset(mem, 0, MEM_SIZE);
	for (i = 0; i < 0x80000u; i += 4)
		wr(DEST - 0x1000u + (u32)i, 0xA5000000u + (u32)i);
	memcpy(words, cri_code, sizeof(words));
	if (game->doa2)
		for (i = 0; i < sizeof(cri_doa2) / sizeof(cri_doa2[0]); i++)
			words[cri_doa2[i].at] = cri_doa2[i].word;
	code_in(cri_parts, sizeof(cri_parts) / sizeof(cri_parts[0]), words, game->doa2);
	wr(FILE_AT, 0x00000101u);
	wr(FILE_AT + 12, FILE_FAD);
	wr(FILE_AT + 16, FILE_SIZE);
	wr(FILE_AT + 24, place);
	wr(HANDLE, there(WORK));
	wr16(HANDLE + 78, 1);
	wr(OTHER, there(WORK));
	wr(WORK_AT, there(WORK));
	wr(WORK + 12, there(TABLE));
	wr(WORK + 60, there(TABLE));
	wr(TABLE + 4, there(DRIVE_READ));
	wr(TABLE + 64, there(DRIVE_TURN));
	wr(TABLE + 72, there(DRIVE_WAIT));
	w = title->fast_io(with_traps != 0, &count);
	for (i = 0; i < count; i++)
		wr16(w[i].address, w[i].value);
	memset(&drive, 0, sizeof(drive));
	image_reads = 0;
	traps       = 0;
	trap_most   = 0;
}

/* the vertical blanks until the file is read: how many. (Its drive's
 * request done, then the libraries' servers' turns) */
static unsigned blanks(void)
{
	unsigned k;

	for (k = 0; k < 64 && at(FILE_AT)[1] == 2; k++)
	{
		const u32 stream = rd(FILE_AT + 4);

		if (drive.busy)
			drive_done();
		if (at(stream)[1] == 2)
			call(STREAM, RETURNED, stream, 0, 0);
		call(FILE_STEP, RETURNED, there(FILE_AT), 0, 0);
	}
	return k;
}

/* Memory the same as kept but for the traps' words and the stack: the
 * first place that is not, 0 for none */
static u32 differs(void)
{
	const pdc_patch_write_t *w;
	size_t count, i;
	u32 a;

	w = title->fast_io(1, &count);
	for (a = 0; a < MEM_SIZE; a += 2)
	{
		if ((a & 4095u) == 0 && !memcmp(mem + a, kept + a, 4096))
		{
			a += 4094u;
			continue;
		}
		if (!memcmp(mem + a, kept + a, 2) || (a >= STACK_LOW && a < STACK))
			continue;
		for (i = 0; i < count && (w[i].address & 0xFFFFFFu) != a; i++)
			;
		if (i == count)
			return there(a);
	}
	return 0;
}

static int bytes_there(u32 to, u32 fad, u32 n)
{
	u32 s, i;

	for (s = 0; s < n; s++)
		for (i = 0; i < 2048; i++)
			if (*at(to + s * 2048u + i) != disc_byte(fad + s, i))
				return 0;
	return 1;
}

static void loads(void)
{
	/* where in the file and how many sectors: less than a request, one,
	 * one and a sector, several, to the file's end and past it */
	static const u32 reads[][2] =
	{
		{ 0, 1 }, { 0, 31 }, { 0, 32 }, { 0, 33 }, { 7, 100 }, { 0, 200 }, { 168, 32 }, { 190, 64 }, { 199, 1 }
	};
	unsigned long own = 0, slow = 0, most = 0;
	unsigned i, l;

	for (i = 0; i < sizeof(reads) / sizeof(reads[0]); i++)
	{
		const u32 place = reads[i][0];
		const u32 n     = reads[i][1] > FILE_SIZE - place ? FILE_SIZE - place : reads[i][1];
		unsigned k;
		u32 r0;

		/* the game's own, by the drive */
		option(0);
		machine(place, 0);
		r0 = call(READ_NW, game->loads[0], there(FILE_AT), reads[i][1], there(DEST));
		k  = blanks();
		slow += k;
		CHECK(r0 == n && k == (n + 31) / 32 + 1 && at(FILE_AT)[1] == 3);
		CHECK(bytes_there(DEST, FILE_FAD + place, n) && drive.asked == (n + 31) / 32);
		CHECK(rd(FILE_AT + 24) == place + n && rd(FILE_AT + 36) == n);
		memcpy(kept, mem, MEM_SIZE);
		for (l = 0; l < game->load_count; l++)
		{
			u32 d;

			/* the option: nothing left of it when the call returns */
			option(1);
			machine(place, 1);
			r0 = call(READ_NW, game->loads[l], there(FILE_AT), reads[i][1], there(DEST));
			CHECK(r0 == n && at(FILE_AT)[1] == 3 && !drive.asked && !drive.turned && image_reads == (n + 31) / 32);
			d = differs();
			if (d)
			{
				printf("FAIL: %s: %u sectors at %u: %08X is %08X, the game's %02X%02X%02X%02X\n", game->product, (unsigned)n,
						(unsigned)place, (unsigned)d, (unsigned)rd(d & ~3u), kept[(d & 0xFFFFFCu) + 3], kept[(d & 0xFFFFFCu) + 2],
						kept[(d & 0xFFFFFCu) + 1], kept[d & 0xFFFFFCu]);
				fails++;
			}
			own++;
		}
		most = traps;

		/* a state between any two of the option's turns, the option off
		 * from there: the game's own code and the vertical blanks end it */
		for (l = 1; l <= most; l++)
		{
			option(1);
			machine(place, 1);
			trap_most = l;
			r0 = call(READ_NW, game->loads[0], there(FILE_AT), reads[i][1], there(DEST));
			blanks();
			CHECK(r0 == n && !differs());
		}
	}
	printf("cri_test: %s: %lu loads in the call, the game's memory word for word (its own took %lu vertical blanks a caller)\n",
			game->product, own, slow);
}

/* What stays the drive's: the memory the game's own leaves, and as many
 * requests of the drive's */
static void left(const char *what, int value, u32 back, u32 to, int image)
{
	unsigned k, own;

	option(0);
	machine(3, 0);
	call(READ_NW, back, there(FILE_AT), 70, to);
	own = blanks();
	memcpy(kept, mem, MEM_SIZE);
	option(value);
	machine(3, 1);
	image_most = image ? ~0ul : 0;
	call(READ_NW, back, there(FILE_AT), 70, to);
	k = blanks();
	image_most = ~0ul;
	/* (its first request is made in the call) */
	if (k != own - !image || drive.asked != 3 || (image && image_reads) || differs())
	{
		printf("FAIL: %s: %s: %u vertical blanks, %lu requests, %lu reads of the image\n", game->product, what, k,
				drive.asked, image_reads);
		fails++;
	}
}

/* The same step of the library's, called by the vertical blank for a
 * stream of the music's: its request is the drive's with the option on */
static void streams(void)
{
	u32 stream;

	option(1);
	machine(0, 1);
	call(READ_NW, game->beside[0], there(FILE_AT), 64, there(DEST));
	stream = rd(FILE_AT + 4);
	CHECK(at(stream)[1] == 2 && at(stream)[2] == 0 && !drive.busy);
	/* (no file's: ADXF's handle does not have it) */
	wr(FILE_AT + 4, 0);
	call(STREAM, RETURNED, stream, 0, 0);
	CHECK(drive.asked == 1 && drive.busy && image_reads == 0 && drive.n == 32 && drive.fad == FILE_FAD);
}

/* With a stream's request under way the library answers a second with
 * nothing: a load does not need the drive, and leaves the stream's
 * request and whose it is alone */
static void busy(void)
{
	option(0);
	machine(0, 0);
	call(READ_NW, game->loads[0], there(FILE_AT), 100, there(DEST));
	blanks();
	wr(WORK + 28, there(OTHER));
	memcpy(kept, mem, MEM_SIZE);
	option(1);
	machine(0, 1);
	wr(WORK + 28, there(OTHER));
	call(READ_NW, game->loads[0], there(FILE_AT), 100, there(DEST));
	CHECK(at(FILE_AT)[1] == 3 && !drive.asked && rd(WORK + 28) == there(OTHER) && !differs());
	/* (and one that is not a load waits for the drive) */
	machine(0, 1);
	wr(WORK + 28, there(OTHER));
	call(READ_NW, game->beside[0], there(FILE_AT), 100, there(DEST));
	call(STREAM, RETURNED, rd(FILE_AT + 4), 0, 0);
	CHECK(!drive.asked && !image_reads && at(FILE_AT)[1] == 2);
	/* (nor does a load the image stops giving go round for ever: the
	 * vertical blank asks again) */
	machine(0, 1);
	wr(WORK + 28, there(OTHER));
	image_most = 1;
	call(READ_NW, game->loads[0], there(FILE_AT), 100, there(DEST));
	image_most = ~0ul;
	CHECK(at(FILE_AT)[1] == 2 && !drive.asked && image_reads == 2);
	wr(WORK + 28, 0);
	blanks();
	CHECK(at(FILE_AT)[1] == 3 && drive.asked == 3 && bytes_there(DEST, FILE_FAD, 100));
}

/* gdFsRead, which waits for the drive itself */
static void waits(void)
{
	static const u32 reads[][2] = { { 0, 1 }, { 0, 200 }, { 5, 64 }, { 150, 100 } };
	unsigned i, on;

	for (i = 0; i < sizeof(reads) / sizeof(reads[0]); i++)
		for (on = 0; on < 3; on++)
		{
			u32 r0;

			/* the game's own, the option's, and another caller's */
			option(on != 0);
			machine(0, on != 0);
			wr(HANDLE + 8, FILE_FAD);
			wr(HANDLE + 16, FILE_SIZE);
			wr(HANDLE + 20, reads[i][0]);
			wr16(HANDLE + 76, 1);
			r0 = call(GDFS_READ, on == 2 ? RETURNED : game->waited, there(HANDLE), reads[i][1], there(DEST));
			CHECK(r0 == 0 && drive.asked == (on != 1) && image_reads == (on == 1) && !drive.busy);
			CHECK(rd(HANDLE + 20) == (reads[i][0] + reads[i][1] > FILE_SIZE ? FILE_SIZE : reads[i][0] + reads[i][1]));
			if (!on)
				memcpy(kept, mem, MEM_SIZE);
			else
				CHECK(!differs());
		}
}

/* A handle the hook does not know the end of, each left as it is */
static void handles(void)
{
	static const struct { u32 field, value; int half; } odd[] =
	{
		{ 36, 0x8C012345u, 0 }, { 60, 9, 0 }, { 78, 0, 1 }
	};
	unsigned i;

	for (i = 0; i < sizeof(odd) / sizeof(odd[0]); i++)
	{
		Sh4Context was;

		option(1);
		machine(0, 1);
		wr(HANDLE + 8, FILE_FAD);
		wr(HANDLE + 16, FILE_SIZE);
		wr16(HANDLE + 76, 1);
		/* gdFsReqRd32's trap as a load's step comes to it */
		memset(&cpu, 0, sizeof(cpu));
		cpu.r[3]  = there(WORK);
		cpu.r[6]  = there(DEST);
		cpu.r[13] = 8;
		cpu.r[14] = there(HANDLE);
		cpu.r[15] = there(STACK) - 64;
		wr(cpu.r[15] + 4, there(STREAM + 0x134u));
		wr(cpu.r[15] + 48, there(BEGUN));
		wr(WORK + 28, 0x1234u);
		was = cpu;
		CHECK(title->trap(0, there(REQUEST), &cpu) && image_reads == 1 && cpu.pc == there(REQUEST + 0xB0u) && cpu.r[13] == 8);
		wr(HANDLE + 20, 0);
		cpu = was;
		if (odd[i].half)
			wr16(HANDLE + odd[i].field, odd[i].value);
		else
			wr(HANDLE + odd[i].field, odd[i].value);
		memcpy(kept, mem, MEM_SIZE);
		CHECK(title->trap(0, there(REQUEST), &cpu) && image_reads == 1);
		CHECK(cpu.pc == there(REQUEST + 2) && cpu.r[2] == 0x1234u && cpu.r[13] == 8 && !memcmp(mem, kept, MEM_SIZE));
	}
	/* no more than the file has, and the answer says so */
	machine(0, 1);
	wr(HANDLE + 8, FILE_FAD);
	wr(HANDLE + 16, FILE_SIZE);
	wr(HANDLE + 20, FILE_SIZE - 5u);
	cpu.r[13] = 8;
	wr(cpu.r[15] + 4, there(STREAM + 0x134u));
	wr(cpu.r[15] + 48, there(BEGUN));
	CHECK(title->trap(0, there(REQUEST), &cpu) && image_reads == 1 && cpu.r[13] == 5 && rd(HANDLE + 20) == FILE_SIZE);
	/* no address of the title's */
	CHECK(!title->trap(0, there(REQUEST + 2), &cpu) && !title->trap(0, there(0x10000u), &cpu));
}

/* ---- MK-51035's textures given back ---- */

#define TEXTURES 0x710000u
#define SURFACES 0x712000u
#define BLOCKS   0x714000u
#define GIVE     0x02EDBCu

static void give_back(void)
{
	const pdc_patch_write_t *w;
	size_t count, i;
	unsigned long before;
	unsigned k, on;

	for (k = 0; k < 2; k++)
		for (on = 0; on < 3; on++)
		{
			u32 r0;

			/* (2: the trap there and the option off) */
			option(on == 1);
			machine(0, 0);
			code_in(cri_back, sizeof(cri_back) / sizeof(cri_back[0]), cri_back_code, 0);
			w = title->fast_io(on != 0, &count);
			for (i = 0; i < count; i++)
				wr16(w[i].address, w[i].value);
			/* the textures' table, and a list of 50 free blocks each way */
			wr(0x2AC120u, there(TEXTURES));
			wr(0x2AFE58u, there(SURFACES));
			for (i = 0; i < 4; i++)
			{
				static const u32 heads[4] = { 0x175D44u, 0x175D3Cu, 0x175D58u, 0x175D50u };
				unsigned b;

				wr(heads[i], there(BLOCKS + (u32)i * 0x1000u));
				for (b = 0; b < 50; b++)
				{
					const u32 at_ = BLOCKS + (u32)i * 0x1000u + b * 32u;

					wr(at_ + 8, b < 49 ? there(at_ + 32u) : 0);
					wr(at_ + 16, 64u + b);
				}
			}
			wr(TEXTURES + 2000u * 8u + 4u, 3);
			/* k 1: a texture that is loaded, twice over (its surface
			 * another's too: not let go) */
			wr(SURFACES + 3u * 60u + 40u, 1);
			wr(TEXTURES + 2000u * 8u, k ? 2 : 0);
			before = sh4_ran;
			r0 = call(GIVE, RETURNED, 2000, 0, 0);
			CHECK(r0 == 0);
			if (k)
				CHECK(rd(TEXTURES + 2000u * 8u) == 0);
			else if (on == 1)
				CHECK(sh4_ran == before);
			else
				CHECK(sh4_ran - before > 50000ul);
			if (!on)
				memcpy(kept, mem, MEM_SIZE);
			else
				CHECK(!differs());
		}
}

/* ---- the discs' own words ---- */

static int boot_held(const char *path, int doa2)
{
	const long base = 0x10000;
	FILE *f = fopen(path, "rb");
	size_t p, i, k;
	int bad = 0;

	if (!f)
	{
		printf("FAIL: no %s\n", path);
		return 1;
	}
	for (k = 0; k < (doa2 ? 1u : 2u); k++)
	{
		const cri_part_t *parts = k ? cri_back : cri_parts;
		const size_t count = k ? sizeof(cri_back) / sizeof(cri_back[0]) : sizeof(cri_parts) / sizeof(cri_parts[0]);
		const u16 *words = k ? cri_back_code : cri_code;

		for (p = 0; p < count; p++)
		{
			fseek(f, (long)(doa2 ? parts[p].doa2 : parts[p].ct) - base, SEEK_SET);
			for (i = 0; i < parts[p].words; i++)
			{
				u8 b[2] = { 0, 0 };
				u16 want = words[parts[p].first + i];
				size_t d;

				if (doa2)
					for (d = 0; d < sizeof(cri_doa2) / sizeof(cri_doa2[0]); d++)
						if (cri_doa2[d].at == parts[p].first + i)
							want = cri_doa2[d].word;
				if (fread(b, 1, 2, f) != 2 || (u16)(b[0] | b[1] << 8) != want)
					bad++;
			}
		}
	}
	fclose(f);
	if (bad)
		printf("FAIL: %d words are not the disc's\n", bad);
	else
		printf("cri_test: %s's code is the disc's\n", games[doa2].product);
	return bad != 0;
}

int main(int argc, char **argv)
{
	unsigned g, i;

	if (argc == 3)
		return boot_held(argv[2], !strcmp(argv[1], "doa2"));
	mem  = (u8 *)calloc(1, MEM_SIZE);
	kept = (u8 *)calloc(1, MEM_SIZE);
	if (!mem || !kept)
		return 1;
	pdc_patch_disc_read = disc_read;
	for (g = 0; g < 2; g++)
	{
		size_t on_n = 0, off_n = 0, none = 1;
		const pdc_patch_write_t *on, *off;

		game  = &games[g];
		title = pdc_patch_manager_find(game->product, strlen(game->product), game->version, strlen(game->version));
		CHECK(title && title->option_fast_io && !strcmp(title->option_fast_io, game->option) && title->fast_io && title->trap);
		if (!title || !title->fast_io || !title->trap)
			return 1;
		on  = title->fast_io(1, &on_n);
		off = title->fast_io(0, &off_n);
		CHECK(on && off && on_n == off_n && on_n == (g ? 2u : 3u) && !title->fast_io(2, &none));
		for (i = 0; i < on_n; i++)
			CHECK(on[i].address == off[i].address && on[i].bits == 16 && off[i].bits == 16 && on[i].value == PDC_PATCH_TRAP);
		/* the words off are the game's */
		machine(0, 0);
		memcpy(kept, mem, MEM_SIZE);
		machine(0, 1);
		CHECK(rd16(REQUEST) == PDC_PATCH_TRAP && rd16(BEGUN) == PDC_PATCH_TRAP && !differs());
		CHECK((kept[REQUEST] | kept[REQUEST + 1] << 8) == 0x5237 && (kept[BEGUN] | kept[BEGUN + 1] << 8) == 0xD341);

		loads();
		left("the option off", 0, game->loads[0], there(DEST), 1);
		left("a real disc in a drive", 2, game->loads[0], there(DEST), 1);
		left("a sector the image cannot give", 1, game->loads[0], there(DEST), 0);
		for (i = 0; i < game->beside_count; i++)
			left("a read the game goes on beside", 1, game->beside[i], there(DEST), 1);
		streams();
		busy();
		handles();
		if (game->waited)
			waits();
		else
			give_back();
	}
	printf("cri_test: %s (%lu instructions of the games')\n", fails ? "FAILED" : "all as it should be", sh4_ran);
	free(mem);
	free(kept);
	return fails != 0;
}
