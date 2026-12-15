/* Ikaruga's title (core/patch/patch_ika.c), by itself, with no disc: its
 * tables, the vertical blanks it steps the game on at each rate, what
 * each trap sends the SH4 to, the table of the fields the draws draw
 * from and the rule that puts one between two steps (on words taken
 * from the game), a picture's own draw - a task's fields put between
 * two steps for it and everything put back after it - and a state
 * saved in the middle of one and loaded in another session
 * (sh tools/patch/ika_run.sh). What needs the disc is in ika_disc.sh. */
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
/* the scheduler's time, in the SH4's cycles: what the test says it is */
static u64 clock_now;
u64 sh4_sched_now64(void) { return clock_now; }
/* the machine's memory: a Dreamcast's, or with Expansion RAM a NAOMI's */
unsigned RAM_SIZE = 16u * 1024u * 1024u, VRAM_SIZE = 8u * 1024u * 1024u;
/* video and sound memory (none here but jgr_test's) */
VArray2 vram, aica_ram;

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static u32 rd(u32 a) { return _vmem_ReadMem32(a); }
static void wr(u32 a, u32 v) { _vmem_WriteMem32(a, v); }
static void wrf(u32 a, float f) { u32 v; memcpy(&v, &f, 4); wr(a, v); }
static float rdf(u32 a) { u32 v = rd(a); float f; memcpy(&f, &v, 4); return f; }

/* The game's, as patch_ika.c has them */
#define TRAP_PADS    0x8C037042u
#define TRAP_FRAME   0x8C037044u
#define TRAP_DRAWN   0x8C037046u
#define TRAP_END     0x8C037048u
#define TRAP_WAIT    0x8C03704Au
#define TRAP_WAITED  0x8C03704Cu
#define TRAP_SERVICE 0x8C03704Eu
#define TRAP_LOOP    0x8C037050u
#define TRAP_READ    0x8C036FFCu
#define TRAP_READ_END 0x8C036FFEu
#define TRAP_READ2   0x8C036FFAu
#define GAME_READ2   0x8C041180u
#define GAME_READ    0x8C04101Au
#define GAME_PADS    0x8C041EC8u
#define GAME_SERVICE 0x8C04196Au
#define GAME_FRAME   0x8C066B84u
#define GAME_BACK    0x8C056BA6u
#define GAME_PAUSED  0x8C0666F4u
#define GAME_DRAW    0x8C066764u
#define GAME_END     0x8C011484u
#define GAME_WAIT    0x8C037080u
#define VAR_VBLANKS  0x8C10BFC8u
#define VAR_FRAMES   0x8C15C524u
#define VAR_SCREEN   0x8C15C564u
#define VAR_PAUSE    0x8C15C578u
#define VAR_STEPS    0x8C15C528u
#define VAR_COUNT_A  0x8C15C51Cu
#define VAR_LISTS    0x8C15C594u
#define VAR_RANDOM   0x8C1CB8D0u
#define HEAP_LIST    0x8C1106F8u
#define HEAP_ROVER   0x8C110718u
#define HEAP_BASE    0x8C11071Cu
#define HEAP_SIZE    0x8C110720u

#define MARK         0x8C037070u

/* patch_ika.c's own, for this test */
int pdc_patch_ika_between(int kind, u32 w0, u32 w1, u32 w2,
		unsigned part, unsigned of, u32 *out);
const u16 *pdc_patch_ika_fields(u32 draw, unsigned *floats, unsigned *angles,
		unsigned *angles16);
extern int pdc_patch_ika_slowdown;
#define FIELD_FLOAT   0
#define FIELD_ANGLE   1
#define FIELD_ANGLE16 2
#define FIELD_COLOUR  3

static const pdc_patch_title_t *ika = &pdc_patch_title_ika;
static Sh4Context cpu;

static void trap(unsigned fps, u32 pc)
{
	CHECK(ika->trap(fps, pc, &cpu) == 1);
}

static const pdc_patch_write_t *find(const pdc_patch_write_t *w, size_t n, u32 address)
{
	size_t i;

	for (i = 0; i < n; i++)
		if (w[i].address == address)
			return &w[i];
	return NULL;
}

/* The tables: the traps are the same words at every setting, off and 60
 * have the game's calls, 90 and 120 are one table */
static void tables(void)
{
	static const u32 traps[11] = { TRAP_PADS, TRAP_FRAME, TRAP_DRAWN, TRAP_END,
		TRAP_WAIT, TRAP_WAITED, TRAP_SERVICE, TRAP_LOOP, TRAP_READ, TRAP_READ_END,
		TRAP_READ2 };
	static const u32 calls[11][3] = {
		{ 0x8C056CC4u, GAME_PADS,    TRAP_PADS },
		{ 0x8C056CC8u, GAME_FRAME,   TRAP_FRAME },
		{ 0x8C056CCCu, 0x8C011272u,  TRAP_LOOP },
		{ 0x8C056CD0u, GAME_SERVICE, TRAP_SERVICE },
		{ 0x8C0668F8u, GAME_END,     TRAP_END },
		{ 0x8C011324u, GAME_WAIT,    TRAP_WAIT },
		/* the game's calls of the library's two reads of a file */
		{ 0x8C064BA4u, GAME_READ,    TRAP_READ },
		{ 0x8C065E50u, GAME_READ,    TRAP_READ },
		{ 0x8C06717Cu, GAME_READ,    TRAP_READ },
		{ 0x8C06574Cu, GAME_READ2,   TRAP_READ2 },
		{ 0x8C067010u, GAME_READ2,   TRAP_READ2 } };
	static const unsigned rates[4] = { 0, 60, 90, 120 };
	const pdc_patch_write_t *w, *idle;
	size_t n = 0, idle_n = 0, i;
	unsigned r;

	/* (with the slowdown on, the game's five calls of the library's
	 * reads go through traps at 90 and 120; as the title ships, they do
	 * not) */
	CHECK(pdc_patch_ika_slowdown == 0);
	w = ika->fps_unlock(120, &n);
	CHECK(w && n == 22 && find(w, n, 0x8C06717Cu) && find(w, n, 0x8C06717Cu)->value == GAME_READ
			&& find(w, n, 0x8C067010u) && find(w, n, 0x8C067010u)->value == GAME_READ2
			&& find(w, n, 0x8C011324u) && find(w, n, 0x8C011324u)->value == TRAP_WAIT);
	w = ika->fps_unlock(0, &n);
	CHECK(w && n == 22);
	pdc_patch_ika_slowdown = 1;
	for (r = 0; r < 4; r++)
	{
		w = ika->fps_unlock(rates[r], &n);
		CHECK(w && n == 22);
		for (i = 0; w && i < 11; i++)
		{
			const pdc_patch_write_t *t = find(w, n, traps[i]);

			CHECK(t && t->bits == 16 && t->value == PDC_PATCH_TRAP);
		}
		for (i = 0; w && i < 11; i++)
		{
			const pdc_patch_write_t *c = find(w, n, calls[i][0]);

			CHECK(c && c->bits == 32 && c->value == calls[i][rates[r] > 60 ? 2 : 1]);
		}
	}
	pdc_patch_ika_slowdown = 0;
	CHECK(ika->cpu_percent(60) == 100);
	CHECK(ika->cpu_percent(90) >= 150 && ika->cpu_percent(120) >= 200);

	/* the idle loop: SLEEP and a NOP for the call, the call back off */
	idle = ika->idle_loops(1, &idle_n);
	CHECK(idle && idle_n == 2 && idle[0].address == 0x8C0370BAu && idle[0].value == 0x001B
			&& idle[1].address == 0x8C0370BCu && idle[1].value == 0x0009);
	idle = ika->idle_loops(0, &idle_n);
	CHECK(idle && idle_n == 2 && idle[0].value == 0x4E0B && idle[1].value == 0xE407);
	CHECK(ika->option_code && !strcmp(ika->option_code, "patch_ika_code_opt"));
}

/* Sixty steps a second at every rate, on the vertical blanks the pads'
 * read is called on */
static void cadence(void)
{
	static const unsigned rates[4] = { 0, 60, 90, 120 };
	unsigned r;
	u32 p;

	for (r = 0; r < 4; r++)
	{
		const unsigned fps = rates[r] ? rates[r] : 60;
		unsigned count = 0, run = 0, longest = 0;

		for (p = 1000; p < 1000 + 10 * fps; p++)
		{
			wr(VAR_VBLANKS, p);
			cpu.pr = 0x8C056BA0u;
			trap(rates[r], TRAP_PADS);
			CHECK(cpu.pc == GAME_PADS || cpu.pc == cpu.pr);
			if (cpu.pc == GAME_PADS)
			{
				count++;
				run = 0;
			}
			else if (++run > longest)
				longest = run;
			/* the drive's state the same vertical blanks */
			cpu.pr = 0x8C056BBCu;
			cpu.r[0] = 5;
			trap(rates[r], TRAP_SERVICE);
			CHECK((cpu.pc == GAME_SERVICE) == (run == 0));
			CHECK(run == 0 || cpu.r[0] == 0);
		}
		CHECK(count == 600);
		/* (never two vertical blanks in a row without a step) */
		CHECK(longest == (fps > 60 ? 1u : 0u));
	}
	/* not one of the title's */
	CHECK(ika->trap(120, 0x8C037040u, &cpu) == 0);
	CHECK(ika->trap(120, 0x8C037052u, &cpu) == 0);
	/* the loop's wait: the wait, at every setting */
	trap(120, TRAP_LOOP);
	CHECK(cpu.pc == GAME_WAIT);
	trap(0, TRAP_LOOP);
	CHECK(cpu.pc == GAME_WAIT);
}

/* The other loops' wait: to the vertical blank of the next step, and
 * the caller's return kept on the stack meanwhile */
static void waits(void)
{
	wr(VAR_VBLANKS, 2001);
	cpu.r[15] = 0x8C00EF00u;
	cpu.pr    = 0x8C066450u;
	cpu.r[0]  = 0;
	trap(120, TRAP_WAIT);
	CHECK(cpu.pc == GAME_WAIT && cpu.pr == TRAP_WAITED && cpu.r[15] == 0x8C00EEFCu);
	wr(VAR_VBLANKS, 2002);  /* no step: again */
	cpu.pc = 0;
	trap(120, TRAP_WAITED);
	CHECK(cpu.pc == GAME_WAIT && cpu.pr == TRAP_WAITED && cpu.r[15] == 0x8C00EEFCu);
	wr(VAR_VBLANKS, 2003);
	trap(120, TRAP_WAITED);
	CHECK(cpu.pc == 0x8C066450u && cpu.pr == 0x8C066450u && cpu.r[15] == 0x8C00EF00u);
	/* off: the wait itself; and a wait a state saved with the option on
	 * was in returns */
	cpu.pr = 0x8C066450u;
	trap(0, TRAP_WAIT);
	CHECK(cpu.pc == GAME_WAIT && cpu.pr == 0x8C066450u && cpu.r[15] == 0x8C00EF00u);
	cpu.r[15] -= 4;
	wr(cpu.r[15], 0x8C06649Au);
	wr(VAR_VBLANKS, 2004);
	trap(0, TRAP_WAITED);
	CHECK(cpu.pc == 0x8C06649Au && cpu.r[15] == 0x8C00EF00u);
}

/* A heap of four blocks - a task of list 4 whose draw function is in
 * the table (0x8C080F3C: floats at 0x20, 0x24, 0x28, 0x38 and 0x3C), a
 * block in use, a task of list 3 whose draw function is not, the rest
 * free - and what a step does to the tasks */
#define HEAP   0x8C200000u
#define TASK   (HEAP + 32)
#define OTHER  (HEAP + 0x80)
#define TASK2  (HEAP + 0x100 + 32)
#define FREE   (HEAP + 0x180)
#define DRAW_KNOWN   0x8C080F3Cu
#define DRAW_UNKNOWN 0x8C012340u
/* The task whose word crashed the game when words were told from floats
 * by their values (the attract demo, 90 Hz): draw 0x8C08163C, its word
 * at 0x18 a count in the top byte, 8 less a step */
#define DRAW_FADE    0x8C08163Cu

/* Words of the game's program, as the title's ready() looks for them */
static void program(void)
{
	wr(0x8C011270u, 0xD32C2242u);
	wr(0x8C037080u, 0x2FD62FE6u);
	wr(0x8C0370B0u, 0x61F28B13u);
	wr(0x8C056CC0u, 0x8C066160u);
	wr(0x8C066B84u, 0x4F22D058u);
	wr(0x8C064BA0u, 0x8C0645E8u);
	wr(0x8C06700Cu, 0x8C040EF0u);
	/* (Code Optimizations' routines) */
	wr(0x8C018F20u, 0xFFDBFFEBu);
	wr(0x8C019110u, 0x61F6F3F9u);
	wr(0x8C019700u, 0x63632F86u);
	wr(0x8C01B504u, 0x2FB62FA6u);
	wr(0x8C019894u, 0x67466346u);
	wr(0x8C019B64u, 0xFFCBFFDBu);
	wr(0x8C01BE9Cu, 0xFFCBFFDBu);
	/* (Fast I/O Enhancements' read) */
	wr(0x8C04101Cu, 0x2FD6E31Fu);
}

static void world(void)
{
	memset(mem, 0, MEM_SIZE);
	program();
	wr(HEAP_BASE, HEAP);
	wr(HEAP_SIZE, 0x1000);
	wr(HEAP + 4, 4);              /* 128 bytes: the task, 72 of its own */
	wr(OTHER + 4, 4);
	wr(HEAP + 0x100 + 4, 4);
	wr(FREE, HEAP_LIST);
	wr(FREE + 4, (0x1000 - 0x180) / 32);
	wr(HEAP_LIST, FREE);
	wr(HEAP_ROVER, FREE);
	wr(VAR_LISTS + 8 * 4, TASK);
	wr(VAR_LISTS + 8 * 4 + 4, TASK);
	wr(TASK + 4, 0x8C080FBCu);
	wr(TASK + 8, DRAW_KNOWN);
	wr(VAR_LISTS + 8 * 3, TASK2);
	wr(VAR_LISTS + 8 * 3 + 4, TASK2);
	wr(TASK2 + 4, 0x8C012300u);
	wr(TASK2 + 8, DRAW_UNKNOWN);
	/* (another session: nothing is kept from the last) */
	ika->loaded(0);
}

static void step_task(unsigned n)
{
	wr(TASK + 0x18, 0x100 + n);                     /* a count */
	wr(TASK + 0x1C, 0x3F400100u + (n << 16));       /* bytes that pass for a float, not a field */
	wrf(TASK + 0x20, 100.0f + 3.0f * (float)n);     /* a place, 3 a step */
	wrf(TASK + 0x24, n < 3 ? 2.0f * (float)n : 50.0f);  /* another: a jump at the third */
	wrf(TASK + 0x28, (n & 1) ? 0.75f : -0.75f);     /* a sign that flips */
	wrf(TASK + 0x38, 7.5f);                         /* a number that stands still */
	wr(TASK + 0x3C, ((0xFFu - 8 * n) << 24) | 0x40011Fu);  /* the demo's count, in a float's place */
	wrf(TASK2 + 0x20, 100.0f + 3.0f * (float)n);    /* the same place, in a task not known */
}

/* One vertical blank with a step at @fps: the frame, the step, the
 * frame's end. Returns nonzero when a picture's own draw is made, having
 * run it to its end with @spoil done as the draw's own writes. */
