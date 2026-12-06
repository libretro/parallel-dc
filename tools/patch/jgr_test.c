/* The title MK-51058's patches (core/patch/patch_jgr.c), with no disc:
 * its tables against the game's own words, and its vertical blank hook
 * against a main memory in which this test plays the game's part - the
 * turn's control block, a state that steps, and the lists the turn puts
 * back from (sh tools/patch/jgr_run.sh). What the game itself does with
 * them is measured on the disc: docs/patch-jgr.md, tools/patch/jgr_disc.sh. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "patch/patch_manager.h"
#include "reios/reios.h"
#include "hw/mem/_vmem.h"
#include "hw/pvr/spg.h"
#include "hw/sh4/sh4_sched.h"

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

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static u32 rd(u32 a) { return _vmem_ReadMem32(a); }
static void wr(u32 a, u32 v) { _vmem_WriteMem32(a, v); }
static float rdf(u32 a) { u32 v = rd(a); float f; memcpy(&f, &v, 4); return f; }
static void wrf(u32 a, float f) { u32 v; memcpy(&v, &f, 4); wr(a, v); }

/* The turn's control block and lists, as patch_jgr.c has them */
#define CTL    0x8C004180u
#define LIST   0x8C0041A0u
#define ROOM   1996u
#define LIST2  0x8C008400u
#define DRAWS  0x8C2E9D04u
#define SKY    0x8C2FAC44u

/* Words of the state: a place that moves evenly, one that jumps, a
 * packed word that keeps its lower half, a figure's three joints, an
 * address, and a count */
#define EVEN   0x8C2C9E08u
#define JUMPS  0x8C2C9E0Cu
#define PACKED 0x8C2C9E20u
#define JOINTS 0x8C483B74u
#define LINK   0x8C2E99A4u
#define COUNT  0x8C2E2E18u

static const pdc_patch_write_t *find(const pdc_patch_write_t *t, size_t n, u32 address)
{
	size_t i;

	for (i = 0; i < n; i++)
		if (t[i].address == address)
			return &t[i];
	return NULL;
}

/* The state after step @k */
static void state(unsigned k)
{
	unsigned j;

	wrf(EVEN, 1000.0f + 2.0f * (float)k);
	wrf(JUMPS, k < 3 ? 5.0f + 0.5f * (float)k : 900.0f);
	wr(PACKED, 0x40FF0000u - (k << 16) * 2 + 0x1234u);
	for (j = 0; j < 3; j++)
	{
		/* (two angles in a word, the third in the half of the next; the
		 * second joint's first angle goes through zero) */
		wr(JOINTS + j * 32, ((0x1000u + k * 0x100u) << 16) | ((0xFF00u + k * 0x80u + j) & 0xFFFFu));
		wr(JOINTS + j * 32 + 4, (0x8000u - k * 0x40u) & 0xFFFFu);
	}
	wr(LINK, 0x8C580000u + k * 0x200u);
	wr(COUNT, 3000 - k);
}

/* What the turn does after it has drawn: the pairs put back */
static unsigned put_back(void)
{
	const unsigned n = rd(CTL + 12), n2 = rd(CTL + 16);
	unsigned i;

	CHECK(n <= ROOM);
	for (i = 0; i < n; i++)
		wr(rd(LIST + i * 8), rd(LIST + i * 8 + 4));
	for (i = 0; i < n2; i++)
		wr(rd(LIST2 + i * 8), rd(LIST2 + i * 8 + 4));
	wr(CTL + 12, 0);
	wr(CTL + 16, 0);
	return n + n2;
}

