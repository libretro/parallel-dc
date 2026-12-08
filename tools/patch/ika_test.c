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

int main(void)
{
	mem = (u8 *)calloc(1, MEM_SIZE);
	if (!mem)
		return 1;
	memset(&cpu, 0, sizeof(cpu));
	CHECK(ika->trap && ika->settle && ika->loaded);
	tables();
	cadence();
	waits();
	fields();
	chooser();
	pictures();
	states();
	ring();
	slowdown();
	free(mem);
	if (fails)
	{
		printf("ika_test: %d FAILED\n", fails);
		return 1;
	}
	printf("ika_test: ok\n");
	return 0;
}