static int step_blank(unsigned fps, u32 p, unsigned n, int spoil, float *seen)
{
	u32 before[18], other, random, frames = rd(VAR_FRAMES), steps = rd(VAR_STEPS);
	unsigned i;
	int again;

	wr(VAR_VBLANKS, p);
	cpu.pr = GAME_BACK;
	trap(fps, TRAP_FRAME);
	CHECK(cpu.pc == GAME_FRAME);
	step_task(n);
	wr(VAR_RANDOM, 0x1000 + n);
	wr(VAR_STEPS, steps + 1);     /* as the frame's end counts */
	for (i = 0; i < 18; i++)
		before[i] = rd(TASK + 24 + 4 * i);
	other  = rd(TASK2 + 0x20);
	random = rd(VAR_RANDOM);
	cpu.pr = 0x8C066846u;
	trap(fps, TRAP_END);
	again = cpu.pc != GAME_END;
	if (again)
	{
		CHECK(cpu.pc == GAME_DRAW);
		/* (the state says a picture's own draw is on its way) */
		CHECK((rd(MARK) & 0xFFFFFF01u) == 0x494B4101u);
		/* (what the frame's end will count again, taken off) */
		CHECK(rd(VAR_STEPS) == steps);
		seen[0] = rdf(TASK + 0x20);
		seen[1] = rdf(TASK + 0x24);
		/* what is not a field, what stands still, what flips, what
		 * counts in a float's place and the task not known: as they are */
		CHECK(rd(TASK + 0x18) == before[0]);
		CHECK(rd(TASK + 0x1C) == before[1]);
		CHECK(rd(TASK + 0x28) == before[4]);
		CHECK(rd(TASK + 0x38) == before[8]);
		CHECK(rd(TASK + 0x3C) == before[9]);
		CHECK(rd(TASK2 + 0x20) == other);
		if (spoil)
		{
			/* the draw: a random number taken, a variable and its own
			 * state written, the task after it given back to the heap */
			wr(VAR_RANDOM, 0xDEAD);
			wr(TASK + 44, 0x12345678u);
			wr(TASK + 20, 0x8C999990u);
			wr(OTHER, FREE);
			wr(OTHER + 4, 123);
			wr(HEAP_LIST, OTHER);
			wr(HEAP_ROVER, OTHER);
			wr(VAR_LISTS + 8 * 4, 0);
		}
		wr(VAR_STEPS, rd(VAR_STEPS) + 1);
		trap(fps, TRAP_END);
		CHECK(cpu.pc == GAME_END);
	}
	CHECK(!(rd(MARK) & 1));
	/* the state the step and its own draw left, to the bit */
	for (i = 0; i < 18; i++)
		CHECK(rd(TASK + 24 + 4 * i) == before[i]);
	CHECK(rd(TASK2 + 0x20) == other);
	CHECK(rd(VAR_RANDOM) == random);
	CHECK(rd(VAR_STEPS) == steps + 1);
	CHECK(rd(TASK + 20) == 0 && rd(OTHER + 4) == 4 && rd(HEAP_LIST) == FREE
			&& rd(HEAP_ROVER) == FREE && rd(VAR_LISTS + 8 * 4) == TASK);
	wr(VAR_FRAMES, frames + 1);
	return again;
}

/* The table: every draw function once and in order, its fields within
 * a task and on their boundaries, none twice */
static void fields(void)
{
	/* (every draw function of the game is in its program, in order) */
	u32 draw, last = 0;
	unsigned types = 0, floats, angles, angles16, i, j, n;
	const u16 *f;

	for (draw = 0x8C040000u; draw < 0x8C0A0000u; draw += 2)
	{
		f = pdc_patch_ika_fields(draw, &floats, &angles, &angles16);
		if (!f)
			continue;
		CHECK(draw > last);
		last = draw;
		types++;
		n = floats + angles + angles16;
		CHECK(n > 0);
		for (i = 0; i < n; i++)
		{
			CHECK(f[i] >= 24 && f[i] < 0x1000);
			CHECK((f[i] & (i < floats + angles ? 3 : 1)) == 0);
			for (j = 0; j < i; j++)
				CHECK((f[j] & ~3u) != (f[i] & ~3u));
		}
	}
	CHECK(types >= 20);
	CHECK(!pdc_patch_ika_fields(0, &floats, &angles, &angles16));
	CHECK(!pdc_patch_ika_fields(DRAW_UNKNOWN, &floats, &angles, &angles16));
	/* the task of the test's world */
	f = pdc_patch_ika_fields(DRAW_KNOWN, &floats, &angles, &angles16);
	CHECK(f && floats >= 5 && angles + angles16 == 0);
	if (f)
	{
		static const u16 has[5] = { 0x20, 0x24, 0x28, 0x38, 0x3C };

		for (i = 0; i < 5; i++)
		{
			for (j = 0; j < floats && f[j] != has[i]; j++)
				;
			CHECK(j < floats);
		}
		/* (what the world keeps in its task that is no field) */
		for (j = 0; j < floats; j++)
			CHECK(f[j] != 0x18 && f[j] != 0x1C);
	}
	/* the word that crashed the game is no field of its task */
	f = pdc_patch_ika_fields(DRAW_FADE, &floats, &angles, &angles16);
	if (f)
		for (i = 0; i < floats + angles + angles16; i++)
			CHECK((f[i] & ~3u) != 0x18);
}

static u32 fw(float f) { u32 w; memcpy(&w, &f, 4); return w; }

/* The rule, on three words: nothing of it depends on anything else */
static void chooser(void)
{
	u32 w = 0;
	float f;

	/* a float going on: half way, two thirds, one third */
	CHECK(pdc_patch_ika_between(FIELD_FLOAT, fw(100.0f), fw(103.0f), fw(106.0f), 60, 120, &w)
			&& w == fw(104.5f));
	CHECK(pdc_patch_ika_between(FIELD_FLOAT, fw(-1.0f), fw(-4.0f), fw(-7.0f), 60, 90, &w));
	memcpy(&f, &w, 4);
	CHECK(f < -5.99f && f > -6.01f);
	CHECK(pdc_patch_ika_between(FIELD_FLOAT, fw(0.0f), fw(0.5f), fw(1.5f), 30, 90, &w));
	memcpy(&f, &w, 4);
	CHECK(f > 0.83f && f < 0.84f);
	/* the last two words from the game (0x8C1D1540, a float the ship's
	 * draw reads, in stage 1) */
	CHECK(pdc_patch_ika_between(FIELD_FLOAT, 0x4401A000u, 0x44027FBCu, 0x4402E61Cu, 60, 120, &w)
			&& w > 0x44027FBCu && w < 0x4402E61Cu);
	/* as it is: standing still, a start, a turn back, a jump, a wrap */
	CHECK(!pdc_patch_ika_between(FIELD_FLOAT, fw(1.0f), fw(2.0f), fw(2.0f), 60, 120, &w));
	CHECK(!pdc_patch_ika_between(FIELD_FLOAT, fw(2.0f), fw(2.0f), fw(3.0f), 60, 120, &w));
	CHECK(!pdc_patch_ika_between(FIELD_FLOAT, fw(1.0f), fw(2.0f), fw(1.5f), 60, 120, &w));
	CHECK(!pdc_patch_ika_between(FIELD_FLOAT, fw(2.0f), fw(4.0f), fw(50.0f), 60, 120, &w));
	CHECK(!pdc_patch_ika_between(FIELD_FLOAT, fw(0.4f), fw(0.7f), fw(0.0f), 60, 120, &w));
	/* the step's own time, and no time */
	CHECK(!pdc_patch_ika_between(FIELD_FLOAT, fw(100.0f), fw(103.0f), fw(106.0f), 0, 0, &w));
	CHECK(!pdc_patch_ika_between(FIELD_FLOAT, fw(100.0f), fw(103.0f), fw(106.0f), 120, 120, &w));
	/* The game's words that are no floats. The demo's count, steps 3715
	 * to 3722 of its task (0xC740011F is the one the game crashed on):
	 * as floats each is 2^16 times the one before, or no number at all */
	CHECK(!pdc_patch_ika_between(FIELD_FLOAT, 0xD740011Fu, 0xCF40011Fu, 0xC740011Fu, 60, 90, &w));
	CHECK(!pdc_patch_ika_between(FIELD_FLOAT, 0xCF40011Fu, 0xC740011Fu, 0xBF40011Fu, 30, 90, &w));
	CHECK(!pdc_patch_ika_between(FIELD_FLOAT, 0xC740011Fu, 0xBF40011Fu, 0xB740011Fu, 60, 120, &w));
	CHECK(!pdc_patch_ika_between(FIELD_FLOAT, 0xBF40011Fu, 0xB740011Fu, 0xAF40011Fu, 60, 120, &w));
	/* a count of 1 a step in the top byte: four times as far each step */
	CHECK(!pdc_patch_ika_between(FIELD_FLOAT, 0xC540011Fu, 0xC640011Fu, 0xC740011Fu, 60, 120, &w));
	CHECK(!pdc_patch_ika_between(FIELD_FLOAT, 0x4540011Fu, 0x4640011Fu, 0x4740011Fu, 60, 120, &w));
	/* addresses, small whole numbers, a function */
	CHECK(!pdc_patch_ika_between(FIELD_FLOAT, 0x8C9E1FC0u, 0x8C9E2040u, 0x8C9E20C0u, 60, 120, &w));
	CHECK(!pdc_patch_ika_between(FIELD_FLOAT, 1, 2, 3, 60, 120, &w));
	CHECK(!pdc_patch_ika_between(FIELD_FLOAT, 0x8C094128u, 0x8C094194u, 0x8C094200u, 60, 120, &w));

	/* Angles, 0x10000 a turn: the short way round */
	CHECK(pdc_patch_ika_between(FIELD_ANGLE, 0x1000, 0x1100, 0x1200, 60, 120, &w) && w == 0x1180);
	CHECK(pdc_patch_ika_between(FIELD_ANGLE, 0xFFD0, 0xFFF0, 0x0010, 60, 120, &w) && w == 0x0000);
	CHECK(pdc_patch_ika_between(FIELD_ANGLE, 0x0030, 0x0010, 0xFFF0, 60, 120, &w) && w == 0x0000);
	CHECK(pdc_patch_ika_between(FIELD_ANGLE, 0x0030, 0x0010, 0xFFFFFFF0u, 60, 120, &w) && w == 0x0000);
	CHECK(pdc_patch_ika_between(FIELD_ANGLE, 0x1FF00, 0x1FF80, 0x20000, 60, 120, &w) && w == 0x1FFC0);
	CHECK(pdc_patch_ika_between(FIELD_ANGLE, 0x300, 0x200, 0x100, 60, 90, &w) && w == 0x156);
	CHECK(pdc_patch_ika_between(FIELD_ANGLE16, 0xFFD0, 0xFFF0, 0x0010, 60, 120, &w) && w == 0x0000);
	CHECK(pdc_patch_ika_between(FIELD_ANGLE16, 0x8000, 0x8100, 0x8200, 30, 90, &w) && w == 0x8155);
	/* the last two words of each from the game (0x8C1D1530 and
	 * 0x8C1D1534, angles the ship's draw turns by) */
	CHECK(pdc_patch_ika_between(FIELD_ANGLE, 0x0852, 0x0843, 0x0834, 60, 120, &w) && w == 0x083C);
	CHECK(pdc_patch_ika_between(FIELD_ANGLE, 0x27DE, 0x2806, 0x282E, 60, 120, &w) && w == 0x281A);
	/* as it is: a turn back, a quarter of a turn or more in a step, a
	 * jump, a word that is not within a turn and wraps, an address */
	CHECK(!pdc_patch_ika_between(FIELD_ANGLE, 0x1000, 0x1100, 0x1080, 60, 120, &w));
	CHECK(!pdc_patch_ika_between(FIELD_ANGLE, 0x0000, 0x4000, 0x8000, 60, 120, &w));
	CHECK(!pdc_patch_ika_between(FIELD_ANGLE, 0x1000, 0x1010, 0x1800, 60, 120, &w));
	CHECK(!pdc_patch_ika_between(FIELD_ANGLE, 0xC540011Fu, 0xC640011Fu, 0xC740011Fu, 60, 120, &w));
	CHECK(!pdc_patch_ika_between(FIELD_ANGLE, 0x8C9E1FC0u, 0x8C9E2040u, 0x8C9E20C0u, 60, 120, &w) || w == 0x8C9E2080u);
	CHECK(!pdc_patch_ika_between(FIELD_ANGLE16, 0x18000, 0x18100, 0x18200, 60, 120, &w));
	CHECK(!pdc_patch_ika_between(4, 0x1000, 0x1100, 0x1200, 60, 120, &w));

	/* A colour, four bytes each by itself: the ring's fades 8 a step in
	 * its top byte (0x3CFFFFFF is a float of 0.03 to look at, and is
	 * not moved as one) */
	CHECK(pdc_patch_ika_between(FIELD_COLOUR, 0x4CFFFFFFu, 0x44FFFFFFu, 0x3CFFFFFFu, 60, 120, &w)
			&& w == 0x40FFFFFFu);
	CHECK(pdc_patch_ika_between(FIELD_COLOUR, 0x4CFFFFFFu, 0x44FFFFFFu, 0x3CFFFFFFu, 30, 90, &w)
			&& w == 0x42FFFFFFu);
	CHECK(pdc_patch_ika_between(FIELD_COLOUR, 0x10203040u, 0x14203848u, 0x18204050u, 60, 120, &w)
			&& w == 0x16203C4Cu);
	/* as it is: a byte that starts, one that turns back, one that jumps */
	CHECK(!pdc_patch_ika_between(FIELD_COLOUR, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xF7FFFFFFu, 60, 120, &w));
	CHECK(!pdc_patch_ika_between(FIELD_COLOUR, 0x10FFFFFFu, 0x20FFFFFFu, 0x18FFFFFFu, 60, 120, &w));
	CHECK(!pdc_patch_ika_between(FIELD_COLOUR, 0x10FFFFFFu, 0x12FFFFFFu, 0xF0FFFFFFu, 60, 120, &w));
	/* (one byte goes on, another does not: the one is moved) */
	CHECK(pdc_patch_ika_between(FIELD_COLOUR, 0x10FF0000u, 0x20FF0000u, 0x30FF00FFu, 60, 120, &w)
			&& w == 0x28FF00FFu);
}

/* A state saved in the middle of a picture's own draw, and loaded */
static void states(void)
{
	float seen[2];
	u32 before[18], random, heap[3];
	unsigned i, fps;

	for (fps = 0; fps <= 120; fps += 120)
	{
		world();
		wr(VAR_FRAMES, 700);
		step_task(0);
		CHECK(!step_blank(120, 3001, 1, 0, seen));
		CHECK(step_blank(120, 3003, 2, 0, seen));
		/* the third step, and its picture's own draw begun */
		wr(VAR_VBLANKS, 3005);
		cpu.pr = GAME_BACK;
		trap(120, TRAP_FRAME);
		step_task(3);
		wr(VAR_RANDOM, 0x2003);
		wr(VAR_STEPS, 77);
		for (i = 0; i < 18; i++)
			before[i] = rd(TASK + 24 + 4 * i);
		random  = rd(VAR_RANDOM);
		heap[0] = rd(HEAP_LIST);
		heap[1] = rd(HEAP_LIST + 4);
		heap[2] = rd(HEAP_ROVER);
		cpu.pr = 0x8C066846u;
		trap(120, TRAP_END);
		CHECK(cpu.pc == GAME_DRAW && rdf(TASK + 0x20) == 107.5f && rd(VAR_STEPS) == 76);
		/* the draw's first part: a random number, a block of the heap taken */
		wr(VAR_RANDOM, 0xBEEF);
		wr(HEAP_ROVER, OTHER);
		/* the state is saved here: the game as the step left it, and the
		 * word that says a draw is on its way */
		ika->settle();
		for (i = 0; i < 18; i++)
			CHECK(rd(TASK + 24 + 4 * i) == before[i]);
		CHECK(rd(VAR_RANDOM) == random && rd(VAR_STEPS) == 77);
		CHECK((rd(MARK) & 0xFFFFFF01u) == 0x494B4101u);
		CHECK(rd(MARK + 4) == heap[0] && rd(MARK + 8) == heap[1] && rd(MARK + 12) == heap[2]);
		/* loaded in another session, the option on or off: the rest of
		 * the draw (the block given back, more random numbers, the
		 * frame's count) is put back at its end */
		ika->loaded(fps);
		{
			/* (off: the trap at the draw's end stays until it has ended) */
			size_t n = 0;
			const pdc_patch_write_t *w = ika->fps_unlock(0, &n);
			const pdc_patch_write_t *c = find(w, n, 0x8C0668F8u);

			CHECK(c && c->value == (fps ? GAME_END : TRAP_END));
		}
		wr(VAR_RANDOM, 0xF00D);
		wr(TASK + 0x20, 0x55555555u);
		wr(VAR_STEPS, rd(VAR_STEPS) + 1);
		trap(fps, TRAP_END);
		CHECK(cpu.pc == GAME_END);
		for (i = 0; i < 18; i++)
			CHECK(rd(TASK + 24 + 4 * i) == before[i]);
		CHECK(rd(VAR_RANDOM) == random && rd(VAR_STEPS) == 77);
		CHECK(rd(HEAP_LIST) == heap[0] && rd(HEAP_LIST + 4) == heap[1] && rd(HEAP_ROVER) == heap[2]);
		CHECK(!(rd(MARK) & 1));
		{
			size_t n = 0;
			const pdc_patch_write_t *w = ika->fps_unlock(0, &n);
			const pdc_patch_write_t *c = find(w, n, 0x8C0668F8u);

			CHECK(c && c->value == GAME_END);
		}
		/* and nothing is known of the steps before the load: the next
		 * step's picture is its own, and the one after has two steps */
		wr(VAR_FRAMES, rd(VAR_FRAMES) + 1);
		if (fps)
		{
			CHECK(!step_blank(120, 3007, 4, 0, seen));
			CHECK(step_blank(120, 3009, 5, 1, seen));
			CHECK(seen[0] == 113.5f);
		}
	}

	/* a load with no draw on its way: what was kept is dropped, and the
	 * game's memory is not touched */
	world();
	wr(VAR_FRAMES, 700);
	step_task(0);
	CHECK(!step_blank(120, 3001, 1, 0, seen));
	CHECK(step_blank(120, 3003, 2, 0, seen));
	for (i = 0; i < 18; i++)
		before[i] = rd(TASK + 24 + 4 * i);
	ika->settle();
	ika->loaded(120);
	for (i = 0; i < 18; i++)
		CHECK(rd(TASK + 24 + 4 * i) == before[i]);
	CHECK(!step_blank(120, 3005, 3, 0, seen));
	CHECK(step_blank(120, 3007, 4, 0, seen));
	CHECK(seen[0] == 110.5f);
}

