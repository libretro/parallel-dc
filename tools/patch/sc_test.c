/* T1401N's FPS Unlock (core/patch/patch_sc.c), by itself and with no
 * disc: its tables, how many of a rate's turns step the fight, what a
 * picture between two steps is drawn from and that the step's own state
 * is back after it, what a picture writes of the game's own variables
 * (kept once a step), the lists' ends for a picture without a step, and
 * a view that jumps (sh tools/patch/sc_run.sh). */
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

/* the patch's words and the game's, as patch_sc.c has them */
#define FLAG    0x8C010188u
#define ACC     0x8C01018Cu
#define SEQ     0x8C010190u
#define CAVE    0x8C010118u
#define CAVE_END 0x8C010188u
#define DESC_AT 0x8C267304u
#define DESC    0x8C33D9F4u
#define CAMERA  0x8C266D24u
#define OWN     0x8C25F000u /* one of the game's own variables */
#define HEAP    0x8C8C3000u /* a word of its heap */

static const pdc_patch_title_t *sc = &pdc_patch_title_sc;

static u32 get(u32 a) { return _vmem_ReadMem32(a); }
static void put(u32 a, u32 v) { _vmem_WriteMem32(a, v); }
static void putf(u32 a, float f) { u32 v; memcpy(&v, &f, 4); put(a, v); }
static float getf(u32 a) { u32 v = get(a); float f; memcpy(&f, &v, 4); return f; }
static int near(float a, float b) { return a - b < 0.0001f && b - a < 0.0001f; }

static const pdc_patch_write_t *find(const pdc_patch_write_t *t, size_t n, u32 address)
{
	size_t i;

	for (i = 0; i < n; i++)
		if (t[i].address == address)
			return &t[i];
	return NULL;
}

static void tables(void)
{
	const pdc_patch_write_t *off, *on, *on90, *idle, *idle_off;
	size_t off_n = 0, on_n = 0, on90_n = 0, idle_n = 0, idle_off_n = 0, i;
	static const u32 entries[5] = { 0x8C031514u, 0x8C031518u, 0x8C031524u, 0x8C031534u, 0x8C031538u };

	off  = sc->fps_unlock(0, &off_n);
	on   = sc->fps_unlock(120, &on_n);
	on90 = sc->fps_unlock(90, &on90_n);
	CHECK(off && on && on == on90 && on_n == on90_n && on_n == off_n);
	/* 60 is the game's own program at an exact 60 Hz */
	CHECK(sc->fps_unlock(60, &i) == off && i == off_n);
	CHECK(sc->cpu_percent(60) == 100 && sc->cpu_percent(90) == 150 && sc->cpu_percent(120) == 200);
	for (i = 0; on && off && i < on_n && i < off_n; i++)
	{
		CHECK(on[i].bits == 32 && off[i].bits == 32 && on[i].address == off[i].address);
		/* the patch's own words (the flag, the count, the steps) are in no table */
		CHECK(on[i].address != FLAG && on[i].address != ACC && on[i].address != SEQ);
		/* its code is where the game has nothing */
		if (on[i].address >= CAVE && on[i].address < CAVE_END)
			CHECK(off[i].value == 0);
	}
	/* the loop's five ways into it lead into its code */
	for (i = 0; on && i < 5; i++)
	{
		const pdc_patch_write_t *w = find(on, on_n, entries[i]);

		CHECK(w && w->value >= CAVE && w->value < CAVE_END && !(w->value & 1));
	}
	/* off, three of them are the game's own functions and two padding (nop, nop) */
	CHECK(off && find(off, off_n, 0x8C031514u)->value == 0x8C222D20u);
	CHECK(off && find(off, off_n, 0x8C031518u)->value == 0x8C02014Cu);
	CHECK(off && find(off, off_n, 0x8C031524u)->value == 0x8C063040u);
	CHECK(off && find(off, off_n, 0x8C031534u)->value == 0x00090009u);

	idle     = sc->idle_loops(1, &idle_n);
	idle_off = sc->idle_loops(0, &idle_off_n);
	CHECK(idle && idle_off && idle_n == 13 && idle_off_n == 13);
	for (i = 0; idle && idle_off && i < idle_n; i++)
	{
		/* a jsr @Rn made a sleep */
		CHECK(idle[i].bits == 16 && idle[i].value == 0x001B);
		CHECK(idle_off[i].address == idle[i].address && (idle_off[i].value & 0xF0FF) == 0x400B);
	}
	CHECK(sc->option_code && !strcmp(sc->option_code, "patch_sc_code_opt"));
}

/* One turn of the game's loop up to its picture: 1 for one that steps */
static unsigned turns;
static int turn(unsigned fps)
{
	/* (a rate whose turns never stop stepping, or never step, ends the test) */
	if (++turns > 100000)
	{
		printf("FAIL: the turns do not step as a rate's do\n");
		exit(1);
	}
	sc->call(fps, 1);
	return get(FLAG) != 0;
}

static void fresh(void)
{
	memset(mem, 0, MEM_SIZE);
	turns = 0;
	put(DESC_AT, DESC);
	/* (a state was loaded: nothing kept is of it) */
	put(SEQ, 0x7FFF0000u);
}