static void rate_check(unsigned fps)
{
	const unsigned turns = fps / 30;
	unsigned k, p;

	memset(mem, 0, MEM_SIZE);
	CHECK(pdc_patch_manager_start(fps, 0) == fps);
	wr(DRAWS, 1);
	wr(SKY, 0x3000);
	state(0);
	/* (the turn's code is not there yet: nothing is touched) */
	wr(CTL, 2);
	wr(0x8C014378u, 0x8C0B2828u);
	wr(0x8C014378u, 0x8C0B2828u);
	pdc_patch_manager_vblank();
	CHECK(rd(0x8C014378u) == 0x8C004000u);

	for (k = 0; k < 6; k++)
	{
		/* a step: the game's state, its count of steps, its turns since */
		state(k);
		wr(CTL + 8, k + 1);
		for (p = 0; p < turns; p++)
		{
			const int between = p + 1 < turns;

			wr(CTL + 4, p);
			wr(CTL, 2);
			pdc_patch_manager_vblank();
			CHECK(rd(CTL) == 3);
			CHECK(rd(CTL + 20) == turns);
			if (!between || k < 2)
			{
				/* the picture before a step, and the first two steps
				 * (nothing is known of how the state was going): as it is */
				CHECK(rdf(EVEN) == 1000.0f + 2.0f * (float)k);
			}
			else
			{
				const float t = (float)(p + 1) / (float)turns;
				const float want = 1000.0f + 2.0f * (float)(k - 1) + 2.0f * t;
				const u32 joint = rd(JOINTS + 32);

				/* a place that goes on evenly: between the two steps */
				CHECK(rdf(EVEN) > want - 0.01f && rdf(EVEN) < want + 0.01f);
				/* one that jumps: as it is after the step */
				if (k == 3)
					CHECK(rdf(JUMPS) == 900.0f);
				/* a packed word, an address, a count: as they are */
				CHECK(rd(PACKED) == 0x40FF0000u - (k << 16) * 2 + 0x1234u);
				CHECK(rd(LINK) == 0x8C580000u + k * 0x200u);
				CHECK(rd(COUNT) == 3000 - k);
				/* a joint's angles: each between its two, the short way */
				CHECK((joint >> 16) == 0x1000u + (k - 1) * 0x100u + 0x100u * (p + 1) / turns);
				CHECK((joint & 0xFFFFu) == ((0xFF00u + (k - 1) * 0x80u + 1 + 0x80u * (p + 1) / turns) & 0xFFFFu));
				CHECK(rd(JOINTS + 32 + 4) == ((0x8000u - (k - 1) * 0x40u - 0x40u * (p + 1) / turns) & 0xFFFFu));
			}
			/* the drawing turns the sky; between two steps that is put back */
			wr(SKY, rd(SKY) + 10);
			if (between)
				CHECK(put_back() >= 1);
			else
				CHECK(put_back() == 0);
			/* after the turn the state is the game's own again */
			CHECK(rdf(EVEN) == 1000.0f + 2.0f * (float)k);
			CHECK(rd(JOINTS + 32) == (((0x1000u + k * 0x100u) << 16) | ((0xFF00u + k * 0x80u + 1) & 0xFFFFu)));
			CHECK(rd(JOINTS + 32 + 4) == ((0x8000u - k * 0x40u) & 0xFFFFu));
		}
		/* the sky went on once in the step */
		CHECK(rd(SKY) == 0x3000u + 10u * (k + 1));
	}

	/* a turn that is running is left alone, and so is a game not drawing */
	state(7);
	wr(CTL + 8, 8);
	wr(CTL + 4, 0);
	wr(CTL, 1);
	pdc_patch_manager_vblank();
	CHECK(rd(CTL) == 1 && rd(CTL + 12) == 0);
	wr(DRAWS, 0);
	wr(CTL, 2);
	pdc_patch_manager_vblank();
	CHECK(rd(CTL) == 3 && rd(CTL + 12) == 0 && rd(CTL + 16) == 0);
}

int main(void)
{
	const pdc_patch_title_t *title = &pdc_patch_title_jgr;
	const pdc_patch_write_t *on, *off, *idle, *own;
	size_t on_count = 0, off_count = 0, idle_count = 0, own_count = 0, i;
	static const unsigned rates[3] = { 60, 90, 120 };
	unsigned r;

	mem = (u8 *)malloc(MEM_SIZE);
	if (!mem)
		return 1;
	memset(&ip_meta, ' ', sizeof(ip_meta));
	memcpy(ip_meta.product_number, title->product, strlen(title->product));
	memcpy(ip_meta.product_version, title->version, strlen(title->version));

	/* The game's own words at the places of its program the tables write,
	 * as they are in the boot file (the turn's code goes where memory is
	 * empty) */
	off = title->fps_unlock(0, &off_count);
	CHECK(off != NULL);
	for (i = 0; off && i < off_count; i++)
		if (off[i].address < 0x8C008000u)
			CHECK(off[i].value == 0 && off[i].address >= 0x8C004000u && off[i].address < 0x8C004180u);
	CHECK(find(off, off_count, 0x8C014378u) && find(off, off_count, 0x8C014378u)->value == 0x8C0B2828u);
	CHECK(find(off, off_count, 0x8C01433Cu) && find(off, off_count, 0x8C01433Cu)->value == 0x400Bu);
	CHECK(find(off, off_count, 0x8C223416u) && find(off, off_count, 0x8C223416u)->value == 0x4211u);
	for (r = 0; r < 3; r++)
	{
		on = title->fps_unlock(rates[r], &on_count);
		CHECK(on != NULL && on_count == off_count);
		/* every rate: the same code, the rate is the hook's */
		for (i = 0; on && off && i < on_count && i < off_count; i++)
			CHECK(on[i].address == off[i].address && on[i].bits == off[i].bits);
		/* the loop's call of its turn is a jump to it, and the turn's code
		 * begins by keeping r8 */
		CHECK(on && find(on, on_count, 0x8C014378u)->value == 0x8C004000u);
		CHECK(on && find(on, on_count, 0x8C01433Cu)->value == 0x402Bu);
		CHECK(on && (find(on, on_count, 0x8C004000u)->value & 0xFFFFu) == 0x2F86u);
		/* the display driver's count of vertical blanks to a picture always
		 * runs out: clrt where it compared */
		CHECK(on && find(on, on_count, 0x8C223416u)->value == 0x0008u);
		CHECK(title->cpu_percent(rates[r]) == rates[r] * 25 / 6);
	}
	CHECK(title->cpu_percent(0) == 100);

	/* The idle loops: a sleep where each wait called the function that
	 * does nothing */
	CHECK(title->option_code && !strcmp(title->option_code, "patch_jgr_code_opt"));
	idle = title->idle_loops(1, &idle_count);
	own  = title->idle_loops(0, &own_count);
	CHECK(idle && own && idle_count == 2 && own_count == 2);
	for (i = 0; idle && own && i < 2; i++)
	{
		CHECK(idle[i].address == own[i].address && idle[i].bits == 16);
		CHECK(idle[i].value == 0x001Bu && own[i].value == 0x420Bu);
	}

	for (r = 0; r < 3; r++)
		rate_check(rates[r]);

	if (fails)
	{
		printf("jgr_test: %d failed\n", fails);
		return 1;
	}
	printf("jgr_test: ok\n");
	return 0;
}