static void pictures(void)
{
	float seen[2];
	u32 word;

	/* 120: steps on the odd vertical blanks, their pictures half a step
	 * before them. A number is known to move from its second step on. */
	world();
	wr(VAR_FRAMES, 500);
	step_task(0);
	CHECK(!step_blank(120, 3001, 1, 0, seen));
	CHECK(step_blank(120, 3003, 2, 0, seen));
	CHECK(seen[0] == 104.5f && seen[1] == 3.0f);
	CHECK(step_blank(120, 3005, 3, 1, seen));
	CHECK(seen[0] == 107.5f);      /* between 106 and 109 */
	CHECK(seen[1] == 50.0f);       /* the jump is drawn where it is */

	/* the vertical blank between two steps: the frame entered where it
	 * draws, to return to the loop through TRAP_DRAWN with 0 */
	wr(VAR_VBLANKS, 3006);
	cpu.r[15] = 0x8C00EFF8u;
	cpu.pr    = GAME_BACK;
	word      = rd(TASK + 0x20);
	trap(120, TRAP_FRAME);
	CHECK(cpu.pc == GAME_DRAW && cpu.r[15] == 0x8C00EFF4u && rd(0x8C00EFF4u) == TRAP_DRAWN);
	CHECK(rd(TASK + 0x20) == word);
	wr(TASK + 0x20, 0);            /* (the draw's own writes) */
	wr(VAR_RANDOM, 1);
	trap(120, TRAP_END);
	CHECK(cpu.pc == GAME_END && rd(TASK + 0x20) == word && rd(VAR_RANDOM) == 0x1003);
	cpu.r[0] = 9;
	trap(120, TRAP_DRAWN);
	CHECK(cpu.pc == GAME_BACK && cpu.pr == GAME_BACK && cpu.r[0] == 0);
	/* A turn that follows one with a picture and no step makes a step,
	 * on whatever vertical blank it comes (a picture that outlasted its
	 * own): its pads are read and the drive's state is looked at */
	wr(VAR_VBLANKS, 3008);
	cpu.pr = GAME_BACK;
	trap(120, TRAP_SERVICE);
	CHECK(cpu.pc == GAME_SERVICE);
	trap(120, TRAP_PADS);
	CHECK(cpu.pc == GAME_PADS);
	trap(120, TRAP_FRAME);
	CHECK(cpu.pc == GAME_FRAME);
	step_task(4);
	trap(120, TRAP_END);
	CHECK(cpu.pc == GAME_END);
	wr(VAR_FRAMES, rd(VAR_FRAMES) + 1);
	/* (and the turn after that one is its vertical blank's again) */
	wr(VAR_VBLANKS, 3010);
	cpu.pr = GAME_BACK;
	trap(120, TRAP_PADS);
	CHECK(cpu.pc == GAME_BACK);
	/* the paused game's frame for the paused game */
	wr(VAR_PAUSE, 1);
	cpu.r[15] = 0x8C00EFF8u;
	trap(120, TRAP_FRAME);
	CHECK(cpu.pc == GAME_PAUSED);
	trap(120, TRAP_END);
	trap(120, TRAP_DRAWN);
	wr(VAR_PAUSE, 0);
	wr(VAR_VBLANKS, 3011);
	cpu.pr = GAME_BACK;
	trap(120, TRAP_FRAME);
	CHECK(cpu.pc == GAME_FRAME);
	trap(120, TRAP_END);
	wr(VAR_FRAMES, rd(VAR_FRAMES) + 1);
	wr(VAR_VBLANKS, 3012);
	/* a change of screen due: no picture of tasks that are to go */
	wr(VAR_SCREEN, 4);
	cpu.pr = GAME_BACK;
	cpu.r[0] = 9;
	trap(120, TRAP_FRAME);
	CHECK(cpu.pc == GAME_BACK && cpu.r[0] == 0);
	wr(VAR_SCREEN, 0);

	/* 90: of three vertical blanks the first two step, their pictures two
	 * thirds and one third of a step before */
	world();
	wr(VAR_FRAMES, 800);
	step_task(0);
	CHECK(!step_blank(90, 9001, 1, 0, seen));
	CHECK(step_blank(90, 9002, 2, 0, seen));
	CHECK(step_blank(90, 9004, 3, 1, seen));
	CHECK(seen[0] > 107.99f && seen[0] < 108.01f);   /* 106 + 3 * 2/3 */
	CHECK(step_blank(90, 9005, 4, 1, seen));
	CHECK(seen[0] > 109.99f && seen[0] < 110.01f);   /* 109 + 3 * 1/3 */

	/* 60 and off: the frame and its end are the game's */
	world();
	step_task(0);
	CHECK(!step_blank(60, 100, 1, 0, seen));
	CHECK(!step_blank(60, 101, 2, 0, seen));
	CHECK(!step_blank(60, 102, 3, 0, seen));
	CHECK(!step_blank(0, 103, 4, 0, seen));

	/* a heap that is not as it is known: no picture's own draw */
	world();
	wr(VAR_FRAMES, 900);
	step_task(0);
	CHECK(!step_blank(120, 3001, 1, 0, seen));
	CHECK(step_blank(120, 3003, 2, 0, seen));
	wr(OTHER + 4, 0);
	wr(VAR_VBLANKS, 3005);
	trap(120, TRAP_FRAME);
	step_task(3);
	trap(120, TRAP_END);
	CHECK(cpu.pc == GAME_END && rdf(TASK + 0x20) == 109.0f);
	wr(VAR_FRAMES, rd(VAR_FRAMES) + 1);
	wr(VAR_VBLANKS, 3006);
	cpu.pr = GAME_BACK;
	trap(120, TRAP_FRAME);
	CHECK(cpu.pc == GAME_BACK);
}

/* The ring an explosion spreads (draw function 0x8C08163C): its points
 * are in a block of the heap beside the task, which has their address
 * at 0x7C and their count at 0x1A. For a picture between two steps the
 * points' floats and colours are moved as a task's fields are, and put
 * back after it. */
#define RING        (HEAP + 32)
#define RING_POINTS (HEAP + 0xC0 + 32)
static void ring_step(unsigned n)
{
	unsigned i;

	for (i = 0; i < 2; i++)
	{
		const u32 at = RING_POINTS + 24 * i;

		wrf(at, 10.0f + 2.0f * (float)n + (float)i);     /* x: 2 a step */
		wrf(at + 4, 5.0f);                               /* y: still */
		wrf(at + 8, 0.0f);
		wrf(at + 12, 0.25f * (float)i);                  /* u */
		wrf(at + 16, 0.5f + 0.125f * (float)n);          /* v */
		wr(at + 20, ((0x7Fu - 8 * n) << 24) | 0xFFFFFFu);  /* its colour fades */
	}
}

static void ring(void)
{
	unsigned n, i;
	u32 before[12];

	memset(mem, 0, MEM_SIZE);
	program();
	wr(HEAP_BASE, HEAP);
	wr(HEAP_SIZE, 0x1000);
	wr(HEAP + 4, 6);                 /* the task: 160 bytes of its own */
	wr(HEAP + 0xC0 + 4, 3);          /* the points: two of 24 bytes */
	wr(HEAP + 0x120, HEAP_LIST);
	wr(HEAP + 0x120 + 4, (0x1000 - 0x120) / 32);
	wr(HEAP_LIST, HEAP + 0x120);
	wr(HEAP_ROVER, HEAP + 0x120);
	wr(VAR_LISTS + 8 * 4, RING);
	wr(VAR_LISTS + 8 * 4 + 4, RING);
	wr(RING + 4, 0x8C0818CCu);
	wr(RING + 8, DRAW_FADE);
	wr(RING + 0x7C, RING_POINTS);
	mem[(RING + 0x1A) - 0x8C000000u] = 2;
	ika->loaded(0);
	wr(VAR_FRAMES, 700);
	ring_step(0);
	for (n = 1; n <= 3; n++)
	{
		const u32 p = 5001 + 2 * (n - 1);

		wr(VAR_VBLANKS, p);
		cpu.pr = GAME_BACK;
		trap(120, TRAP_FRAME);
		CHECK(cpu.pc == GAME_FRAME);
		ring_step(n);
		for (i = 0; i < 12; i++)
			before[i] = rd(RING_POINTS + 4 * i);
		cpu.pr = 0x8C066846u;
		trap(120, TRAP_END);
		/* (known to move from the second step on) */
		CHECK((cpu.pc == GAME_DRAW) == (n >= 2));
		if (cpu.pc == GAME_DRAW)
		{
			/* half a step before: x and v, and the colour's top byte */
			CHECK(rdf(RING_POINTS) == 10.0f + 2.0f * (float)n - 1.0f);
			CHECK(rdf(RING_POINTS + 24) == 11.0f + 2.0f * (float)n - 1.0f);
			CHECK(rdf(RING_POINTS + 4) == 5.0f && rdf(RING_POINTS + 12) == 0.0f);
			CHECK(rdf(RING_POINTS + 16) == 0.5f + 0.125f * (float)n - 0.0625f);
			CHECK(rd(RING_POINTS + 20) == ((((0x7Fu - 8 * n) + 4) << 24) | 0xFFFFFFu));
			wr(RING_POINTS + 8, 0x12345678u);     /* (the draw's own writes) */
			trap(120, TRAP_END);
			CHECK(cpu.pc == GAME_END);
		}
		for (i = 0; i < 12; i++)
			CHECK(rd(RING_POINTS + 4 * i) == before[i]);
		wr(VAR_FRAMES, rd(VAR_FRAMES) + 1);
	}
	/* a count of points its block does not hold, an address that is no
	 * block: nothing of it is touched, and the task's fields still are */
	mem[(RING + 0x1A) - 0x8C000000u] = 200;
	for (n = 4; n <= 6; n++)
	{
		wr(VAR_VBLANKS, 5001 + 2 * (n - 1));
		cpu.pr = GAME_BACK;
		trap(120, TRAP_FRAME);
		ring_step(n);
		if (n == 6)
			wr(RING + 0x7C, 0x8C000004u);
		for (i = 0; i < 12; i++)
			before[i] = rd(RING_POINTS + 4 * i);
		trap(120, TRAP_END);
		for (i = 0; i < 12; i++)
			CHECK(rd(RING_POINTS + 4 * i) == before[i]);
		if (cpu.pc != GAME_END)
			trap(120, TRAP_END);
		CHECK(cpu.pc == GAME_END);
		wr(VAR_FRAMES, rd(VAR_FRAMES) + 1);
	}
}

/* The stock game's slowdown. One turn of the loop at vertical blank p,
 * its step and its own draw taking @cost of the scheduler's time (a
 * picture's own draw, when one is made, a blank's worth more, which is
 * not counted). Returns whether the turn made a step. */
#define STOCK_BLANK 3336666u
static int turn(unsigned fps, u32 p, u32 cost)
{
	int stepped;

	wr(VAR_VBLANKS, p);
	cpu.pr = 0x8C056BBCu;
	trap(fps, TRAP_SERVICE);
	stepped = cpu.pc == GAME_SERVICE;
	cpu.pr = 0x8C056BA0u;
	trap(fps, TRAP_PADS);
	CHECK((cpu.pc == GAME_PADS) == stepped);
	cpu.r[15] = 0x8C00EFF8u;
	cpu.pr    = GAME_BACK;
	trap(fps, TRAP_FRAME);
	CHECK((cpu.pc == GAME_FRAME) == stepped);
	if (stepped)
	{
		step_task(rd(VAR_FRAMES) & 0xFF);
		clock_now += cost;
		cpu.pr = 0x8C066846u;
		trap(fps, TRAP_END);
		if (cpu.pc != GAME_END)
		{
			clock_now += STOCK_BLANK;
			trap(fps, TRAP_END);
		}
		CHECK(cpu.pc == GAME_END);
		wr(VAR_FRAMES, rd(VAR_FRAMES) + 1);
	}
	else if (cpu.pc == GAME_DRAW)
	{
		clock_now += 5 * STOCK_BLANK;      /* (a picture alone: never counted) */
		trap(fps, TRAP_END);
		CHECK(cpu.pc == GAME_END);
		trap(fps, TRAP_DRAWN);
	}
	trap(fps, TRAP_LOOP);
	CHECK(cpu.pc == GAME_WAIT);
	clock_now += 12345;
	return stepped;
}

/* How many steps the vertical blanks from p on make, to n of them */
static unsigned turns(unsigned fps, u32 p, unsigned n, u32 cost)
{
	unsigned made = 0;

	while (n--)
		made += (unsigned)turn(fps, p++, cost);
	return made;
}