static void cadence(unsigned fps)
{
	unsigned i, steps = 0, run = 0, longest = 0;

	fresh();
	for (i = 0; i < fps * 10; i++)
	{
		const u32 seq = get(SEQ);

		if (turn(fps))
		{
			steps++;
			run = 0;
			CHECK(get(SEQ) == seq + 1);
		}
		else
		{
			CHECK(get(SEQ) == seq);
			if (++run > longest)
				longest = run;
		}
		sc->call(fps, 2);
		sc->call(fps, 3);
	}
	/* sixty steps a second, and never two pictures without one */
	CHECK(steps == 600);
	CHECK(longest == 1);
}

static void between(unsigned fps)
{
	unsigned step = 0, checked = 0;
	u32 own_before = 0;
	float was = 0, now = 0;

	fresh();
	while (step < 80)
	{
		const int stepped = turn(fps);
		const int last = ((get(ACC) + 60) % fps) < 60;
		float t;

		if (stepped)
		{
			/* the step: a place moves, a count counts, a place far away jumps */
			step++;
			was = now;
			now = 10.0f + (float)step * 0.25f;
			putf(OWN, now);
			putf(HEAP, -now);
			put(OWN + 4, step);
			putf(OWN + 0x40, (step & 1) ? 500.0f : -500.0f);
			own_before = get(OWN + 8);
		}
		t = (float)(get(ACC) + fps - 60) / (float)fps;
		CHECK(t > 0.0f && t <= 1.0f);
		sc->call(fps, 2);
		if (step > 3)
		{
			const float want = stepped && t < 1.0f ? was + (now - was) * t : now;

			CHECK(near(getf(OWN), want));
			/* (a page of the heap is found to change within some steps) */
			if (step > 60)
				CHECK(near(getf(HEAP), -want));
			CHECK(get(OWN + 4) == step);
			CHECK(getf(OWN + 0x40) == ((step & 1) ? 500.0f : -500.0f));
			checked++;
		}
		/* the picture writes a variable of its own */
		put(OWN + 8, get(OWN + 8) + 1);
		sc->call(fps, 3);
		/* the step's state is back, to the bit */
		CHECK(getf(OWN) == now);
		CHECK(getf(HEAP) == -now);
		/* and what the pictures wrote is there once a step */
		if (step > 3)
			CHECK(get(OWN + 8) == own_before + (last ? 1 : 0));
	}
	CHECK(checked > 70);
}

/* A picture standing changed over a vertical blank is put back there */
static void blank(void)
{
	unsigned step = 0;

	fresh();
	for (;;)
	{
		if (turn(120))
		{
			putf(OWN, 1.0f + (float)(++step) * 0.5f);
			if (step == 6)
				break;
		}
		sc->call(120, 2);
		sc->call(120, 3);
	}
	sc->call(120, 2);
	CHECK(getf(OWN) == 3.75f);
	sc->vblank(120);
	CHECK(getf(OWN) == 4.0f);
	sc->call(120, 3);
	CHECK(getf(OWN) == 4.0f);
}

/* The view jumps: the pictures of that step are the step's */
static void cut(void)
{
	unsigned step = 0;

	fresh();
	putf(CAMERA + 0x3C, 1.0f);
	for (;;)
	{
		if (turn(120))
		{
			step++;
			putf(OWN, (float)step * 0.5f);
			putf(CAMERA, 0.5f + (float)step * 0.01f);
			if (step == 6)
			{
				putf(CAMERA, -0.5f);
				break;
			}
		}
		sc->call(120, 2);
		if (step == 5 && get(FLAG))
			CHECK(getf(OWN) == 2.25f);
		sc->call(120, 3);
	}
	sc->call(120, 2);
	CHECK(getf(OWN) == 3.0f);
	sc->call(120, 3);
}

/* What a step sent to the lists kept in memory is still theirs for the
 * picture that follows without a step */
static void lists(void)
{
	unsigned step = 0, i;

	fresh();
	for (i = 0; i < 4; i++)
		put(DESC - 0x24 + i * 4, 0xACD00000u + i * 0x10000);
	for (;;)
	{
		const int stepped = turn(120);

		/* (the game's own start of a turn: the lists are empty) */
		for (i = 0; i < 4; i++)
			put(DESC + 4 + i * 4, 0xACD00020u + i * 0x10000);
		if (stepped)
		{
			step++;
			for (i = 0; i < 4; i++)
				put(DESC + 4 + i * 4, 0xACD00020u + i * 0x10000 + 0x40 * (i + step));
		}
		sc->call(120, 2);
		for (i = 0; step > 1 && i < 4; i++)
			CHECK(get(DESC + 4 + i * 4) == 0xACD00020u + i * 0x10000 + 0x40 * (i + step));
		sc->call(120, 3);
		if (step == 8 && !stepped)
			break;
	}
}

int main(void)
{
	mem = (u8 *)malloc(MEM_SIZE);
	if (!mem)
		return 1;
	memset(&ip_meta, ' ', sizeof(ip_meta));

	CHECK(!strcmp(sc->product, "T1401N") && !strcmp(sc->version, "V1.000"));
	CHECK(sc->vblank && sc->call);
	tables();
	cadence(90);
	cadence(120);
	between(90);
	between(120);
	blank();
	cut();
	lists();
	/* at 60 and off the patch's side does nothing */
	fresh();
	sc->call(60, 1);
	sc->vblank(60);
	CHECK(get(FLAG) == 0 && get(ACC) == 0);

	free(mem);
	if (fails)
	{
		printf("sc_test: %d FAILED\n", fails);
		return 1;
	}
	printf("sc_test: ok\n");
	return 0;
}