static void slowdown(void)
{
	static const unsigned rates[2] = { 90, 120 };
	unsigned r;

	/* As the title ships the steps are not held back: sixty a second
	 * whatever a turn takes, and nothing is written of a count */
	world();
	clock_now = 77;
	wr(VAR_FRAMES, 900);
	CHECK(turns(120, 1200, 120, 0x7FFFFFFFu) == 60);
	CHECK(turns(90, 1800, 90, 0x7FFFFFFFu) == 60);
	CHECK(!(rd(MARK) & 0x1C) && rd(0x8C037054u) == 0 && rd(0x8C037058u) == 0 && rd(0x8C03705Cu) == 0);
	pdc_patch_ika_slowdown = 1;

	for (r = 0; r < 2; r++)
	{
		const unsigned fps = rates[r], percent = ika->cpu_percent(fps);
		/* a turn the stock SH4 takes a third of a vertical blank for,
		 * 1.5 and 2.5 of them, in the scheduler's time at this speed */
		const u32 light = STOCK_BLANK / 3 * 100 / percent;
		const u32 late1 = (u32)((u64)STOCK_BLANK * 150 / percent);
		const u32 late2 = (u32)((u64)STOCK_BLANK * 250 / percent);
		u32 p = 10 * fps;                 /* (a whole second: the sixtieths begin) */

		world();
		clock_now = 0xFFFF0000u;          /* (the count wraps in 32 bits) */
		wr(VAR_FRAMES, 900);
		/* sixty steps a second while no turn is late */
		CHECK(turns(fps, p, fps, light) == 60);
		p += fps;
		/* a late turn: the stock game loses a sixtieth, and so the step
		 * after it is one sixtieth later */
		CHECK(turn(fps, p + 1, late1));
		CHECK(turns(fps, p + 2, fps - 1, light) == 58);
		p += fps;
		/* two sixtieths for one of 2.5 vertical blanks, and each late
		 * turn of several costs its own */
		CHECK(turn(fps, p + 1, late2));
		CHECK(turns(fps, p + 2, fps - 1, light) == 57);
		p += fps;
		CHECK(turns(fps, p, fps, late1) == 30);
		p += fps;
		/* what is owed is in the game's memory: a core that loads the
		 * state owes the same, with nothing kept on the host */
		CHECK(turn(fps, p + 1, late2));
		ika->settle();
		ika->loaded(fps);
		CHECK(turns(fps, p + 2, fps - 1, light) == 57);
		p += fps;
		/* loaded at the game's own rate, nothing is owed any more */
		CHECK(turn(fps, p + 1, late2));
		ika->loaded(0);
		CHECK(!(rd(MARK) & 0xC));
		CHECK(turns(fps, p + 2, fps - 1, light) == 59);
		p += fps;
		/* a turn can cost five seconds at most: the game goes on */
		CHECK(turn(fps, p + 1, 0x7FFFFFFFu));
		CHECK(turns(fps, p + 2, 6 * fps, light) == 60);
		p += 7 * fps;
		/* the other loops' wait (loading): late, it returns a sixtieth
		 * later too */
		CHECK(turn(fps, p + 1, light));
		wr(VAR_VBLANKS, p + 2);
		trap(fps, TRAP_SERVICE);
		trap(fps, TRAP_PADS);
		cpu.pr = GAME_BACK;
		trap(fps, TRAP_FRAME);
		if (cpu.pc != GAME_FRAME)
		{
			/* (90: the next vertical blank has the step) */
			trap(fps, TRAP_END);
			trap(fps, TRAP_DRAWN);
			trap(fps, TRAP_LOOP);
			wr(VAR_VBLANKS, p + 3);
			trap(fps, TRAP_SERVICE);
			trap(fps, TRAP_PADS);
			cpu.pr = GAME_BACK;
			trap(fps, TRAP_FRAME);
		}
		CHECK(cpu.pc == GAME_FRAME);
		{
			const u32 k0 = rd(VAR_VBLANKS);
			unsigned waited = 0, q;

			clock_now += late1;
			cpu.r[15] = 0x8C00EF00u;
			cpu.pr    = 0x8C066450u;
			trap(fps, TRAP_WAIT);
			CHECK(cpu.pc == GAME_WAIT && cpu.pr == TRAP_WAITED);
			for (q = 1; q < 12; q++)
			{
				wr(VAR_VBLANKS, k0 + q);
				trap(fps, TRAP_WAITED);
				if (cpu.pc != GAME_WAIT)
					break;
				waited++;
			}
			CHECK(cpu.pc == 0x8C066450u && cpu.r[15] == 0x8C00EF00u);
			/* two sixtieths on: three vertical blanks at 90, four at 120 */
			CHECK(waited + 1 == 2 * fps / 60);
		}
	}
	/* A file read in a turn takes the disc's time, which the SH4's speed
	 * does not shorten: 2.5 vertical blanks of reading at 120 are 2.5 of
	 * the stock game's, two sixtieths lost, not seven. The read is run
	 * through two traps that keep the caller's return on the stack. */
	world();
	clock_now = 5000;
	wr(VAR_FRAMES, 900);
	CHECK(turns(120, 1200, 120, 1000) == 60);
	wr(VAR_VBLANKS, 1321);
	trap(120, TRAP_SERVICE);
	trap(120, TRAP_PADS);
	cpu.pr = GAME_BACK;
	trap(120, TRAP_FRAME);
	CHECK(cpu.pc == GAME_FRAME);
	cpu.r[15] = 0x8C00EE00u;
	cpu.pr    = 0x8C067144u;
	trap(120, TRAP_READ);
	CHECK(cpu.pc == GAME_READ && cpu.pr == TRAP_READ_END && cpu.r[15] == 0x8C00EDF8u
			&& rd(0x8C00EDFCu) == 0x8C067144u);
	/* (a read within it is the same read's time: the other read) */
	cpu.r[15] = 0x8C00ED00u;
	cpu.pr    = 0x8C041000u;
	trap(120, TRAP_READ2);
	CHECK(cpu.pc == GAME_READ2 && cpu.pr == TRAP_READ_END && cpu.r[15] == 0x8C00ECF8u);
	clock_now += STOCK_BLANK;
	trap(120, TRAP_READ_END);
	CHECK(cpu.pc == 0x8C041000u && cpu.r[15] == 0x8C00ED00u);
	cpu.r[15] = 0x8C00EDF8u;
	clock_now += (u32)((u64)STOCK_BLANK / 2);
	clock_now += STOCK_BLANK;
	trap(120, TRAP_READ_END);
	CHECK(cpu.pc == 0x8C067144u && cpu.pr == 0x8C067144u && cpu.r[15] == 0x8C00EE00u);
	trap(120, TRAP_END);
	if (cpu.pc != GAME_END)
		trap(120, TRAP_END);
	wr(VAR_FRAMES, rd(VAR_FRAMES) + 1);
	trap(120, TRAP_LOOP);
	/* (the wait returns when the read is over: five vertical blanks on) */
	CHECK(turns(120, 1326, 115, 1000) == 57);
	/* off: the read itself, and the end of one a state saved with the
	 * option on was in */
	cpu.r[15] = 0x8C00EE00u;
	cpu.pr    = 0x8C067144u;
	trap(0, TRAP_READ);
	CHECK(cpu.pc == GAME_READ && cpu.pr == 0x8C067144u && cpu.r[15] == 0x8C00EE00u);
	cpu.r[15] -= 8;
	wr(cpu.r[15], 0);
	wr(cpu.r[15] + 4, 0x8C064B50u);
	trap(0, TRAP_READ_END);
	CHECK(cpu.pc == 0x8C064B50u && cpu.r[15] == 0x8C00EE00u);

	/* at the game's own rate and at 60 nothing is counted or held */
	world();
	CHECK(turns(60, 600, 60, 0x7FFFFFFFu) == 60);
	CHECK(turns(0, 700, 60, 0x7FFFFFFFu) == 60);
	CHECK(rd(MARK) == 0 && rd(0x8C037054u) == 0 && rd(0x8C037058u) == 0 && rd(0x8C03705Cu) == 0);
	pdc_patch_ika_slowdown = 0;
}

/* ---- Code Optimizations: the models' geometry ----
 *
 * The six routines' own instructions (the disc's, below; ika_disc.sh
 * holds them to its boot file), run by a small SH4 of the test's with the
 * core's arithmetic, against the traps, from the same memory and
 * registers: every byte of memory, every register (the FPU's both banks,
 * FPUL, MACL, T, FPSCR), and the store queues' sends and words the same
 * after. Random models, strips, lights and views, with the floats' odd
 * values among them. The strips near the eye call the game's cut, which
 * the trap leaves to the SH4 and goes on from where it returns: here a
 * cut of the test's own (it sends a block, moves the store queue on and
 * changes what a call may change), run both ways. Where a trap leaves a
 * call to the game (memory not taken, a count of 0, the strips not to
 * the store queues, the store queues not there, a strip of two, too many
 * lights) it does the routine's first instruction, and the routine run
 * on from there leaves the same. And a broken result (a register, a
 * byte, an FPU register, T, FPUL, a block sent) is found. */
#include <math.h>
#include "hw/sh4/sh4_fmac.h"

#define IT_NEAR       0x8C018F1Cu
#define IT_NEAR_BACK  0x8C01910Cu
#define IT_CUT        0x8C019140u
#define IT_STRIP      0x8C0196FCu
#define IT_V          0x8C019890u
#define IT_VN         0x8C019B60u
#define IT_STRIP2     0x8C01B500u
#define IT_VL         0x8C01BE98u
#define IT_LIGHTS     0x8C122710u
#define IT_VIEW       0x8C10AF34u
#define IT_COUNTS     0x8C10AFACu

/* 0x8C018F1C to 0x8C019140: the strips near the eye, to the cut */
static const u16 it_near_code[274] =
{
	0xD181, 0xFFFB, 0xFFEB, 0xFFDB, 0xFFCB, 0x2FE6, 0x2FD6, 0x2FC6, 0x2FB6, 0x2FA6, 0x2F96, 0x2F86,
	0x4F22, 0x6243, 0x7206, 0x0283, 0x6363, 0x2319, 0xE2F2, 0x462D, 0xE203, 0x2629, 0x4600, 0xE100,
	0xE200, 0xD876, 0xD976, 0xF34C, 0xF29D, 0x6A45, 0x6B45, 0x4B08, 0x6045, 0x4B08, 0x405A, 0x3B5C,
	0x6045, 0x0B83, 0x4A11, 0x8900, 0x6AAB, 0x32AC, 0x7AFE, 0xEE00, 0xFA2D, 0xFA32, 0x405A, 0xFB2D,
	0xFB32, 0xE008, 0xF5B6, 0x6C45, 0x4C08, 0x6045, 0x4C08, 0x405A, 0x3C5C, 0x6045, 0x0C83, 0xFC2D,
	0xFC32, 0x405A, 0xFD2D, 0xFD32, 0xE008, 0xF7C6, 0x6D45, 0x4D08, 0x6045, 0x4D08, 0x405A, 0x3D5C,
	0x6045, 0xFE2D, 0x0D83, 0xFE32, 0xF08D, 0x405A, 0xF505, 0xFF2D, 0xE008, 0xFF32, 0x8F30, 0xF9D6,
	0xF705, 0x8B2D, 0xF905, 0x8B2B, 0xF525, 0x8929, 0xF725, 0x8927, 0xF925, 0x8925, 0x2EE8, 0x7720,
	0x8B10, 0x60B3, 0xF609, 0xF409, 0x7004, 0xF009, 0xF10C, 0xF3FD, 0xF121, 0xF70B, 0xF7AB, 0x7E01,
	0xF74B, 0xF3FD, 0xF76B, 0x2786, 0x0783, 0x7740, 0x60C3, 0xF409, 0xF609, 0x7004, 0xF009, 0xF10C,
	0xF3FD, 0xF121, 0xF70B, 0xF7CB, 0x7E01, 0xF76B, 0xF3FD, 0xF74B, 0x2786, 0x0783, 0xA023, 0x7720,
	0x2EE8, 0x8913, 0x60C3, 0xF409, 0xF609, 0x7004, 0xF009, 0x7720, 0xF10C, 0xF3FD, 0xF121, 0xF70B,
	0xF7CB, 0x31EC, 0xF76B, 0xEE00, 0xF3FD, 0x7101, 0xF74B, 0x2796, 0x0783, 0x7720, 0xF08D, 0xF505,
	0x8B01, 0xF255, 0x8944, 0xF705, 0x8B01, 0xF275, 0x8940, 0xF905, 0x8B01, 0xF295, 0x893C, 0x6BC3,
	0x346C, 0x6CD3, 0x7406, 0xF3FD, 0x0483, 0xFACC, 0x74FA, 0xFCEC, 0xF3FD, 0x4A10, 0xF57C, 0x8F8D,
	0xF79C, 0x2EE8, 0x8912, 0x60D3, 0xF409, 0xF809, 0x7004, 0xF009, 0x7720, 0xF10C, 0xF3FD, 0xF121,
	0xF70B, 0xF7EB, 0x31EC, 0xF78B, 0xF3FD, 0xF74B, 0x2796, 0x7101, 0x0783, 0x7720, 0x4310, 0x8901,
	0xAF4F, 0x0009, 0xD31D, 0xD41E, 0x6532, 0x6642, 0x351C, 0x362C, 0x2352, 0x2462, 0x6073, 0x4F26,
	0x68F6, 0x69F6, 0x6AF6, 0x6BF6, 0x6CF6, 0x6DF6, 0x6EF6, 0xFCF9, 0xFDF9, 0xFEF9, 0x000B, 0xFFF9,
	0x2F66, 0x2F56, 0x2F46, 0x2F36, 0x2F26, 0x2F16, 0xFF3B, 0xFF7B, 0xFF9B, 0xD010, 0xF4AC, 0xF5BC,
	0xF6CC, 0xF7DC, 0xF8EC, 0xF9FC, 0x64B3, 0x65C3, 0x400B, 0x66D3, 0xF9F9, 0xF7F9, 0xF3F9, 0x61F6,
	0x62F6, 0x63F6, 0x64F6, 0x65F6, 0x66F6, 0xF29D, 0xAFA3, 0x6703, 0x3FFF, 0x0000, 0x0000, 0xE000,
	0x0000, 0xF000, 0xAFB0, 0x8C10, 0xAFAC, 0x8C10, 0x9140, 0x8C01, 0x000B, 0x0009
};
/* 0x8C0196FC to 0x8C019810: the chunk strips */
static const u16 it_strip_code[138] =
{
	0x2FA6, 0x2F96, 0x2F86, 0x6363, 0xC73D, 0x6106, 0x2319, 0xE2F2, 0x462D, 0xE203, 0xE100, 0x2629,
	0xF509, 0x4600, 0xFA08, 0xE000, 0xFB9D, 0x6245, 0x6845, 0x4808, 0x6945, 0x4808, 0x495A, 0x4211,
	0xF62D, 0x385C, 0xF642, 0x0883, 0x8900, 0x622B, 0x6945, 0x302C, 0x495A, 0xF189, 0xF72D, 0xF289,
	0xF742, 0x312C, 0xF389, 0x72FE, 0xF889, 0x6845, 0x4808, 0xF05C, 0x4808, 0xF98C, 0xF3FD, 0x385C,
	0x0883, 0xF9B1, 0x7720, 0xF78B, 0x6945, 0xF76B, 0x495A, 0xF72B, 0xF62D, 0xF70B, 0xF642, 0x0783,
	0x7720, 0xF3FD, 0x6945, 0xF189, 0x495A, 0xF289, 0xF72D, 0xF389, 0xF742, 0xF889, 0xF98C, 0x6845,
	0x4808, 0x6945, 0x4808, 0x6A45, 0x385C, 0xF3FD, 0x0883, 0xF9B1, 0x7720, 0xF78B, 0x495A, 0xF76B,
	0xF62D, 0xF72B, 0xF642, 0xF70B, 0x4A5A, 0xF72D, 0x0783, 0xF3FD, 0x346C, 0xF189, 0x7720, 0xF289,
	0xF742, 0xF389, 0x4210, 0xF889, 0x8FE1, 0xF98C, 0x7720, 0xF0AC, 0xF9B1, 0xF3FD, 0xF78B, 0xF76B,
	0x4310, 0xF72B, 0xF70B, 0x0783, 0xF3FD, 0x8F9E, 0x7720, 0xD209, 0xD309, 0x6422, 0x6532, 0x340C,
	0x351C, 0x2242, 0x2352, 0x6073, 0x68F6, 0x69F6, 0x000B, 0x6AF6, 0x3FFF, 0x0000, 0x0000, 0xE000,
	0x0000, 0xF000, 0xAFB0, 0x8C10, 0xAFAC, 0x8C10
};
/* 0x8C019890 to 0x8C019C24: the chunk vertices, plain and lit (and a kind between, not used here) */
static const u16 it_v_code[458] =
{
	0x7414, 0x6146, 0x6346, 0x6746, 0x0383, 0x6246, 0x6533, 0xD419, 0x7510, 0xF849, 0xF949, 0xFA49,
	0xFB49, 0x0583, 0xE000, 0xE600, 0xF439, 0xF539, 0x7510, 0xF639, 0xF79D, 0xF5FD, 0x0583, 0xF09D,
	0xF64D, 0xF063, 0xF19D, 0x7210, 0xF615, 0xF139, 0x8900, 0x7601, 0xF2AC, 0xF482, 0xF3BC, 0xF592,
	0xF3FD, 0xF24E, 0x7001, 0xF35E, 0xC801, 0xF20B, 0x8F03, 0xF22B, 0x0793, 0x7720, 0x0283, 0x4110,
	0xF3FD, 0x8FDD, 0x7210, 0xC801, 0x8901, 0x0793, 0x0283, 0x000B, 0x6063, 0x0000, 0xAF34, 0x8C10,
	0x000B, 0x0009, 0xFFFB, 0xFFEB, 0xFFDB, 0xFFCB, 0xFC49, 0xFD49, 0xFE49, 0xFF8D, 0xF3FD, 0xF01C,
	0xF23C, 0xF3ED, 0xF45C, 0xF67C, 0xF7ED, 0xF89C, 0xFABC, 0xFBED, 0xF3FD, 0xFC3C, 0xFD7C, 0xFEBC,
	0xF049, 0xFF49, 0x6146, 0xFC02, 0x6346, 0xFD02, 0x6746, 0x0383, 0x6246, 0x6533, 0xFE02, 0xD41F,
	0x751C, 0xF049, 0xF149, 0xF249, 0xF349, 0x0583, 0xE000, 0xE600, 0xF439, 0xF539, 0xF639, 0xF79D,
	0xF5FD, 0xF839, 0xF939, 0xFA39, 0xFB9D, 0xFBED, 0xF79D, 0xF64D, 0x751C, 0xF763, 0x0583, 0x7304,
	0xFBF5, 0x7210, 0x8900, 0xFBFC, 0xF2BB, 0xFB9D, 0xF6B5, 0x8900, 0x7601, 0xF512, 0xF402, 0xF572,
	0xF27B, 0xF472, 0xF530, 0x7001, 0xF25B, 0xC801, 0xF420, 0x8F03, 0xF24B, 0x0793, 0x7720, 0x0283,
	0x4110, 0x8FD5, 0x7210, 0xC801, 0x8901, 0x0793, 0x0283, 0xFCF9, 0xFDF9, 0xFEF9, 0xFFF9, 0x000B,
	0x6063, 0x0000, 0xAF34, 0x8C10, 0x000B, 0x0009, 0x7414, 0x6146, 0x6346, 0x6746, 0x0383, 0x6246,
	0x6533, 0x7510, 0xD418, 0xF849, 0xF949, 0xFA49, 0xFB49, 0x0583, 0xE000, 0xE600, 0xF439, 0xF539,
	0x751C, 0xF639, 0xF79D, 0xF5FD, 0x0583, 0xF09D, 0xF64D, 0x730C, 0xF063, 0xF29D, 0x7210, 0xF625,
	0xF139, 0x8900, 0x7601, 0xF2AC, 0xF482, 0xF3BC, 0xF592, 0xF3FD, 0xF24E, 0x7001, 0xF35E, 0xC801,
	0xF20B, 0x8F03, 0xF22B, 0x0793, 0x7720, 0x0283, 0x4110, 0xF3FD, 0x8FDC, 0x7210, 0xC801, 0x8901,
	0x0793, 0x0283, 0x000B, 0x6063, 0xAF34, 0x8C10, 0x000B, 0x0009, 0xFFFB, 0xFFEB, 0xFFDB, 0xFFCB,
	0xFC49, 0xFD49, 0xFE49, 0xFF8D, 0xF3FD, 0xF01C, 0xF23C, 0xF3ED, 0xF45C, 0xF67C, 0xF7ED, 0xF89C,
	0xFABC, 0xFBED, 0xF3FD, 0xFC3C, 0xFD7C, 0xFEBC, 0xF049, 0xFF49, 0x6146, 0xFC02, 0x6346, 0xFD02,
	0x6746, 0x0383, 0xFE02, 0xD216, 0x4519, 0xD416, 0xF849, 0xF949, 0x605C, 0xFA49, 0xFB49, 0xE600,
	0xF439, 0xF539, 0xF639, 0xF79D, 0xF5FD, 0xF039, 0xF139, 0xF239, 0xF39D, 0xF3ED, 0x6436, 0x654F,
	0x4429, 0x4508, 0x445A, 0x4508, 0xF02D, 0x357C, 0xF128, 0x0583, 0x8800, 0xF012, 0x8B10, 0xF302,
	0x7510, 0xF602, 0xF53B, 0xF502, 0xF56B, 0xF402, 0x4110, 0xF55B, 0x8FDE, 0xF54B, 0xA034, 0x0009,
	0xB370, 0x8C10, 0xAF34, 0x8C10, 0x8801, 0xF159, 0x8F0E, 0xF14E, 0xF259, 0xF25E, 0xF859, 0xF86E,
	0xF959, 0xF93E, 0xF59B, 0x4110, 0xF58B, 0xF52B, 0x8FC8, 0xF51B, 0xA01E, 0x0009, 0xF41C, 0xF159,
	0xF15E, 0xF51C, 0xF259, 0xF26E, 0xF159, 0xF13E, 0xF09D, 0xF24D, 0xF023, 0xF1F5, 0xF39D, 0x8900,
	0xF1FC, 0xF235, 0xF51B, 0x8900, 0x7601, 0xF592, 0x4110, 0xF482, 0xF502, 0xF50B, 0xF402, 0xF5B0,
	0xF55B, 0xF4A0, 0x8FA8, 0xF54B, 0xFCF9, 0xFDF9, 0xFEF9, 0xFFF9, 0x000B, 0x6063, 0x000B, 0x0009,
	0xFFFB, 0xFFEB, 0xFFDB, 0xFFCB, 0xFC49, 0xFD49, 0xFE49, 0xFF8D, 0xF3FD, 0xF01C, 0xF23C, 0xF3ED,
	0xF45C, 0xF67C, 0xF7ED, 0xF89C, 0xFABC, 0xFBED, 0xF3FD, 0xFC3C, 0xFD7C, 0xFEBC, 0xF049, 0xFF49,
	0x6146, 0xFC02, 0x6346, 0xFD02, 0x6746, 0x0383, 0x6246, 0x6533, 0xFE02, 0xD41F, 0x7518, 0xF849,
	0xF949, 0xFA49, 0xFB49, 0x0583, 0xE000, 0xE600, 0xF439, 0xF539, 0xF639, 0xF79D, 0xF5FD, 0xF039,
	0xF139, 0xF239, 0xF39D, 0xF3ED, 0xF09D, 0xF64D, 0x7518, 0xF063, 0x0583, 0xF19D, 0xF3F5, 0x7210,
	0x8900, 0xF3FC, 0xF615, 0xF13C, 0x8900, 0x7601, 0xF2AC, 0xF482, 0xF3BC, 0xF592, 0xF3FD, 0xF24E,
	0x7001, 0xF35E, 0xC801, 0xF20B, 0x8F03, 0xF22B, 0x0793, 0x7720, 0x0283, 0x4110, 0xF3FD, 0x8FD5,
	0x7210, 0xC801, 0x8901, 0x0793, 0x0283, 0xFCF9, 0xFDF9, 0xFEF9, 0xFFF9, 0x000B, 0x6063, 0x0000,
	0xAF34, 0x8C10
};
/* 0x8C01B500 to 0x8C01B67C: the strips with packed colours */
static const u16 it_strip2_code[190] =
{
	0x2F86, 0x2F96, 0x2FA6, 0x2FB6, 0x2FC6, 0xD057, 0x6243, 0x7206, 0x0283, 0x6163, 0x2109, 0xE2F2,
	0x462D, 0xE303, 0xE200, 0x2639, 0xE300, 0xF99D, 0x4600, 0xF591, 0xF691, 0xF791, 0xF3FD, 0xDB4F,
	0xDC4F, 0x9087, 0x6845, 0x6945, 0x490D, 0x395C, 0x0983, 0x4811, 0x8900, 0x688B, 0x6045, 0x6A45,
	0x405A, 0x6043, 0xFA2D, 0x7006, 0x4A5A, 0x0083, 0xFB2D, 0x338C, 0xFA82, 0x328C, 0xFB82, 0xF099,
	0x78FE, 0xF299, 0x7718, 0xF7AB, 0xF72B, 0xF70B, 0x27B2, 0x0783, 0x7720, 0xF099, 0xE005, 0xF299,
	0x6945, 0xF150, 0x490D, 0xF260, 0x395C, 0xF370, 0x0983, 0x7720, 0xF042, 0xF72B, 0xF390, 0xF70B,
	0xF290, 0xF72B, 0xF190, 0xF70B, 0x0783, 0x7720, 0x6045, 0x6A45, 0x405A, 0xF099, 0xFA2D, 0xF299,
	0x4A5A, 0x6043, 0xFB2D, 0x7006, 0xFA82, 0x0083, 0xFB82, 0x7718, 0xF7AB, 0xF72B, 0xF70B, 0x27B2,
	0x0783, 0x7720, 0xF099, 0xE005, 0xF299, 0x6945, 0xF150, 0x490D, 0xF260, 0x395C, 0xF370, 0x0983,
	0xF042, 0x7720, 0xF72B, 0xF390, 0xF70B, 0xF290, 0xF72B, 0xF190, 0xF70B, 0x0783, 0x7720, 0x6045,
	0x4810, 0x6A45, 0x405A, 0x346C, 0xFA2D, 0x6043, 0x4A5A, 0xFB2D, 0x7006, 0xFA82, 0x0083, 0xFB82,
	0xF099, 0x8FD4, 0xF299, 0x7718, 0xF7AB, 0xF72B, 0xF70B, 0x27C2, 0x0783, 0x7720, 0xF099, 0xF299,
	0xF150, 0xF260, 0xF370, 0xF042, 0x7720, 0xF72B, 0xF390, 0xF70B, 0xF290, 0x4110, 0xF72B, 0xF190,
	0xF70B, 0x0783, 0x7720, 0x8902, 0xAF77, 0x0009, 0x0005, 0xD40B, 0x6073, 0xD50B, 0x6642, 0x6752,
	0x362C, 0x373C, 0x2462, 0x2572, 0xF3FD, 0x6CF6, 0x6BF6, 0x6AF6, 0x69F6, 0x000B, 0x68F6, 0x0009,
	0x3FFF, 0x0000, 0x0000, 0xE000, 0x0000, 0xF000, 0xAFB0, 0x8C10, 0xAFAC, 0x8C10
};
/* 0x8C01BE98 to 0x8C01BFC0: the lit vertices with the scene's lights */
static const u16 it_vl_code[148] =
{
	0xFFFB, 0xFFEB, 0xFFDB, 0xFFCB, 0x2F86, 0x6853, 0x6346, 0x6546, 0x6646, 0x6746, 0x6483, 0xE800,
	0xE000, 0xFC59, 0xFD59, 0xFE59, 0xFF9D, 0xFDFD, 0xF859, 0xF959, 0xFA59, 0xFB8D, 0xF9FD, 0xD107,
	0xF18D, 0x6212, 0xF28D, 0x7110, 0xF38D, 0x4205, 0x0183, 0x8D07, 0x4205, 0x4205, 0x7120, 0x8945,
	0xAFF8, 0x4205, 0x2710, 0x8C12, 0xF419, 0x8D17, 0xF519, 0xF619, 0xFB8D, 0xF9ED, 0xF78D, 0xF7B5,
	0x7114, 0x8D03, 0x4205, 0x8935, 0xAFE8, 0x4205, 0x71F4, 0xF0BC, 0xF419, 0xF04D, 0xF519, 0xF14E,
	0xF619, 0xF25E, 0x8D2A, 0xF36E, 0xAFDC, 0x4205, 0xF4C1, 0xF619, 0xF5D1, 0xF78D, 0xF6E1, 0xFB8D,
	0xF08D, 0xF9ED, 0xFF19, 0xF5ED, 0xE000, 0xFB05, 0xF47C, 0x4024, 0xFF75, 0xF47D, 0x4024, 0x8803,
	0x8D05, 0xFF19, 0x4205, 0x710C, 0x8910, 0xAFC3, 0x4205, 0xFB42, 0xF7F5, 0xF442, 0x8F02, 0xF519,
	0xFBF2, 0xFB42, 0xF0BC, 0x4205, 0xF419, 0xF15E, 0xF619, 0xF24E, 0x8FB3, 0xF36E, 0xF09D, 0xFE4D,
	0x7720, 0xF0E5, 0xF0E3, 0xF849, 0xE000, 0xF949, 0x7518, 0xFA49, 0x380E, 0xFB49, 0x0583, 0xFF9D,
	0xF73B, 0x74F0, 0xF72B, 0xF8C2, 0xF71B, 0xF9D2, 0xF7FB, 0xFB9E, 0xF70B, 0xFA8E, 0xF7BB, 0x75E8,
	0xF7AB, 0x4310, 0xF7EB, 0x0693, 0x7620, 0x0783, 0x8F81, 0x7720, 0x6083, 0x68F6, 0xFCF9, 0xFDF9,
	0xFEF9, 0x000B, 0xFFF9, 0x0009
};
/* the cut, the test's own: a block sent from 64 bytes on, the store
 * queue 64 on, and registers a call may change changed */
static const u16 it_cut_code[16] =
{
	0x7740, 0x2746, 0x2756, 0xF74B, 0xF79B, 0x0783, 0xE1FF, 0xE203,
	0xF28D, 0xF38D, 0xF540, 0xFA4C, 0x6073, 0x7010, 0x000B, 0x0009
};

#define IT_BACK  0x8C7F0000u   /* where a call returns to */
#define IT_STACK 0x8C7E0000u
#define IT_SQ    0xE1000000u   /* the store queues the strips go to */
#define IT_SENT_MAX 16384u
#define IT_CASES 60u
#define IT_ROUTINES 7
/* the memory compared: the first 8 MB, where the routines, their tables
 * and their stack are */
#define IT_SPAN  0x00800000u

typedef struct it_cpu
{
	u32 r[16];
	float fr[16], xf[16];
	u32 fpul, macl, mach, pr, pc, fpscr, old_fpscr;
	int t;
} it_cpu_t;

/* a side's store queues and what it sent */
typedef struct it_sq
{
	u8 q[64];
	u32 at[IT_SENT_MAX];
	u32 block[IT_SENT_MAX][8];
	u32 n;
} it_sq_t;
static it_sq_t it_sq_a, it_sq_b, *it_sq_now;
static unsigned long it_ran;   /* instructions the SH4 ran */
static u8 *it_other, *it_kept;  /* the memory after the routine; before */

static u8 *it_q(void) { return it_sq_now->q; }
static void it_send(u32 a)
{
	it_sq_t *s = it_sq_now;

	if (s->n < IT_SENT_MAX)
	{
		s->at[s->n] = a;
		memcpy(s->block[s->n], &s->q[a & 32u], 32);
	}
	s->n++;
}

static float it_f(u32 v) { float f; memcpy(&f, &v, 4); return f; }
static u32 it_u(float f) { u32 v; memcpy(&v, &f, 4); return v; }
static float it_nan(float f)
{
#if HOST_CPU != CPU_ARM && HOST_CPU != CPU_ARM64
	if (f != f)
		f = it_f(0x7FC00000u);
#endif
	return f;
}
static u32 it_rd(u32 a, unsigned size)
{
	return size == 1 ? _vmem_ReadMem8(a) : size == 2 ? _vmem_ReadMem16(a) : _vmem_ReadMem32(a);
}
static void it_wr(u32 a, u32 v, unsigned size)
{
	if ((a >> 26) == 0x38u)
	{
		u32 i;

		for (i = 0; i < size; i++)
			it_sq_now->q[(a + i) & 63u] = (u8)(v >> (8 * i));
	}
	else if (size == 1)
		_vmem_WriteMem8(a, (u8)v);
	else if (size == 2)
		_vmem_WriteMem16(a, (u16)v);
	else
		_vmem_WriteMem32(a, v);
}
static u32 it_shift(u32 n, u32 m, int arith)
{
	if (!(m & 0x80000000u))
		return n << (m & 31u);
	if (!(m & 31u))
		return arith ? (u32)((s32)n >> 31) : 0;
	return arith ? (u32)((s32)n >> ((~m & 31u) + 1)) : n >> ((~m & 31u) + 1);
}

/* a pair's two words, FRn's (n even) or XDn's (n odd), as fmov moves them */
static float *it_pair(it_cpu_t *c, unsigned n)
{
	return (n & 1) ? &c->xf[n & 14] : &c->fr[n & 14];
}
static void it_wpair(it_cpu_t *c, u32 a, unsigned m)
{
	const float *p = it_pair(c, m);

	it_wr(a, it_u(p[0]), 4);
	it_wr(a + 4, it_u(p[1]), 4);
}
static void it_rpair(it_cpu_t *c, u32 a, unsigned n)
{
	float *p = it_pair(c, n);

	p[0] = it_f(it_rd(a, 4));
	p[1] = it_f(it_rd(a + 4, 4));
}

/* One instruction, not a branch: 0 for one the test does not know */
static int it_op(it_cpu_t *c, u32 pc, u16 op)
{
	const unsigned hi = op >> 12, n = (op >> 8) & 15, m = (op >> 4) & 15, lo = op & 15;
	const int sz = (c->fpscr & 0x00100000u) != 0;
	u32 *r = c->r;
	float *fr = c->fr;

	it_ran++;
	switch (hi)
	{
	case 0x0:
		if (op == 0x0009) return 1;
		if (lo == 3 && m == 9) return 1;                                      /* ocbi */
		if (lo == 3 && m == 8)                                                /* pref */
		{
			if ((r[n] >> 26) == 0x38u)
				it_send(r[n]);
			return 1;
		}
		if (lo == 6) { it_wr(r[0] + r[n], r[m], 4); return 1; }
		if (lo == 0xE) { r[n] = it_rd(r[0] + r[m], 4); return 1; }
		return 0;
	case 0x1: it_wr(r[n] + lo * 4u, r[m], 4); return 1;
	case 0x2:
		switch (lo)
		{
		case 2: it_wr(r[n], r[m], 4); return 1;
		case 6: it_wr(r[n] - 4, r[m], 4); r[n] -= 4; return 1;
		case 8: c->t = (r[n] & r[m]) == 0; return 1;
		case 9: r[n] &= r[m]; return 1;
		case 0xB: r[n] |= r[m]; return 1;
		}
		return 0;
	case 0x3:
		switch (lo)
		{
		case 0: c->t = r[n] == r[m]; return 1;
		case 8: r[n] -= r[m]; return 1;
		case 0xC: r[n] += r[m]; return 1;
		case 0xE:                                                             /* addc */
		{
			const u32 s = r[n] + r[m], v = s + (u32)c->t;

			c->t = s < r[n] || v < s;
			r[n] = v;
			return 1;
		}
		}
		return 0;
	case 0x4:
		if (lo == 0xD) { r[n] = it_shift(r[n], r[m], 0); return 1; }
		switch (op & 0xFF)
		{
		case 0x00: c->t = r[n] >> 31; r[n] <<= 1; return 1;
		case 0x05: c->t = r[n] & 1; r[n] = r[n] >> 1 | (u32)c->t << 31; return 1;   /* rotr */
		case 0x08: r[n] <<= 2; return 1;
		case 0x10: c->t = --r[n] == 0; return 1;
		case 0x11: c->t = (s32)r[n] >= 0; return 1;
		case 0x22: it_wr(r[n] - 4, c->pr, 4); r[n] -= 4; return 1;
		case 0x24: { const int t = c->t; c->t = r[n] >> 31; r[n] = r[n] << 1 | (u32)t; return 1; }  /* rotcl */
		case 0x26: c->pr = it_rd(r[n], 4); r[n] += 4; return 1;
		case 0x5A: c->fpul = r[n]; return 1;
		}
		return 0;
	case 0x5: r[n] = it_rd(r[m] + lo * 4u, 4); return 1;
	case 0x6:
		switch (lo)
		{
		case 2: r[n] = it_rd(r[m], 4); return 1;
		case 3: r[n] = r[m]; return 1;
		case 5: { const u32 v = (u32)(s32)(s16)it_rd(r[m], 2); if (n != m) r[m] += 2; r[n] = v; return 1; }
		case 6: { const u32 v = it_rd(r[m], 4); if (n != m) r[m] += 4; r[n] = v; return 1; }
		case 0xB: r[n] = 0u - r[m]; return 1;
		}
		return 0;
	case 0x7: r[n] += (u32)(s32)(s8)(op & 0xFF); return 1;
	case 0x8:
		if (n == 8) { c->t = r[0] == (u32)(s32)(s8)(op & 0xFF); return 1; }
		return 0;
	case 0x9: r[n] = (u32)(s32)(s16)it_rd(pc + 4 + (op & 0xFFu) * 2, 2); return 1;
	case 0xC:
		if (n == 7) { r[0] = ((pc & ~3u) + 4) + (op & 0xFFu) * 4; return 1; }
		if (n == 8) { c->t = (r[0] & op & 0xFFu) == 0; return 1; }
		return 0;
	case 0xD: r[n] = it_rd(((pc & ~3u) + 4) + (op & 0xFFu) * 4, 4); return 1;
	case 0xE: r[n] = (u32)(s32)(s8)(op & 0xFF); return 1;
	case 0xF:
		if (c->fpscr & 0x00080000u)
			return 0;  /* the test's SH4 knows single precision only */
		switch (lo)
		{
		case 0: fr[n] = it_nan(fr[n] + fr[m]); return 1;
		case 1: fr[n] = it_nan(fr[n] - fr[m]); return 1;
		case 2: fr[n] = it_nan(fr[n] * fr[m]); return 1;
		case 3: fr[n] = it_nan(fr[n] / fr[m]); return 1;
		case 5: c->t = fr[n] > fr[m]; return 1;
		case 6:
			if (sz) it_rpair(c, r[0] + r[m], n);
			else fr[n] = it_f(it_rd(r[0] + r[m], 4));
			return 1;
		case 8:
			if (sz) it_rpair(c, r[m], n);
			else fr[n] = it_f(it_rd(r[m], 4));
			return 1;
		case 9:
			if (sz) { it_rpair(c, r[m], n); r[m] += 8; }
			else { fr[n] = it_f(it_rd(r[m], 4)); r[m] += 4; }
			return 1;
		case 0xB:
			if (sz) { it_wpair(c, r[n] - 8, m); r[n] -= 8; }
			else { it_wr(r[n] - 4, it_u(fr[m]), 4); r[n] -= 4; }
			return 1;
		case 0xC:
			if (sz)
			{
				float *d = it_pair(c, n);
				const float *s = it_pair(c, m);
				float t0 = s[0], t1 = s[1];

				d[0] = t0;
				d[1] = t1;
			}
			else
				fr[n] = fr[m];
			return 1;
		case 0xE:
			fr[n] = it_nan(sh4_fmac(fr[0], fr[m], fr[n], (c->fpscr & 3u) == 1));
			return 1;
		case 0xD:
			switch (m)
			{
			case 2: fr[n] = (float)(s32)c->fpul; return 1;
			case 4: fr[n] = it_f(it_u(fr[n]) ^ 0x80000000u); return 1;
			case 7: fr[n] = it_nan(1.0f / (float)sqrt((double)fr[n])); return 1;   /* fsrra */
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
				fr[a + 3] = it_nan((float)s);
				return 1;
			}
			case 0xF:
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
						fr[b + i] = it_nan((float)s[i]);
					return 1;
				}
			}
		}
		return 0;
	}
	return 0;
}

/* The SH4 from c->pc until it returns to IT_BACK, or comes to stop:
 * whether it got there */
static int it_sh4(it_cpu_t *c, u32 stop)
{
	unsigned long n;

	for (n = 0; n < 50000000ul && c->pc != IT_BACK && c->pc != stop; n++)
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

			it_ran++;
			delayed = k == 0xD || k == 0xF;
			to = taken ? pc + 4 + (u32)((s32)(s8)(op & 0xFF) * 2) : pc + (delayed ? 4u : 2u);
		}
		else if (hi == 0xA || hi == 0xB)
		{
			s32 d = op & 0xFFF;

			if (d & 0x800)
				d -= 0x1000;
			it_ran++;
			to = pc + 4 + (u32)(d * 2);
			if (hi == 0xB)
				c->pr = pc + 4;
		}
		else if (op == 0x000B)
		{
			it_ran++;
			to = c->pr;
		}
		else if ((op & 0xF0FFu) == 0x400Bu)
		{
			it_ran++;
			to = c->r[(op >> 8) & 15];
			c->pr = pc + 4;
		}
		else
		{
			if (!it_op(c, pc, op))
			{
				printf("FAIL: the test's SH4 does not know %04X at %08X\n", op, pc);
				fails++;
				return 0;
			}
			c->pc = pc + 2;
			continue;
		}
		if (delayed && !it_op(c, pc + 2, _vmem_ReadMem16(pc + 2)))
		{
			printf("FAIL: the test's SH4 does not know the slot %04X at %08X\n", _vmem_ReadMem16(pc + 2), pc + 2);
			fails++;
			return 0;
		}
		c->pc = to;
	}
	return c->pc == IT_BACK || c->pc == stop;
}

static void it_to_x(const it_cpu_t *c, Sh4Context *x)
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

static void it_from_x(it_cpu_t *c, const Sh4Context *x)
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
enum { IT_WHOLE, IT_BREAK_REG, IT_BREAK_FR, IT_BREAK_BYTE, IT_BREAK_T, IT_BREAK_FPUL, IT_BREAK_SENT, IT_BREAKS };
static unsigned long it_calls[IT_ROUTINES], it_fell[IT_ROUTINES], it_instr[IT_ROUTINES], it_sends[IT_ROUTINES],
	it_cuts[IT_ROUTINES];
static u32 it_touch;   /* a byte a call writes, for IT_BREAK_BYTE */

/* The trap at pc and the SH4 on from where it leaves it, the traps of the
 * strips near the eye taken where the SH4 comes to them, until the call
 * returns: whether it did; *took, whether every trap did its part */
static int it_trapped(it_cpu_t *b, u32 pc, int *took, unsigned long *cuts)
{
	Sh4Context x;

	*took = 1;
	for (;;)
	{
		it_to_x(b, &x);
		CHECK(pdc_patch_title_ika.trap(0, pc, &x) == 1);
		it_from_x(b, &x);
		if (b->pc == pc + 2)
			*took = 0;
		if (b->pc == IT_CUT)
			++*cuts;
		if (b->pc == IT_BACK)
			return 1;
		if (!it_sh4(b, IT_NEAR_BACK))
			return 0;
		if (b->pc == IT_BACK)
			return 1;
		pc = IT_NEAR_BACK;
	}
}

/* The routine at pc and the trap, from the same memory and registers (c):
 * 1 the same after, 0 not. took: whether the trap did it at once. */
static int it_same(const it_cpu_t *c0, u32 pc, int k, int brk, int *took)
{
	it_cpu_t a = *c0, b = *c0;
	unsigned long before = it_ran;
	u32 i;
	int ok = 1;

	memcpy(it_kept, mem, IT_SPAN);
	/* the routine */
	it_sq_a.n = 0;
	memset(it_sq_a.q, 0x5A, 64);
	it_sq_now = &it_sq_a;
	if (!it_sh4(&a, IT_BACK))
	{
		printf("FAIL: %08X did not return\n", pc);
		fails++;
		return 0;
	}
	it_instr[k] += it_ran - before;
	it_sends[k] += it_sq_a.n;
	memcpy(it_other, mem, IT_SPAN);
	memcpy(mem, it_kept, IT_SPAN);
	/* the trap, and the routine on from where it leaves it */
	it_sq_b.n = 0;
	memset(it_sq_b.q, 0x5A, 64);
	it_sq_now = &it_sq_b;
	if (!it_trapped(&b, pc, took, &it_cuts[k]))
	{
		printf("FAIL: %08X did not return after the trap\n", pc);
		fails++;
		memcpy(mem, it_kept, IT_SPAN);
		return 0;
	}
	switch (brk)
	{
		case IT_BREAK_REG:  b.r[(unsigned)k % 8] ^= 1; break;
		case IT_BREAK_FR:   b.fr[3] = it_f(it_u(b.fr[3]) ^ 1); break;
		case IT_BREAK_BYTE: *at(it_touch) ^= 1; break;
		case IT_BREAK_T:    b.t = !b.t; break;
		case IT_BREAK_FPUL: b.fpul ^= 0x100; break;
		case IT_BREAK_SENT: if (it_sq_b.n) it_sq_b.block[it_sq_b.n / 2][3] ^= 1; else it_sq_b.n++; break;
	}
	if (memcmp(a.r, b.r, sizeof(a.r)) || memcmp(a.fr, b.fr, sizeof(a.fr)) || memcmp(a.xf, b.xf, sizeof(a.xf))
			|| a.fpul != b.fpul || a.macl != b.macl || a.mach != b.mach || a.pr != b.pr || a.t != b.t
			|| a.fpscr != b.fpscr || a.old_fpscr != b.old_fpscr)
		ok = 0;
	if (memcmp(it_other, mem, IT_SPAN))
		ok = 0;
	if (memcmp(it_sq_a.q, it_sq_b.q, 64) || it_sq_a.n != it_sq_b.n)
		ok = 0;
	for (i = 0; ok && i < it_sq_a.n && i < IT_SENT_MAX; i++)
		if (it_sq_a.at[i] != it_sq_b.at[i] || memcmp(it_sq_a.block[i], it_sq_b.block[i], 32))
			ok = 0;
	if (!ok && brk == IT_WHOLE)
	{
		for (i = 0; i < 16; i++)
			if (a.r[i] != b.r[i])
				printf("  r%u %08X, the trap's %08X\n", i, a.r[i], b.r[i]);
		for (i = 0; i < 16; i++)
			if (it_u(a.fr[i]) != it_u(b.fr[i]) || it_u(a.xf[i]) != it_u(b.xf[i]))
				printf("  fr%u/xf%u %08X %08X, the trap's %08X %08X\n", i, i, it_u(a.fr[i]), it_u(a.xf[i]),
						it_u(b.fr[i]), it_u(b.xf[i]));
		printf("  fpul %08X macl %08X T %d fpscr %08X pr %08X, the trap's %08X %08X %d %08X %08X; sent %u, %u\n",
				a.fpul, a.macl, a.t, a.fpscr, a.pr, b.fpul, b.macl, b.t, b.fpscr, b.pr, it_sq_a.n, it_sq_b.n);
		for (i = 0; i < IT_SPAN && it_other[i] == mem[i]; i++)
			;
		if (i < IT_SPAN)
			printf("  memory at %08X: %02X, the trap's %02X\n", 0x8C000000u + i, it_other[i], mem[i]);
	}
	memcpy(mem, it_kept, IT_SPAN);
	return ok;
}

static u32 it_seed;
static u32 it_rnd(void)
{
	it_seed = it_seed * 1664525u + 1013904223u;
	return it_seed >> 8;
}
/* a float, now and then one of the odd ones */
static float it_float(float range)
{
	const u32 k = it_rnd() % 64;

	switch (k)
	{
		case 0: return 0.0f;
		case 1: return it_f(0x80000000u);
		case 2: return it_f(0x7F800000u);
		case 3: return it_f(0xFF800000u);
		case 4: return it_f(0x7FC00000u | (it_rnd() & 0xFFu));
		case 5: return it_f(0x00000001u + (it_rnd() & 0x7FFFFu));
		case 6: return it_f(0x7F000000u | (it_rnd() & 0x7FFFFFu));
	}
	return ((float)(it_rnd() % 200001u) / 100000.0f - 1.0f) * range;
}
static void it_putf(u32 a, float f) { wr(a, it_u(f)); }

static void it_cpu(it_cpu_t *c, u32 pc)
{
	u32 i;

	memset(c, 0, sizeof(*c));
	for (i = 0; i < 16; i++)
	{
		c->r[i] = it_rnd() | it_rnd() << 24;
		c->fr[i] = it_float(4.0f);
		c->xf[i] = it_float(2.0f);
	}
	c->r[15] = IT_STACK;
	c->pr = IT_BACK;
	c->pc = pc;
	c->fpul = it_rnd();
	c->macl = it_rnd();
	c->mach = it_rnd();
	c->t = (int)(it_rnd() & 1);
	c->fpscr = 0x00040001u | (it_rnd() % 4 == 0 ? 0x00200000u : 0);
	c->old_fpscr = c->fpscr;
}

#define IT_IN   0x8C600000u
#define IT_OUT  0x8C640000u
#define IT_TAB  0x8C700000u

static const u32 it_pcs[IT_ROUTINES] = { 0, IT_NEAR, IT_STRIP, IT_STRIP2, IT_V, IT_VN, IT_VL };
static const char *it_names[IT_ROUTINES] = { "", "strips near the eye", "chunk strips",
	"strips with packed colours", "chunk vertices", "lit chunk vertices", "vertices with the lights" };

/* the strips of a call: each its count (its sign the winding) and its
 * vertices, an index and u and v each, and (extra) halfwords after each
 * past the second; indices into the table's n, and below it */
static u32 it_strips(u32 p, u32 strips, u32 n, u32 extra)
{
	u32 s, v, e;

	for (s = 0; s < strips; s++)
	{
		const u32 k = 3 + it_rnd() % 18;

		_vmem_WriteMem16(p, (u16)(it_rnd() % 2 ? k : 0u - k));
		p += 2;
		for (v = 0; v < k; v++)
		{
			const u32 idx = it_rnd() % n;

			_vmem_WriteMem16(p, (u16)(it_rnd() % 4 == 0 ? idx - n : idx));
			_vmem_WriteMem16(p + 2, (u16)it_rnd());
			_vmem_WriteMem16(p + 4, (u16)it_rnd());
			p += 6;
			for (e = 0; v >= 2 && e < extra; e++, p += 2)
				_vmem_WriteMem16(p, (u16)it_rnd());
		}
	}
	return p;
}

/* a vertex's 1/z for the strips near the eye: mostly between the eye and
 * z = -1, some behind or past, some on the edges, some odd */
static float it_w(void)
{
	switch (it_rnd() % 16)
	{
		case 0: case 1: return 1.0f + (float)(it_rnd() % 1000) / 100.0f;
		case 2: case 3: return -(float)(it_rnd() % 1000) / 100.0f;
		case 4: return it_rnd() % 2 ? 1.0f : 0.0f;
		case 5: return it_float(2.0f);
	}
	return 0.001f + (float)(it_rnd() % 1000) / 1001.0f;
}

/* the table: entries of size bytes from base, n of them past it and n
 * below it */
static void it_table(u32 base, u32 n, u32 size, int near_eye)
{
	u32 i, w;

	for (i = 0; i < 2 * n; i++)
		for (w = 0; w < size / 4; w++)
		{
			const u32 a = base - n * size + i * size + w * 4;

			if (near_eye && w == 2)
				it_putf(a, it_w());
			else
				it_putf(a, it_float(w < 3 ? 500.0f : 2.0f));
		}
}

/* the scene's lights: from one to ten, some not there, some points */
static void it_lights(void)
{
	const u32 n = 1 + it_rnd() % 10;
	u32 i, j, mask = 0, bit = 0;

	for (i = 0; i < n; i++)
	{
		const u32 there = it_rnd() % 5 != 0, point = it_rnd() % 3 == 0;

		mask |= there << bit | point << (bit + 1) | (u32)(i == n - 1) << (bit + 2);
		bit += 3;
		for (j = 0; j < 3; j++)
			it_putf(IT_LIGHTS + 16 + i * 32 + j * 4, point ? it_float(600.0f) : it_float(1.0f));
		it_putf(IT_LIGHTS + 16 + i * 32 + 12, point ? (float)(it_rnd() % 4000000) : it_float(1.0f));
		it_putf(IT_LIGHTS + 16 + i * 32 + 16, point ? (float)(it_rnd() % 1000000) : it_float(1.0f));
		for (j = 0; j < 3; j++)
			it_putf(IT_LIGHTS + 16 + i * 32 + 20 + j * 4, it_float(1.0f));
	}
	/* (the bits past the last, as the game leaves them) */
	wr(IT_LIGHTS, mask | (it_rnd() << bit));
}

static void it_case(it_cpu_t *c, int k)
{
	u32 n, i;

	it_cpu(c, it_pcs[k]);
	it_touch = IT_STACK - 4;
	for (i = 0; i < 4; i++)
		it_putf(IT_VIEW + i * 4, it_float(400.0f));
	wr(IT_COUNTS, it_rnd());
	wr(IT_COUNTS + 4, it_rnd());
	switch (k)
	{
	case 1: /* the strips near the eye */
	case 2: /* the chunk strips */
	case 3: /* with packed colours */
	{
		const u32 strips = 1 + it_rnd() % 8, extra = it_rnd() % 4;

		c->r[6] = strips | extra << 14 | (it_rnd() << 16);
		it_strips(IT_IN, strips, 120, extra);
		it_table(IT_TAB, 120, k == 3 ? 32 : 16, k == 1);
		c->r[4] = IT_IN;
		c->r[5] = IT_TAB;
		c->r[7] = IT_SQ + (it_rnd() % 64) * 32;
		c->fr[4] = it_float(0.01f);
		it_touch = IT_COUNTS + 4;
		break;
	}
	case 4: /* the chunk's vertices */
	case 5: /* lit */
	{
		const u32 step = k == 4 ? 16u : 24u;

		n = 1 + it_rnd() % 100;
		for (i = 0; i < n * step / 4; i++)
			it_putf(IT_TAB + i * 4, it_float(i % (step / 4) < 3 ? 300.0f : 1.0f));
		for (i = 0; i < 5; i++)
			it_putf(IT_IN + i * 4, it_float(i < 3 ? 1.0f : 2.0f));
		wr(IT_IN + 20, n);
		wr(IT_IN + 24, IT_TAB);
		wr(IT_IN + 28, it_rnd());
		wr(IT_IN + 32, it_rnd() % 4 ? IT_SQ + (it_rnd() % 64) * 16 : IT_OUT);
		c->r[4] = IT_IN;
		if (k == 4)
			it_touch = IT_IN + 4;
		break;
	}
	case 6: /* the vertices with the lights */
		n = 1 + it_rnd() % 60;
		for (i = 0; i < n * 6; i++)
			it_putf(IT_TAB + i * 4, it_float(i % 6 < 3 ? 300.0f : 1.0f));
		wr(IT_IN, n);
		wr(IT_IN + 4, IT_TAB);
		wr(IT_IN + 8, it_rnd());
		wr(IT_IN + 12, it_rnd() % 4 ? IT_SQ + (it_rnd() % 64) * 32 : IT_OUT);
		for (i = 0; i < 4; i++)
			it_putf(IT_IN + 0x40 + i * 4, it_float(400.0f));
		it_lights();
		c->r[4] = IT_IN;
		c->r[5] = IT_IN + 0x40;
		break;
	}
}

/* the routines, as the game has them, and the test's cut */
static void it_code(void)
{
	static const struct { const u16 *code; size_t n; u32 at; } parts[] =
	{
		{ it_near_code, sizeof(it_near_code) / 2, IT_NEAR },
		{ it_cut_code, sizeof(it_cut_code) / 2, IT_CUT },
		{ it_strip_code, sizeof(it_strip_code) / 2, IT_STRIP },
		{ it_v_code, sizeof(it_v_code) / 2, IT_V },
		{ it_strip2_code, sizeof(it_strip2_code) / 2, IT_STRIP2 },
		{ it_vl_code, sizeof(it_vl_code) / 2, IT_VL }
	};
	size_t p, i;

	for (p = 0; p < sizeof(parts) / sizeof(parts[0]); p++)
		for (i = 0; i < parts[p].n; i++)
			_vmem_WriteMem16(parts[p].at + (u32)i * 2, parts[p].code[i]);
}

static void geometry(void)
{
	const pdc_patch_title_t *title = &pdc_patch_title_ika;
	it_cpu_t c;
	int k, brk, took;
	u32 i, j;

	it_other = (u8 *)malloc(IT_SPAN);
	it_kept  = (u8 *)malloc(IT_SPAN);
	if (!it_other || !it_kept)
	{
		fails++;
		free(it_other);
		free(it_kept);
		return;
	}
	memset(mem, 0, MEM_SIZE);
	program();
	memset(&ip_meta, ' ', sizeof(ip_meta));
	memcpy(ip_meta.product_number, title->product, strlen(title->product));
	memcpy(ip_meta.product_version, title->version, strlen(title->version));
	pdc_patch_manager_start(0, 1);
	CHECK(pdc_patch_manager_code());
	pdc_patch_sq = it_q;
	pdc_patch_sq_send = it_send;
	it_code();
	/* the table: the traps on, the routines' own first words off, one at
	 * the cut's return */
	{
		const pdc_patch_write_t *on, *off;
		size_t on_n = 0, off_n = 0, m;

		on  = title->code(1, &on_n);
		off = title->code(0, &off_n);
		CHECK(on && off && on_n == off_n && on_n == 7u);
		for (k = 0; k < IT_ROUTINES; k++)
		{
			const u32 pc = k ? it_pcs[k] : IT_NEAR_BACK;
			int found = 0;

			for (m = 0; on && off && m < on_n; m++)
				if (on[m].address == pc)
				{
					found = 1;
					CHECK(on[m].bits == 16 && on[m].value == PDC_PATCH_TRAP);
					CHECK(off[m].address == pc && off[m].value == _vmem_ReadMem16(pc));
				}
			CHECK(found);
		}
	}
	for (k = 1; k < IT_ROUTINES; k++)
	{
		it_seed = 0x1CA000u + (u32)k * 977u;
		for (i = 0; i < IT_CASES; i++)
		{
			it_case(&c, k);
			if (!it_same(&c, it_pcs[k], k, IT_WHOLE, &took))
			{
				printf("FAIL: %s, case %u\n", it_names[k], i);
				fails++;
			}
			it_calls[k]++;
			it_fell[k] += !took;
		}
		/* each way of breaking the trap's result is found */
		for (brk = IT_BREAK_REG; brk < IT_BREAKS; brk++)
		{
			it_seed = 0x1CA100u + (u32)k * 31u + (u32)brk;
			it_case(&c, k);
			if (brk == IT_BREAK_SENT && (k == 4 || k == 5 || k == 6))
				wr(k == 6 ? IT_IN + 12 : IT_IN + 32, IT_SQ);
			CHECK(!it_same(&c, it_pcs[k], k, brk, &took));
		}
		/* what the trap leaves to the game: the routine goes on from its
		 * first instruction done */
		for (j = 0; j < 5; j++)
		{
			Sh4Context x;

			it_seed = 0x1CA200u + (u32)k * 7u + j;
			it_case(&c, k);
			switch (j)
			{
				case 0: /* memory it does not take */
					if (k == 4 || k == 5)
						wr(IT_IN + 24, 0x0C700000u);
					else if (k == 6)
						wr(IT_IN + 4, 0xA5700000u);
					else
						c.r[5] = 0x8F700000u;
					break;
				case 1: /* a count of 0 */
					if (k == 4 || k == 5)
						wr(IT_IN + 20, 0);
					else if (k == 6)
						wr(IT_IN, 0);
					else
						c.r[6] &= ~0x3FFFu;
					break;
				case 2: /* to main memory where it is the store queues */
					if (k <= 3)
						c.r[7] = IT_OUT;
					else if (k == 6)
						wr(IT_IN + 12, 0x0C640000u);
					else
						wr(IT_IN + 32, 0x0C640000u);
					break;
				case 3: /* a strip of two; no last light */
					if (k <= 3)
						_vmem_WriteMem16(IT_IN, it_rnd() % 2 ? 2 : 0xFFFEu);
					else if (k == 6)
						wr(IT_LIGHTS, 0);
					else
						continue;
					break;
				case 4: /* the store queues not there (the MMU in full) */
					pdc_patch_sq = NULL;
					if (k == 4 || k == 5)
						wr(IT_IN + 32, IT_SQ);
					else if (k == 6)
						wr(IT_IN + 12, IT_SQ);
					break;
			}
			it_to_x(&c, &x);
			memcpy(it_kept, mem, IT_SPAN);
			it_sq_now = &it_sq_b;
			CHECK(title->trap(0, it_pcs[k], &x) == 1 && x.pc == it_pcs[k] + 2);
			memcpy(mem, it_kept, IT_SPAN);
			if (j == 4)
				pdc_patch_sq = it_q;
			if (j == 1 || j == 3 || j == 4)
				continue;   /* (the game's routine would count 2^32 down or turn for ever; the test's SH4 has its store queues) */
			if (!it_same(&c, it_pcs[k], k, IT_WHOLE, &took) || took)
			{
				printf("FAIL: %s, left to the game (%u)\n", it_names[k], j);
				fails++;
			}
		}
		/* with pairs moved, the game's */
		{
			Sh4Context x;

			it_case(&c, k);
			it_to_x(&c, &x);
			x.fpscr.SZ = 1;
			memcpy(it_kept, mem, IT_SPAN);
			CHECK(title->trap(0, it_pcs[k], &x) == 1 && x.pc == it_pcs[k] + 2);
			memcpy(mem, it_kept, IT_SPAN);
		}
		printf("ika_test: %s: %lu calls, %lu left to the game, %lu cut, the routine %lu instructions, %lu blocks sent\n",
				it_names[k], it_calls[k], it_fell[k], it_cuts[k], it_instr[k], it_sends[k]);
	}
	/* the strips near the eye cut triangles, and a call is taken back up
	 * where the cut returns */
	CHECK(it_cuts[1] > IT_CASES);
	/* where the cut returns, a call left to the game: the pop the trap
	 * stands for, single and with pairs moved */
	{
		Sh4Context x;

		memset(&x, 0, sizeof(x));
		x.r[15] = IT_STACK - 8;
		wr(IT_STACK - 8, 0x3F800000u);
		wr(IT_STACK - 4, 0x40000000u);
		x.r[10] = 0;   /* (no triangle left: not the routine's) */
		x.r[0] = IT_SQ;
		CHECK(title->trap(0, IT_NEAR_BACK, &x) == 1 && x.pc == IT_NEAR_BACK + 2 && x.r[15] == IT_STACK - 4
				&& it_u(x.xffr[16 + 9]) == 0x3F800000u);
		memset(&x, 0, sizeof(x));
		x.r[15] = IT_STACK - 8;
		x.fpscr.SZ = 1;
		CHECK(title->trap(0, IT_NEAR_BACK, &x) == 1 && x.pc == IT_NEAR_BACK + 2 && x.r[15] == IT_STACK
				&& it_u(x.xffr[8]) == 0x3F800000u && it_u(x.xffr[9]) == 0x40000000u);
	}
	/* off: the routine's first instruction */
	pdc_patch_manager_start(0, 0);
	{
		Sh4Context x;

		it_seed = 99;
		it_case(&c, 5);
		it_to_x(&c, &x);
		CHECK(title->trap(0, IT_VN, &x) == 1 && x.pc == IT_VN + 2 && x.r[15] == IT_STACK - 4
				&& rd(IT_STACK - 4) == it_u(c.fr[15]));
		it_case(&c, 1);
		it_to_x(&c, &x);
		CHECK(title->trap(0, IT_NEAR, &x) == 1 && x.pc == IT_NEAR + 2 && x.r[1] == rd(0x8C019124u));
		it_case(&c, 3);
		it_to_x(&c, &x);
		CHECK(title->trap(0, IT_STRIP2, &x) == 1 && x.pc == IT_STRIP2 + 2 && x.r[15] == IT_STACK - 4
				&& rd(IT_STACK - 4) == c.r[8]);
	}
	pdc_patch_sq = NULL;
	pdc_patch_sq_send = NULL;
	free(it_other);
	free(it_kept);
}

/* ---- Fast I/O Enhancements: the library's read of a file, done at once ----
 *
 * A disc of the test's own (an ISO9660 volume of three files, two of
 * them one after the other, and a directory with one more), the library's handle of an open file as the
 * game's has it, and the trap at the read's start: the sectors asked for
 * are where the game wants them and nowhere else, the handle is as the
 * library leaves it after a read that went well (measured on the disc:
 * docs/patch-ika.md), r0 is 0 and the SH4 goes on where the routine
 * returns; and every case that is not such a read is left to the game's
 * own routine, with nothing changed. */
#define FI_READ     0x8C04101Au
#define FI_VOLUME   45150u
#define FI_END      (FI_VOLUME + 300u)
#define FI_ROOT     (FI_VOLUME + 20u)
#define FI_SUB      (FI_VOLUME + 21u)
#define FI_A        (FI_VOLUME + 30u)   /* A.BIN: 5000 bytes, 3 sectors */
#define FI_A_SIZE   5000u
#define FI_D        (FI_A + 3u)         /* D.BIN, the file after it: 2 sectors */
#define FI_D_SIZE   4096u
#define FI_B        (FI_VOLUME + 40u)   /* B.PVR: 12 sectors */
#define FI_B_SIZE   (12u * 2048u)
#define FI_C        (FI_VOLUME + 60u)   /* SUB/C.NJ: 1 byte */
#define FI_HANDLE   0x8C135DD4u
#define FI_WORK     0x8C134D00u
#define FI_BUF      0x8C900000u
#define FI_PR       0x8C067144u
#define FI_STACK    0x8C00EE00u

static int fi_read_fails;
static unsigned fi_reads;

/* a sector's byte: by where it is on the disc */
static u8 fi_byte(u32 fad, u32 i)
{
	return (u8)((fad * 131u + i * 7u + (i >> 8)) ^ (fad >> 3));
}

static void fi_le32(u8 *p, u32 v)
{
	p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}

static u32 fi_record(u8 *r, const char *name, u32 fad, u32 size, int dir)
{
	const u32 len = (u32)strlen(name), bytes = (33u + len + 1u) & ~1u;

	memset(r, 0, bytes);
	r[0] = (u8)bytes;
	fi_le32(r + 2, fad - 150u);
	fi_le32(r + 10, size);
	r[25] = (u8)(dir ? 2 : 0);
	r[32] = (u8)len;
	memcpy(r + 33, name, len);
	return bytes;
}

/* the directory's sectors, for the manager's list of the disc's files */
static int fi_sector(void *from, u8 *to, u32 fad)
{
	u32 at = 0;

	(void)from;
	memset(to, 0, 2048);
	if (fad == FI_VOLUME + 16u)
	{
		to[0] = 1;
		memcpy(to + 1, "CD001", 5);
		fi_record(to + 156, "\1", FI_ROOT, 2048, 1);
		to[156 + 32] = 1;
		to[156 + 33] = 0;
	}
	else if (fad == FI_ROOT)
	{
		at += fi_record(to + at, "\1", FI_ROOT, 2048, 1);
		to[33] = 0;
		at += fi_record(to + at, "\1", FI_ROOT, 2048, 1);
		at += fi_record(to + at, "A.BIN;1", FI_A, FI_A_SIZE, 0);
		at += fi_record(to + at, "B.PVR;1", FI_B, FI_B_SIZE, 0);
		at += fi_record(to + at, "D.BIN;1", FI_D, FI_D_SIZE, 0);
		at += fi_record(to + at, "SUB", FI_SUB, 2048, 1);
	}
	else if (fad == FI_SUB)
	{
		at += fi_record(to + at, "\1", FI_SUB, 2048, 1);
		to[33] = 0;
		at += fi_record(to + at, "\1", FI_ROOT, 2048, 1);
		at += fi_record(to + at, "C.NJ;1", FI_C, 1, 0);
	}
	return 1;
}

/* the drive's: sectors of the image */
static int fi_disc_read(u8 *to, u32 fad, u32 n)
{
	u32 s, i;

	fi_reads++;
	if (fi_read_fails)
		return 0;
	for (s = 0; s < n; s++)
		for (i = 0; i < 2048; i++)
			to[s * 2048u + i] = fi_byte(fad + s, i);
	return 1;
}

/* the handle of a file opened: its first sector, its bytes, the sector
 * the next read begins at (and words the read is to set, not as it
 * leaves them) */
static void fi_open(u32 fad, u32 size, u32 tell)
{
	memset(at(FI_HANDLE), 0, 84);
	memset(at(FI_WORK), 0, 64);
	wr(FI_HANDLE + 0, FI_WORK);
	wr(FI_HANDLE + 8, fad);
	wr(FI_HANDLE + 12, size);
	wr(FI_HANDLE + 16, (size + 2047u) / 2048u);
	wr(FI_HANDLE + 20, tell);
	_vmem_WriteMem16(FI_HANDLE + 76, 1);
	/* (what a read before it left) */
	wr(FI_HANDLE + 24, 0x1800);
	wr(FI_HANDLE + 28, 3);
	_vmem_WriteMem16(FI_HANDLE + 72, 7);
	_vmem_WriteMem16(FI_HANDLE + 82, 0x55AA);
}

static void fi_call(u32 handle, u32 sectors, u32 to)
{
	unsigned i;

	for (i = 0; i < 16; i++)
		cpu.r[i] = 0xA5000000u + i * 0x01010101u;
	cpu.r[4]  = handle;
	cpu.r[5]  = sectors;
	cpu.r[6]  = to;
	cpu.r[15] = FI_STACK;
	cpu.pr    = FI_PR;
	cpu.pc    = FI_READ;
}

/* The read done at once: @n sectors from @fad at @to and not a byte past
 * them, the handle as the library leaves it, every register but r0 as
 * it was */
static int fi_done(u32 fad, u32 n, u32 to, u32 tell_was)
{
	u32 i;
	unsigned r;
	int ok = 1;

	ok &= cpu.pc == FI_PR && cpu.pr == FI_PR && cpu.r[0] == 0 && cpu.r[15] == FI_STACK;
	for (r = 1; r < 15; r++)
		if (r != 4 && r != 5 && r != 6)
			ok &= cpu.r[r] == 0xA5000000u + r * 0x01010101u;
	for (i = 0; ok && i < n * 2048u; i++)
		ok &= *at(to + i) == fi_byte(fad + i / 2048u, i % 2048u);
	for (i = 0; ok && i < 64; i++)
		ok &= *at(to + n * 2048u + i) == 0xEE && *at(to - 1 - i) == 0xEE;
	ok &= rd(FI_HANDLE + 0) == FI_WORK && rd(FI_HANDLE + 20) == tell_was + n
		&& rd(FI_HANDLE + 24) == n * 2048u && rd(FI_HANDLE + 28) == n
		&& rd(FI_HANDLE + 36) == 0 && rd(FI_HANDLE + 60) == 0 && rd(FI_HANDLE + 64) == 1
		&& _vmem_ReadMem16(FI_HANDLE + 72) == 0 && _vmem_ReadMem16(FI_HANDLE + 74) == 2
		&& _vmem_ReadMem16(FI_HANDLE + 76) == 1 && _vmem_ReadMem16(FI_HANDLE + 80) == 1
		&& _vmem_ReadMem16(FI_HANDLE + 82) == 0x55AA
		&& rd(FI_WORK + 28) == 0 && rd(FI_WORK + 32) == 0;
	/* (the stack is not written) */
	ok &= rd(FI_STACK - 4) == 0xEEEEEEEEu;
	return ok;
}

static u8 *fi_kept;

/* Left to the game: the routine's own first instruction (mov.l r14,@-r15)
 * done and the SH4 on from the one after it, and not a byte of memory
 * changed besides */
static int fi_left(void)
{
	int ok = cpu.pc == FI_READ + 2 && cpu.pr == FI_PR && cpu.r[15] == FI_STACK - 4
		&& rd(FI_STACK - 4) == cpu.r[14] && cpu.r[0] == 0xA5000000u;

	wr(FI_STACK - 4, 0xEEEEEEEEu);
	return ok && !memcmp(fi_kept, mem, MEM_SIZE);
}

static void fi_try(u32 handle, u32 sectors, u32 to)
{
	memset(at(FI_BUF - 64), 0xEE, 64 + 16u * 2048u + 64);
	wr(FI_STACK - 4, 0xEEEEEEEEu);
	memcpy(fi_kept, mem, MEM_SIZE);
	fi_call(handle, sectors, to);
	trap(0, FI_READ);
}

static void fastio(void)
{
	const pdc_patch_write_t *on, *off, *w;
	size_t on_n = 0, off_n = 0, n = 0;
	static const unsigned rates[4] = { 0, 60, 90, 120 };
	unsigned r;

	fi_kept = (u8 *)malloc(MEM_SIZE);
	if (!fi_kept)
	{
		fails++;
		return;
	}
	/* the table: the trap for the routine's own first instruction, and no
	 * other table of the title's writes there */
	CHECK(ika->option_fast_io && !strcmp(ika->option_fast_io, "patch_ika_fast_io") && ika->fast_io);
	on  = ika->fast_io(1, &on_n);
	off = ika->fast_io(0, &off_n);
	CHECK(on && off && on_n == 1 && off_n == 1 && on[0].address == FI_READ && on[0].bits == 16
			&& on[0].value == PDC_PATCH_TRAP && off[0].address == FI_READ && off[0].bits == 16
			&& off[0].value == 0x2FE6);
	for (r = 0; r < 4; r++)
	{
		w = ika->fps_unlock(rates[r], &n);
		CHECK(w && !find(w, n, FI_READ));
	}
	w = ika->idle_loops(1, &n);
	CHECK(w && !find(w, n, FI_READ));
	w = ika->code(1, &n);
	CHECK(w && !find(w, n, FI_READ));

	memset(mem, 0, MEM_SIZE);
	program();
	memset(&ip_meta, ' ', sizeof(ip_meta));
	memcpy(ip_meta.product_number, ika->product, strlen(ika->product));
	memcpy(ip_meta.product_version, ika->version, strlen(ika->version));
	pdc_patch_disc_read = fi_disc_read;
	pdc_patch_disc_opened(fi_sector, NULL, FI_VOLUME, FI_END, 0);
	CHECK(pdc_patch_disc_files() == 5 && pdc_patch_disc_find("A.BIN")
			&& pdc_patch_disc_find("sub/c.nj") && pdc_patch_disc_find("SUB/C.NJ")->fad == FI_C);
	pdc_patch_manager_set_fast_io(1);
	pdc_patch_manager_start(0, 0);
	CHECK(pdc_patch_manager_fast_io() == 1 && pdc_patch_fast_io());

	/* a file read whole, by one read */
	fi_open(FI_B, FI_B_SIZE, 0);
	fi_try(FI_HANDLE, 12, FI_BUF);
	CHECK(fi_done(FI_B, 12, FI_BUF, 0));
	/* ... and the read after it finds the file's end: the library's */
	fi_try(FI_HANDLE, 12, FI_BUF);
	CHECK(fi_left());
	/* more sectors asked for than the file has left: those it has */
	fi_open(FI_A, FI_A_SIZE, 1);
	fi_try(FI_HANDLE, 17, FI_BUF);
	CHECK(fi_done(FI_A + 1, 2, FI_BUF, 1));
	/* a piece of a file at a time (the textures' reads), each from where
	 * the one before ended */
	fi_open(FI_B, FI_B_SIZE, 0);
	fi_try(FI_HANDLE, 5, FI_BUF);
	CHECK(fi_done(FI_B, 5, FI_BUF, 0));
	fi_try(FI_HANDLE, 5, FI_BUF + 0x20);
	CHECK(fi_done(FI_B + 5, 5, FI_BUF + 0x20, 5));
	fi_try(FI_HANDLE, 5, FI_BUF);
	CHECK(fi_done(FI_B + 10, 2, FI_BUF, 10));
	/* a file of one byte: its sector */
	fi_open(FI_C, 1, 0);
	fi_try(FI_HANDLE, 1, FI_BUF);
	CHECK(fi_done(FI_C, 1, FI_BUF, 0));
	/* with FPS Unlock the same */
	fi_open(FI_A, FI_A_SIZE, 0);
	memset(at(FI_BUF - 64), 0xEE, 64 + 16u * 2048u + 64);
	wr(FI_STACK - 4, 0xEEEEEEEEu);
	fi_call(FI_HANDLE, 3, FI_BUF);
	trap(120, FI_READ);
	CHECK(fi_done(FI_A, 3, FI_BUF, 0));
	/* one copy: the image is read once, for the sectors' whole run */
	fi_open(FI_B, FI_B_SIZE, 0);
	fi_reads = 0;
	fi_try(FI_HANDLE, 12, FI_BUF);
	CHECK(fi_done(FI_B, 12, FI_BUF, 0) && fi_reads == 1);

	/* Left to the game's own routine: */
	/* no handle, one not in main memory, one not on a word */
	fi_open(FI_A, FI_A_SIZE, 0);
	fi_try(0, 3, FI_BUF);
	CHECK(fi_left());
	fi_try(0xA05F7000u, 3, FI_BUF);
	CHECK(fi_left());
	fi_try(0x8CFFFFF0u, 3, FI_BUF);
	CHECK(fi_left());
	memmove(at(FI_HANDLE + 2), at(FI_HANDLE), 84);
	fi_try(FI_HANDLE + 2, 3, FI_BUF);
	CHECK(fi_left());
	/* a file not open */
	fi_open(FI_A, FI_A_SIZE, 0);
	_vmem_WriteMem16(FI_HANDLE + 76, 0);
	fi_try(FI_HANDLE, 3, FI_BUF);
	CHECK(fi_left());
	/* the library's variables not in main memory */
	fi_open(FI_A, FI_A_SIZE, 0);
	wr(FI_HANDLE + 0, 0);
	fi_try(FI_HANDLE, 3, FI_BUF);
	CHECK(fi_left());
	/* a read on its way (this file's or another's), the library serving */
	fi_open(FI_A, FI_A_SIZE, 0);
	wr(FI_WORK + 28, FI_HANDLE + 0x100);
	fi_try(FI_HANDLE, 3, FI_BUF);
	CHECK(fi_left());
	fi_open(FI_A, FI_A_SIZE, 0);
	wr(FI_WORK + 32, 1);
	fi_try(FI_HANDLE, 3, FI_BUF);
	CHECK(fi_left());
	fi_open(FI_A, FI_A_SIZE, 0);
	wr(FI_HANDLE + 60, 0x1BA);
	fi_try(FI_HANDLE, 3, FI_BUF);
	CHECK(fi_left());
	/* a function to call at the read's end: the library calls it */
	fi_open(FI_A, FI_A_SIZE, 0);
	wr(FI_HANDLE + 36, 0x8C065C00u);
	fi_try(FI_HANDLE, 3, FI_BUF);
	CHECK(fi_left());
	/* no sector, a count below zero, the file's end, past it, below it */
	fi_open(FI_A, FI_A_SIZE, 0);
	fi_try(FI_HANDLE, 0, FI_BUF);
	CHECK(fi_left());
	fi_try(FI_HANDLE, 0xFFFFFFFFu, FI_BUF);
	CHECK(fi_left());
	fi_open(FI_A, FI_A_SIZE, 3);
	fi_try(FI_HANDLE, 1, FI_BUF);
	CHECK(fi_left());
	fi_open(FI_A, FI_A_SIZE, 4);
	fi_try(FI_HANDLE, 1, FI_BUF);
	CHECK(fi_left());
	fi_open(FI_A, FI_A_SIZE, 0xFFFFFFFFu);
	fi_try(FI_HANDLE, 1, FI_BUF);
	CHECK(fi_left());
	/* where to: not 32 bytes aligned (the library's other way), not main
	 * memory, past its end, over the handle or the library's variables */
	fi_open(FI_A, FI_A_SIZE, 0);
	fi_try(FI_HANDLE, 3, FI_BUF + 4);
	CHECK(fi_left());
	fi_try(FI_HANDLE, 3, FI_BUF + 16);
	CHECK(fi_left());
	fi_try(FI_HANDLE, 3, 0xA5000000u);
	CHECK(fi_left());
	fi_try(FI_HANDLE, 3, 0x0C900000u);
	CHECK(fi_left());
	fi_try(FI_HANDLE, 3, 0x8CFFF800u);
	CHECK(fi_left());
	fi_try(FI_HANDLE, 3, FI_HANDLE - 0x14u - 2048u);
	CHECK(fi_left());
	fi_try(FI_HANDLE, 3, FI_WORK - 0x1000u);
	CHECK(fi_left());
	/* sectors that are no file's of the disc: a directory's, the room
	 * between two files, a file said to be longer than it is, the
	 * volume's start, past the disc */
	fi_open(FI_SUB, 2048, 0);
	fi_try(FI_HANDLE, 1, FI_BUF);
	CHECK(fi_left());
	fi_open(FI_B + 12, 2048, 0);
	fi_try(FI_HANDLE, 1, FI_BUF);
	CHECK(fi_left());
	fi_open(FI_A, FI_A_SIZE + 2048u, 0);
	fi_try(FI_HANDLE, 4, FI_BUF);
	CHECK(fi_left());
	fi_open(FI_VOLUME + 16u, 2048, 0);
	fi_try(FI_HANDLE, 1, FI_BUF);
	CHECK(fi_left());
	fi_open(FI_END + 5u, 2048, 0);
	fi_try(FI_HANDLE, 1, FI_BUF);
	CHECK(fi_left());
	/* the image not read */
	fi_open(FI_A, FI_A_SIZE, 0);
	fi_read_fails = 1;
	fi_try(FI_HANDLE, 3, FI_BUF);
	CHECK(fi_left());
	fi_read_fails = 0;
	/* (and read again, it is done) */
	fi_try(FI_HANDLE, 3, FI_BUF);
	CHECK(fi_done(FI_A, 3, FI_BUF, 0));
	/* a disc that is not an image (a real disc in a drive), no disc */
	fi_open(FI_A, FI_A_SIZE, 0);
	pdc_patch_disc_opened(fi_sector, NULL, FI_VOLUME, FI_END, 1);
	CHECK(!pdc_patch_fast_io());
	fi_try(FI_HANDLE, 3, FI_BUF);
	CHECK(fi_left());
	pdc_patch_disc_closed();
	fi_try(FI_HANDLE, 3, FI_BUF);
	CHECK(fi_left());
	/* the option off: a state saved with it on comes to the trap once more */
	pdc_patch_disc_opened(fi_sector, NULL, FI_VOLUME, FI_END, 0);
	fi_try(FI_HANDLE, 3, FI_BUF);
	CHECK(fi_done(FI_A, 3, FI_BUF, 0));
	fi_open(FI_A, FI_A_SIZE, 0);
	pdc_patch_manager_set_fast_io(0);
	pdc_patch_manager_start(0, 0);
	CHECK(!pdc_patch_fast_io());
	fi_try(FI_HANDLE, 3, FI_BUF);
	CHECK(fi_left());
	fi_call(FI_HANDLE, 3, FI_BUF);
	trap(120, FI_READ);
	CHECK(cpu.pc == FI_READ + 2);
	/* a disc put in with the option off does not turn it on */
	pdc_patch_disc_opened(fi_sector, NULL, FI_VOLUME, FI_END, 0);
	CHECK(!pdc_patch_fast_io());

	pdc_patch_disc_closed();
	pdc_patch_disc_read = NULL;
	free(fi_kept);
	fi_kept = NULL;
	printf("ika_test: the read done at once\n");
}

/* (with the disc's boot file: the routines above are its own, loaded at
 * 0x8C010000; ika_disc.sh) */
static int geometry_boot(const char *path)
{
	static const struct { const u16 *code; size_t n; u32 at; } parts[] =
	{
		{ it_near_code, sizeof(it_near_code) / 2, IT_NEAR },
		{ it_strip_code, sizeof(it_strip_code) / 2, IT_STRIP },
		{ it_v_code, sizeof(it_v_code) / 2, IT_V },
		{ it_strip2_code, sizeof(it_strip2_code) / 2, IT_STRIP2 },
		{ it_vl_code, sizeof(it_vl_code) / 2, IT_VL }
	};
	FILE *f = fopen(path, "rb");
	size_t p, i;
	int ok = f != NULL;

	for (p = 0; ok && p < sizeof(parts) / sizeof(parts[0]); p++)
	{
		if (fseek(f, (long)(parts[p].at - 0x8C010000u), SEEK_SET))
			ok = 0;
		for (i = 0; ok && i < parts[p].n; i++)
		{
			const int lo = fgetc(f), hi = fgetc(f);

			ok = lo != EOF && hi != EOF && (u16)(lo | hi << 8) == parts[p].code[i];
		}
	}
	if (f)
		fclose(f);
	printf("ika_test boot: the models' routines %s the disc's\n", ok ? "are" : "are NOT");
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
	host_default_nan();
	/* (the disc's boot file alone: ika_disc.sh) */
	if (argc == 3 && !strcmp(argv[1], "boot"))
		return geometry_boot(argv[2]);
	mem = (u8 *)calloc(1, MEM_SIZE);
	if (!mem)
		return 1;
	memset(&cpu, 0, sizeof(cpu));
	CHECK(ika->trap && ika->settle && ika->loaded);
	/* (Fast I/O Enhancements' part alone) */
	if (argc == 2 && !strcmp(argv[1], "fastio"))
	{
		fastio();
		free(mem);
		printf(fails ? "ika_test fastio: %d FAILED\n" : "ika_test fastio: ok\n", fails);
		return fails != 0;
	}
	tables();
	cadence();
	waits();
	fields();
	chooser();
	pictures();
	states();
	ring();
	slowdown();
	geometry();
	fastio();
	free(mem);
	if (fails)
	{
		printf("ika_test: %d FAILED\n", fails);
		return 1;
	}
	printf("ika_test: ok\n");
	return 0;
}
