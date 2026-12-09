/* T1401N's FPS Unlock (core/patch/patch_sc.c), by itself and with no
 * disc: its tables, how many of a rate's turns step the fight, what a
 * picture between two steps is drawn from and that the step's own state
 * is back after it, what a picture writes of the game's own variables
 * (kept once a step), the lists' ends for a picture without a step, a
 * view that jumps, the shadows' volumes moved for a picture between two
 * steps; that a state saved at any moment of a turn holds the step's own
 * memory, that nothing kept is used after a state is saved or loaded
 * (the core that saved and one that loads draw the same), that a turn
 * goes by nothing but the state's own words (a frontend that runs
 * ahead), what is and is not put between two steps of memory taken
 * from the disc's own fight (a spark's colour, the libraries' memory
 * and a computer fighter's work area are not), and what happens past
 * each bound (sh tools/patch/sc_run.sh). */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include <time.h>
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
/* the machine's memory: a Dreamcast's, or with Expansion RAM a NAOMI's */
unsigned RAM_SIZE = 16u * 1024u * 1024u, VRAM_SIZE = 8u * 1024u * 1024u;
/* video and sound memory (none here but jgr_test's) */
VArray2 vram, aica_ram;

static u8 *other_mem, *kept_mem;
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* the patch's words and the game's, as patch_sc.c has them */
#define FLAG    0x8C010188u
#define ACC     0x8C01018Cu
#define SEQ     0x8C010190u
#define ENDS    0x8C010194u
#define BLANKS  0x8C24A904u
#define WARM    16          /* steps after a load whose pictures are the steps' own */
#define CAVE    0x8C010118u
#define CAVE_END 0x8C010188u
#define FADE_CODE 0x8C27C800u /* the fade's way, after the game's variables */
#define DESC_AT 0x8C267304u
#define DESC    0x8C33D9F4u
#define CAMERA  0x8C266D24u
#define OWN     0x8C25F000u /* one of the game's own variables */
#define HEAP    0x8C8C3000u /* a word of its heap */
#define SOUND   0x8C281C00u /* one of the music's buffers */

/* patch_sc.c's counts, in its order */
enum
{
	N_BLENDS, N_SENT, N_LIST, N_BLENDS_OVER, N_SENT_OVER, N_LIST_OVER,
	N_CUTS, N_FALSE, N_FALSE_ADDRESS, N_STEPS, N_BETWEEN, N_FALSE_WORD,
	N_FALSE_VALUE, N_UNDO, N_UNDO_OVER
};
extern u32 pdc_patch_sc_counts[];

static const pdc_patch_title_t *sc = &pdc_patch_title_sc;

static u32 get(u32 a) { return _vmem_ReadMem32(a); }
static void put(u32 a, u32 v) { _vmem_WriteMem32(a, v); }
static void putf(u32 a, float f) { u32 v; memcpy(&v, &f, 4); put(a, v); }
static float getf(u32 a) { u32 v = get(a); float f; memcpy(&f, &v, 4); return f; }
static int near(float a, float b) { return a - b < 0.0001f && b - a < 0.0001f; }
static int sc_near_px(float a, float b) { return a - b < 0.01f && b - a < 0.01f; }
static int sc_far_px(float a, float b) { return a - b > 12.0f || b - a > 12.0f; }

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
		/* the patch's own words (the flag, the counts, the steps, the
		 * lists' ends) are in no table */
		CHECK(on[i].address < FLAG || on[i].address >= ENDS + 12);
		/* its code is where the game has nothing */
		if ((on[i].address >= CAVE && on[i].address < CAVE_END)
				|| (on[i].address >= FADE_CODE && on[i].address < FADE_CODE + 0x30u))
			CHECK(off[i].value == 0);
	}
	/* the loop's five ways into it lead into its code: the fade's into
	 * the code after the game's variables */
	for (i = 0; on && i < 5; i++)
	{
		const pdc_patch_write_t *w = find(on, on_n, entries[i]);

		if (entries[i] == 0x8C031518u)
			CHECK(w && w->value == FADE_CODE && find(on, on_n, FADE_CODE + 0x2Cu)
					&& find(on, on_n, FADE_CODE + 0x2Cu)->value == 0x8C02014Cu);
		else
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

static u32 acc(void) { return get(ACC) & 0xFF; }
/* the picture of this turn is the last of its step */
static int last_of(unsigned fps) { return ((acc() + 60) % fps) < 60; }
/* and how far from the step before it is drawn */
static float part_of(unsigned fps) { return (float)(acc() + fps - 60) / (float)fps; }

static void fresh(void)
{
	memset(mem, 0, MEM_SIZE);
	turns = 0;
	put(DESC_AT, DESC);
	sc->loaded(120);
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
	unsigned step = 0, checked = 0, mixed = 0;
	u32 own_before = 0;
	float was = 0, now = 0;

	fresh();
	while (step < 100)
	{
		const int stepped = turn(fps);
		const float t = part_of(fps);

		if (stepped)
		{
			/* the step finds what one picture left of the step before */
			if (step > WARM + 2)
				CHECK(get(OWN + 8) == own_before + 1);
			/* the step: a place moves, a count counts, a place far away jumps */
			step++;
			was = now;
			now = 10.0f + (float)step * 0.25f;
			putf(OWN, now);
			putf(HEAP, -now);
			putf(SOUND, now);
			put(OWN + 4, step);
			putf(OWN + 0x40, (step & 1) ? 500.0f : -500.0f);
			own_before = get(OWN + 8);
		}
		CHECK(t > 0.0f && t <= 1.0f);
		sc->call(fps, 2);
		{
			/* the steps' own for some steps after a load, then between two */
			const float want = step > WARM && stepped && t < 1.0f ? was + (now - was) * t : now;

			CHECK(near(getf(OWN), want));
			if (want != now)
				mixed++;
			/* (a page of the heap is found to change within some steps) */
			if (step > 80)
				CHECK(near(getf(HEAP), -want));
			CHECK(get(OWN + 4) == step);
			if (step)
				CHECK(getf(OWN + 0x40) == ((step & 1) ? 500.0f : -500.0f));
			/* the music's samples are never anything but themselves */
			CHECK(getf(SOUND) == now);
			checked++;
		}
		/* the picture writes a variable of its own, from what the step
		 * left: what another picture of the step wrote has been taken back */
		if (step > WARM + 1)
			CHECK(get(OWN + 8) == own_before);
		put(OWN + 8, get(OWN + 8) + 1);
		sc->call(fps, 3);
		/* the step's state is back, to the bit */
		CHECK(getf(OWN) == now);
		CHECK(getf(HEAP) == -now);
		/* and between two pictures memory holds what one picture wrote,
		 * as at the game's own rate */
		if (step > WARM + 1)
			CHECK(get(OWN + 8) == own_before + 1);
	}
	CHECK(checked > 100 && mixed > 40);
}

/* The fight to step n: one place that moves */
static float place(unsigned n) { return 1.0f + (float)n * 0.5f; }

/* Turns until the picture of a step past WARM that is drawn between two
 * steps is being drawn (after call 2); the step's number */
static unsigned to_between(unsigned fps)
{
	unsigned step = 0;

	for (;;)
	{
		const int stepped = turn(fps);

		if (stepped)
			putf(OWN, place(++step));
		sc->call(fps, 2);
		if (stepped && step > WARM + 2 && part_of(fps) < 1.0f)
			return step;
		sc->call(fps, 3);
	}
}

/* A picture standing changed over a vertical blank is put back there */
static void blank(void)
{
	unsigned step;

	fresh();
	step = to_between(120);
	CHECK(getf(OWN) == (place(step - 1) + place(step)) / 2);
	sc->vblank(120);
	CHECK(getf(OWN) == place(step));
	sc->call(120, 3);
	CHECK(getf(OWN) == place(step));
}

/* A state saved at any moment of a turn holds the step's own memory:
 * settle() before a turn's first call, between each two, and after the
 * last, at every part of a rate's cadence. (A run of the core ends
 * between two instructions of the SH4, and this side changes memory at
 * its calls and at the vertical blank only.) And all that is kept is
 * dropped by it, as by a load: the pictures after it are the steps' own
 * until WARM steps are seen, then drawn between two steps again. */
static void settled(unsigned fps)
{
	unsigned at, phase, saves = 0, standing = 0;

	for (at = 0; at < 4; at++)
		for (phase = 0; phase < fps / 30; phase++)
		{
			const unsigned save_at = (WARM + 10) * fps / 60 + phase;
			unsigned step = 0, saved_step = 0, n, mixed = 0;

			fresh();
			putf(OWN, place(0));
			for (n = 0; n < 2 * fps; n++)
			{
				const int save = n == save_at;
				int stepped;

				if (save && at == 0)
				{
					sc->settle();
					CHECK(getf(OWN) == place(step));
					saves++;
					saved_step = step;
				}
				stepped = turn(fps);
				if (stepped)
					putf(OWN, place(++step));
				if (save && at == 1)
				{
					sc->settle();
					CHECK(getf(OWN) == place(step));
					saves++;
					saved_step = step - (stepped ? 1 : 0);
				}
				sc->call(fps, 2);
				if (getf(OWN) != place(step))
				{
					mixed++;
					CHECK(near(getf(OWN), place(step - 1) + 0.5f * part_of(fps)));
					/* (none for WARM steps after the save) */
					CHECK(n <= save_at || step > saved_step + WARM);
				}
				if (save && at == 2)
				{
					if (getf(OWN) != place(step))
						standing++;
					sc->settle();
					CHECK(getf(OWN) == place(step));
					saves++;
					saved_step = step;
					/* (and once more: nothing is put back twice) */
					sc->settle();
					CHECK(getf(OWN) == place(step));
				}
				sc->call(fps, 3);
				CHECK(getf(OWN) == place(step));
				if (save && at == 3)
				{
					sc->settle();
					CHECK(getf(OWN) == place(step));
					saves++;
					saved_step = step;
				}
			}
			/* (drawn between two steps before the save, and again after) */
			CHECK(mixed >= (fps - 60) * (120 - 2 * WARM - 14) / 60);
		}
	CHECK(saves == 4 * (fps / 30) && standing >= 1);
}

/* The core that saved a state and goes on, and a core that has not run
 * the game and loads it: the same pictures from there on, whatever the
 * first had kept, words of the heap's among it. (The game's time goes
 * by how long its pictures take: its randomness is a timer's.) Each
 * picture's memory, as a sum, with a save at a turn against a load. */
static void save_as_load(unsigned fps)
{
	static u32 sums[2][512];
	int pass;

	for (pass = 0; pass < 2; pass++)
	{
		unsigned step = 0, n;

		fresh();
		put(HEAP + 0x1004, 1234);
		for (n = 0; n < 4 * fps && n < 512; n++)
		{
			u32 sum = 0, k;

			if (n == 2 * fps + 1)
			{
				if (pass)
				{
					/* (a core with nothing kept: what a load leaves,
					 * after a fight of another's) */
					memset(at(HEAP), 0x55, 0x3000);
					putf(OWN, 77.0f);
					for (k = 0; k < 40; k++)
					{
						turn(fps);
						sc->call(fps, 2);
						sc->call(fps, 3);
					}
					memcpy(mem, kept_mem, MEM_SIZE);
					sc->loaded(fps);
				}
				else
				{
					sc->settle();
					memcpy(kept_mem, mem, MEM_SIZE);
				}
			}
			if (turn(fps))
			{
				step++;
				putf(OWN, place(step));
				/* a page of the heap that begins to change some steps
				 * after the state (what was kept of it before must not
				 * tell), and one that stops */
				if (step > 141)
					putf(HEAP + 0x1000, place(step));
				if (step < 150)
					putf(HEAP + 0x2000, place(step));
			}
			sc->call(fps, 2);
			for (k = OWN; k < OWN + 0x10; k += 4)
				sum = sum * 31 + get(k);
			sum = sum * 31 + get(HEAP + 0x1000);
			sum = sum * 31 + get(HEAP + 0x2000);
			sc->call(fps, 3);
			sums[pass][n] = sum;
			if (pass && n > 2 * fps)
				CHECK(sums[0][n] == sums[1][n]);
		}
	}
}

/* A state is loaded: nothing kept on this side is of it. The memory is
 * another fight's; what a picture between two steps and a picture that
 * is not its step's last would be given from what was kept must not
 * come. The pictures are the steps' own until WARM steps are seen. */
static void load(unsigned fps, int told)
{
	unsigned step, n, own = 0, seen = 0;

	fresh();
	step = to_between(fps);
	sc->call(fps, 3);
	/* (a picture's own variable, written by this side into what it keeps) */
	put(OWN + 8, 7);
	CHECK(step > WARM);
	/* the other fight */
	memset(at(0x8C24A000u), 0, 0x33000);
	putf(OWN, 100.0f);
	put(OWN + 8, 1000);
	if (told)
		sc->loaded(fps);
	else
		/* (not told: the count of steps is not what this side left) */
		put(SEQ, get(SEQ) + 100);
	step = 0;
	for (n = 0; n < fps; n++)
	{
		const int stepped = turn(fps);

		if (stepped)
		{
			putf(OWN, 100.0f + (float)(++step));
			own = get(OWN + 8);
		}
		sc->call(fps, 2);
		if (step <= WARM)
		{
			CHECK(getf(OWN) == 100.0f + (float)step);
			seen++;
		}
		put(OWN + 8, get(OWN + 8) + 1);
		sc->call(fps, 3);
		CHECK(getf(OWN) == 100.0f + (float)step);
		if (step && step <= WARM)
			/* nothing a picture wrote is taken back from what was kept */
			CHECK(get(OWN + 8) >= own + 1 && get(OWN + 8) >= 1000);
	}
	CHECK(seen > WARM);
}

/* A frontend that runs ahead: after every turn a state is saved, a turn
 * is run that the frontend throws away (with a fight of its own in it),
 * and the state is loaded. The memory each kept turn leaves has to be
 * what it leaves without any of that, the vertical blanks' counts and
 * the lists' ends included: a turn goes by the state's words alone, and
 * the fight is the same whether the pictures are drawn between two
 * steps (without) or are the steps' own (with). */
static void one_turn(unsigned fps, unsigned *step, float push)
{
	unsigned i;

	/* the vertical blank before the turn, and the game's handler */
	sc->vblank(fps);
	put(BLANKS, get(BLANKS) + 1);
	put(BLANKS + 4, get(BLANKS) ^ 1);
	/* the game's own start of a turn: the lists are empty */
	for (i = 0; i < 4; i++)
		put(DESC + 4 + i * 4, 0xACD00020u + i * 0x10000);
	if (turn(fps))
	{
		putf(OWN, place(++*step) + push);
		for (i = 0; i < 4; i++)
			put(DESC + 4 + i * 4, 0xACD00020u + i * 0x10000 + 0x40 * (i + *step % 7));
	}
	sc->call(fps, 2);
	put(OWN + 8, get(OWN + 8) + (get(OWN) & 0xFF));
	sc->call(fps, 3);
}

static void ahead(unsigned fps)
{
	unsigned n, step = 0, step2 = 0, i;

	/* without: the memory after each turn, kept as a sum */
	static u32 sums[2][512];
	int pass;

	for (pass = 0; pass < 2; pass++)
	{
		fresh();
		step = 0;
		for (i = 0; i < 4; i++)
			put(DESC - 0x24 + i * 4, 0xACD00000u + i * 0x10000);
		for (n = 0; n < 4 * fps && n < 512; n++)
		{
			u32 sum = 0, k;

			one_turn(fps, &step, 0);
			if (pass)
			{
				/* saved (what stands changed is put back first), a turn
				 * thrown away, loaded */
				sc->settle();
				memcpy(kept_mem, mem, MEM_SIZE);
				step2 = step;
				one_turn(fps, &step2, 3.0f);
				memcpy(mem, kept_mem, MEM_SIZE);
				sc->loaded(fps);
			}
			/* (all but what the picture counts for itself, which is
			 * counted once a picture where none is taken back) */
			for (k = 0x8C24A000u; k < 0x8C27D000u; k += 4)
				if (k != OWN + 8)
					sum = sum * 31 + get(k);
			for (k = CAVE; k < ENDS + 12; k += 4)
				sum = sum * 31 + get(k);
			for (k = DESC - 0x24; k < DESC + 0x14; k += 4)
				sum = sum * 31 + get(k);
			sums[pass][n] = sum;
			if (pass)
				CHECK(sums[0][n] == sums[1][n]);
		}
		/* the game's count goes up sixty times a second, and the word
		 * its handler makes of it is made of it still */
		CHECK(get(BLANKS) >= 240 - 1 && get(BLANKS) <= 240 + 1);
		CHECK(get(BLANKS + 4) == (get(BLANKS) ^ 1));
	}
}

/* The view jumps: the pictures of that step are the step's */
static void cut(void)
{
	unsigned step = 0;
	const u32 cuts = pdc_patch_sc_counts[N_CUTS];

	fresh();
	putf(CAMERA + 0x3C, 1.0f);
	for (;;)
	{
		if (turn(120))
		{
			step++;
			putf(OWN, (float)step * 0.5f);
			putf(CAMERA, 0.5f + (float)step * 0.01f);
			if (step == WARM + 6)
			{
				putf(CAMERA, -0.5f);
				break;
			}
		}
		sc->call(120, 2);
		if (step == WARM + 5 && get(FLAG))
			CHECK(getf(OWN) == (float)step * 0.5f - 0.25f);
		sc->call(120, 3);
	}
	CHECK(pdc_patch_sc_counts[N_CUTS] == cuts);
	sc->call(120, 2);
	CHECK(getf(OWN) == (float)step * 0.5f);
	CHECK(pdc_patch_sc_counts[N_CUTS] == cuts + 1);
	sc->call(120, 3);
}

/* What a step sent to the lists kept in memory is still theirs for the
 * picture that follows without a step, from the state's own words: a
 * load in between changes nothing of it */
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
		else if (step & 1)
			sc->loaded(120);
		sc->call(120, 2);
		for (i = 0; step > 0 && i < 4; i++)
			CHECK(get(DESC + 4 + i * 4) == 0xACD00020u + i * 0x10000 + 0x40 * (i + step));
		sc->call(120, 3);
		if (step == 8 && !stepped)
			break;
	}
	/* ends that no list of the state's can have are left alone */
	turn(120);
	put(ENDS, 0x00123450u);
	for (i = 0; i < 4; i++)
		put(DESC + 4 + i * 4, 0xACD00020u + i * 0x10000);
	if (!get(FLAG))
	{
		sc->call(120, 2);
		CHECK(get(DESC + 4) == 0xACD00020u);
		sc->call(120, 3);
	}
}

/* ---- the shadows' volumes ----
 * The first list as a step sends it: for each volume a parameter and
 * triangles, as many as face the light that step. On a picture between
 * two steps each volume stands moved back whole by the part of the way
 * its middle has come that is still to go, so its middle is between the
 * two steps' as the fighter it belongs to is; and the list is the
 * step's again after the picture. */
#define LIST0 0x8CD00020u
#define VOLS  3

static unsigned vol_tris(unsigned v, unsigned step) { return 20 + v * 3 + (step * (v + 1)) % 4; }
/* (the third volume jumps at step WARM + 6: another in its place) */
static float vol_x(unsigned v, unsigned step)
{
	return 100.0f + 200.0f * (float)v + (float)step * (3.0f - 2.5f * (float)v)
		+ (v == 2 && step >= WARM + 6 ? 300.0f : 0.0f);
}
static float vol_y(unsigned v, unsigned step) { return 300.0f + 40.0f * (float)v + (float)step * 0.5f; }
static float vol_z(unsigned v, unsigned step) { return 0.2f + 0.05f * (float)v + (float)step * 0.001f; }

/* writes the list a step sends, returns its end */
static u32 vol_send(unsigned step, unsigned count, int broken)
{
	u32 a = LIST0;
	unsigned v, t, k;

	for (v = 0; v < count; v++)
	{
		put(a, 0x81800040u);
		put(a + 4, 0x20000000u);
		for (k = 2; k < 8; k++)
			put(a + k * 4, 0);
		a += 32;
		for (t = 0; t < vol_tris(v, step); t++)
		{
			put(a, broken && t == 3 ? 0x00000007u : 0xF0000000u);
			for (k = 0; k < 3; k++)
			{
				/* corners round the volume's place, the same shape of
				 * corners whatever the step */
				putf(a + 4 + k * 12, vol_x(v, step) + (float)((t * 7 + k * 3) % 11) - 5.0f);
				putf(a + 8 + k * 12, vol_y(v, step) + (float)((t * 5 + k) % 7) - 3.0f);
				putf(a + 12 + k * 12, vol_z(v, step));
			}
			for (k = 10; k < 16; k++)
				put(a + k * 4, 0);
			a += 64;
		}
	}
	return a;
}

static void vol_middle(unsigned v, unsigned step, float *mid)
{
	u32 a = LIST0 + 32;
	unsigned i, t, k;

	for (i = 0; i < v; i++)
		a += 32 + 64 * vol_tris(i, step);
	mid[0] = mid[1] = mid[2] = 0;
	for (t = 0; t < vol_tris(v, step); t++)
		for (k = 0; k < 9; k++)
			mid[k % 3] += getf(a + t * 64 + 4 + k * 4);
	for (k = 0; k < 3; k++)
		mid[k] /= (float)(vol_tris(v, step) * 3);
}

static void volumes(unsigned fps)
{
	static u32 sent[4096];
	static float mids[2][VOLS][3];
	unsigned step = 0, i, moved = 0, own = 0, jumped = 0;
	u32 end = LIST0, words = 0;

	fresh();
	for (i = 0; i < 4; i++)
		put(DESC - 0x24 + i * 4, 0xACD00000u + i * 0x10000);
	while (step < WARM + 12)
	{
		const int stepped = turn(fps);
		/* two volumes at step WARM + 4, and a word that is no
		 * triangle's in the list at WARM + 9 */
		const unsigned count = step + (stepped ? 1 : 0) == WARM + 4 ? 2 : VOLS;
		unsigned v, k;

		/* (the list the turn before sent, as the step sent it, once the
		 * next turn begins: what was put between two steps stays in it
		 * until it is sent, at the end of a turn) */
		for (i = 0; step && i < words; i++)
			if (get(LIST0 + i * 4) != sent[i])
			{
				CHECK(get(LIST0 + i * 4) == sent[i]);
				break;
			}

		for (i = 0; i < 4; i++)
			put(DESC + 4 + i * 4, 0xACD00020u + i * 0x10000);
		if (stepped)
		{
			step++;
			end = vol_send(step, count, step == WARM + 9);
			words = (end - LIST0) / 4;
			CHECK(words <= 4096);
			for (i = 0; i < words; i++)
				sent[i] = get(LIST0 + i * 4);
			memcpy(mids[1], mids[0], sizeof(mids[0]));
			for (v = 0; v < count; v++)
				vol_middle(v, step, mids[0][v]);
			put(DESC + 4, 0xAC000000u | (end & 0x00FFFFFFu));
		}
		sc->call(fps, 2);
		if (stepped && step > WARM + 2)
		{
			const float t = part_of(fps);
			/* (and after the state saved at WARM + 8 every one is) */
			const int plain = step >= WARM + 9 || step == WARM + 4 || step == WARM + 5;

			for (v = 0; v < count; v++)
			{
				float mid[3];
				const int jump = v == 2 && step == WARM + 6;

				vol_middle(v, step, mid);
				for (k = 0; k < 3; k++)
				{
					const float want = t >= 1.0f || plain || jump ? mids[0][v][k]
						: mids[1][v][k] + (mids[0][v][k] - mids[1][v][k]) * t;

					/* the acceptance number: the volume's middle less
					 * where its fighter is drawn, which is that part of
					 * the way too, is what it is on a step's picture */
					CHECK(mid[k] - want < 0.01f && want - mid[k] < 0.01f);
				}
				if (t < 1.0f && !plain && !jump)
					moved++;
				else if (t < 1.0f)
					own++;
				if (jump && t < 1.0f)
					jumped++;
			}
			if (step == WARM + 8 && t < 1.0f)
			{
				unsigned changed = 0;

				/* a state saved while the picture is drawn */
				for (i = 0; i < words; i++)
					if (get(LIST0 + i * 4) != sent[i])
						changed++;
				CHECK(changed > 100);
				sc->settle();
				for (i = 0; i < words; i++)
					CHECK(get(LIST0 + i * 4) == sent[i]);
			}
		}
		sc->call(fps, 3);
	}
	CHECK(moved == 11 && own >= 8 && jumped == 1);
}

/* ---- memory of the disc's own fight ----
 * Blocks of 16 words as two consecutive steps of the first fight left
 * them (arcade mode, stage 1, the timer held still), and which of their
 * words a picture half way between the two is given a number between:
 * the numbers that moved, and none of the addresses, counts and packed
 * words beside them. */
typedef struct
{
	u32 address;
	u32 was[16], now[16];
	u16 between; /* bit n: word n is put between the two */
} fixture_t;

static const fixture_t fixtures[] =
{
	/* the view (the matrix a picture is drawn with begins at +0x24) */
	{ 0x8C266D00u,
	  { 0x00000000u, 0x41B57A84u, 0x40FEDEA3u, 0xBF7FCCDCu, 0x00000000u, 0x431A146Au, 0x441AF913u, 0x409B1B01u,
	    0x3F800000u, 0x3F7FD35Du, 0xBA08558Du, 0x3D1723C8u, 0x00000000u, 0x00000000u, 0xBF7FF97Eu, 0xBC66E640u },
	  { 0x00000000u, 0x41B57A84u, 0x40FEDEA3u, 0xBF7FCCDCu, 0x00000000u, 0x4319453Fu, 0x441AF856u, 0x409B26E0u,
	    0x3F800000u, 0x3F7FD35Du, 0xBA08558Du, 0x3D1723C8u, 0x00000000u, 0x00000000u, 0xBF7FF97Eu, 0xBC66E640u },
	  0x00E0 },
	/* two counts that swap, an address, and a fighter's place */
	{ 0x8C24A900u,
	  { 0x00000000u, 0x00000766u, 0x00000767u, 0x8C329A80u, 0x00000000u, 0x00000000u, 0x41000000u, 0x40B909EEu,
	    0x3E311652u, 0x00000000u, 0x00000000u, 0x40B909EEu, 0x3E311652u, 0x00000000u, 0x00000000u, 0x00E4E1C0u },
	  { 0x00000000u, 0x00000767u, 0x00000766u, 0x8C329A80u, 0x00000000u, 0x00000000u, 0x41000000u, 0x40B9186Au,
	    0x3E310876u, 0x00000000u, 0x00000000u, 0x40B9186Au, 0x3E310876u, 0x00000000u, 0x00000000u, 0x00E4E1C0u },
	  0x1980 },
	/* two addresses that swap beside numbers that move */
	{ 0x8C262800u,
	  { 0x00FF0000u, 0x8C266F64u, 0x8C263710u, 0x8C265190u, 0x441992EEu, 0xBE969707u, 0x3D1723C8u, 0x00000000u,
	    0xC494ED37u, 0x3F4ED0FBu, 0xBDCF924Au, 0x00000000u, 0x41B57A84u, 0x40FEDEA3u, 0xBF7FCCDCu, 0x00000000u },
	  { 0x00FF0000u, 0x8C266F64u, 0x8C265190u, 0x8C263710u, 0x441992EEu, 0xBE969707u, 0x3D1723C8u, 0x00000000u,
	    0xC494E6EBu, 0x3F5AF298u, 0xBDDBBF3Eu, 0x00000000u, 0x41B57A84u, 0x40FEDEA3u, 0xBF7FCCDCu, 0x00000000u },
	  0x0700 },
	/* a bone: flags, an address that changes, numbers */
	{ 0x8C269C40u,
	  { 0x00000000u, 0x00010301u, 0x8C25F1F4u, 0x3EDCAC08u, 0x00000000u, 0x00000000u, 0xBE1FBE76u, 0x00000000u,
	    0x00000000u, 0xC004BB8Au, 0x3FCD3011u, 0x3D0C5F09u, 0xC0066179u, 0x3F82A9E6u, 0xBD131D0Cu, 0xC004A972u },
	  { 0x00000000u, 0x00010301u, 0x8C260C74u, 0x3EDCAC08u, 0x00000000u, 0x00000000u, 0xBE1FBE76u, 0x00000000u,
	    0x00000000u, 0xC004A6F8u, 0x3FCD732Eu, 0x3D08299Bu, 0xC0062DBEu, 0x3F82E8F0u, 0xBD15D80Cu, 0xC004A972u },
	  0x7E00 }
};

static void chooser(void)
{
	const size_t count = sizeof(fixtures) / sizeof(fixtures[0]);
	unsigned step = 0;
	size_t f, w;

	fresh();
	for (;;)
	{
		const int stepped = turn(120);

		if (stepped)
		{
			step++;
			for (f = 0; f < count; f++)
				for (w = 0; w < 16; w++)
					put(fixtures[f].address + (u32)w * 4,
							(step & 1) ? fixtures[f].now[w] : fixtures[f].was[w]);
		}
		sc->call(120, 2);
		if (stepped && step > WARM + 2 && (step & 1))
		{
			for (f = 0; f < count; f++)
				for (w = 0; w < 16; w++)
				{
					const u32 got = get(fixtures[f].address + (u32)w * 4);
					float a, b, c;

					memcpy(&a, &fixtures[f].was[w], 4);
					memcpy(&b, &fixtures[f].now[w], 4);
					c = a + (b - a) * 0.5f;
					if (fixtures[f].between & (1 << w))
						CHECK(got != fixtures[f].now[w] && near(getf(fixtures[f].address + (u32)w * 4), c));
					else
						CHECK(got == fixtures[f].now[w]);
				}
		}
		sc->call(120, 3);
		for (f = 0; stepped && f < count; f++)
			for (w = 0; w < 16; w++)
				CHECK(get(fixtures[f].address + (u32)w * 4)
						== ((step & 1) ? fixtures[f].now[w] : fixtures[f].was[w]));
		if (step == WARM + 9)
			break;
	}
}

/* A packed colour whose top byte makes it look a number, as the fight's
 * sparks have (0x8C8B6B74): put between two steps while it looks one,
 * and never again once it has held what is none */
static void colour(void)
{
	static const u32 values[6] = { 0xB8FFE8E8u, 0xB8FFE0E0u, 0xB8FFD8D8u, 0xCCFFD8D8u, 0xB8FFD0D0u, 0xB8FFC8C8u };
	const u32 falses = pdc_patch_sc_counts[N_FALSE];
	unsigned step = 0, mixed_before = 0, mixed_after = 0;

	fresh();
	while (step < WARM + 8)
	{
		const int stepped = turn(120);
		u32 now = 0;

		if (stepped)
		{
			step++;
			putf(OWN + 0x80, (float)step);
			now = step <= WARM + 3 ? values[0] : values[step - WARM - 3];
			put(OWN + 0x84, now);
		}
		sc->call(120, 2);
		if (stepped && get(OWN + 0x84) != now)
		{
			if (step <= WARM + 5)
				mixed_before++;
			else
				mixed_after++;
		}
		sc->call(120, 3);
	}
	CHECK(mixed_before == 2 && mixed_after == 0);
	CHECK(pdc_patch_sc_counts[N_FALSE] == falses + 1);
}

/* The same colour where the game keeps it, as a spark of the fight has
 * it (0x8C8B6864: a sprite's parameter for the tile accelerator, four
 * words, then its colour and one more): never put between two steps,
 * and so never one that proves no number. Nor is a word of the
 * libraries' memory, whatever it looks like, nor one of the effects'
 * pool, from the head the game keeps the address of to the end the
 * head names; the number beside each that is the game's is. */
static void spark(void)
{
	static const u32 values[6] = { 0xB8FFE8E8u, 0xB8FFE0E0u, 0xB8FFD8D8u, 0xCCFFD8D8u, 0xB8FFD0D0u, 0xB8FFC8C8u };
	static const u32 header[4] = { 0xA0840009u, 0xCA400000u, 0x8491A0EDu, 0x2A0C0200u };
	const u32 falses = pdc_patch_sc_counts[N_FALSE];
	const u32 at_spark = HEAP + 0x864, library = 0x8C31CA24u;
	unsigned step = 0, mixed = 0, numbers = 0, i;

	fresh();
	put(0x8C27D988u, HEAP + 0x10C0);
	put(HEAP + 0x10C0, 0x6666656Fu);
	put(HEAP + 0x10D0, HEAP + 0x1300);
	for (i = 0; i < 4; i++)
		put(at_spark + i * 4, header[i]);
	/* (a page of the heap is looked at for some steps before it is seen to change) */
	while (step < 68)
	{
		const int stepped = turn(120);

		if (stepped)
		{
			step++;
			put(at_spark + 0x10, step <= 63 ? values[0] : values[step - 63]);
			putf(at_spark + 0x14, 0.25f * (float)step);
			putf(at_spark + 0x20, 0.5f * (float)step);
			putf(library, 0.5f * (float)step);
			putf(HEAP + 0x1100, 0.5f * (float)step);
			putf(HEAP + 0x12FC, 0.5f * (float)step);
			putf(HEAP + 0x1300, 0.5f * (float)step);
			putf(SOUND, 0.5f * (float)step);
		}
		sc->call(120, 2);
		if (stepped && step > 62)
		{
			if (get(at_spark + 0x10) != (step <= 63 ? values[0] : values[step - 63])
					|| getf(at_spark + 0x14) != 0.25f * (float)step
					|| getf(library) != 0.5f * (float)step || getf(SOUND) != 0.5f * (float)step
					|| getf(HEAP + 0x1100) != 0.5f * (float)step
					|| getf(HEAP + 0x12FC) != 0.5f * (float)step)
				mixed++;
			if (getf(HEAP + 0x1300) == 0.5f * (float)step - 0.25f)
				numbers++;
			if (getf(at_spark + 0x20) == 0.5f * (float)step - 0.25f)
				numbers++;
		}
		sc->call(120, 3);
	}
	CHECK(mixed == 0 && numbers == 12);
	CHECK(pdc_patch_sc_counts[N_FALSE] == falses);
}

/* ---- what a step sends that a turn without one has to send again ----
 * The tile accelerator's input as the test's own: the blocks given to
 * it, in order, since the picture's turn began. */
static u32 ta_blocks[4096][8];
static u32 ta_count;

static void ta_take(u32 *blocks, u32 count)
{
	u32 i;

	for (i = 0; i < count && ta_count < 4096; i++, ta_count++)
		memcpy(ta_blocks[ta_count], blocks + i * 8, 32);
}

static u32 ta_input(const u32 **blocks)
{
	*blocks = &ta_blocks[0][0];
	return ta_count;
}

/* The pause menu's window, as the step of the fight paused at stage 2
 * (Xianghua and Sophitia, 1P PAUSE: CANCEL, COMMAND LIST, OPTIONS,
 * QUIT) sends it straight to the accelerator: 15 opaque polygons, 81
 * blocks, taken from the game's memory as it had them. */
static const u32 pause_window[] =
{
	0x80880002u, 0xC8000000u, 0x20800000u, 0x00000000u, 0x3B803F5Eu, 0x43B1EE30u,
	0xFF6C796Eu, 0x00000000u, 0xE0000000u, 0x43C90000u, 0x42C80000u, 0x45034000u,
	0x3EFC3F41u, 0x43AA29D0u, 0xFFE0E0E0u, 0x00000000u, 0xE0000000u, 0x436E0000u,
	0x42C80000u, 0x45034000u, 0x3B803F5Eu, 0x43B1EE30u, 0xFF808080u, 0x00000000u,
	0xE0000000u, 0x43C90000u, 0x42D80000u, 0x45034000u, 0x3EFC3F41u, 0x43AA29D0u,
	0xFF080820u, 0x00000000u, 0xE0000000u, 0x436E0000u, 0x42D80000u, 0x45034000u,
	0x3B803F5Eu, 0x43B1EE30u, 0xFF080820u, 0x00000000u, 0xE0000000u, 0x43A00000u,
	0x43160000u, 0x45034000u, 0x3EFC3F41u, 0x43AA29D0u, 0xFF202080u, 0x00000000u,
	0xE0000000u, 0x436E0000u, 0x43400000u, 0x45034000u, 0x3B803F5Eu, 0x43B1EE30u,
	0xFF080820u, 0x00000000u, 0xE0000000u, 0x43C90000u, 0x43400000u, 0x45034000u,
	0x3EFC3F41u, 0x43AA29D0u, 0xFF080820u, 0x00000000u, 0xE0000000u, 0x436E0000u,
	0x43480000u, 0x45034000u, 0x3B803F5Eu, 0x43B1EE30u, 0xFFD0D0D0u, 0x00000000u,
	0xF0000000u, 0x43C90000u, 0x43480000u, 0x45034000u, 0x3EFC3F41u, 0x43AA29D0u,
	0xFF808080u, 0x00000000u, 0x80880002u, 0xC8000000u, 0x20800000u, 0x00000000u,
	0x3B803F5Eu, 0x43B1EE30u, 0xFFD0D0D0u, 0x00000000u, 0xE0000000u, 0x43660000u,
	0x42D80000u, 0x45034000u, 0x3EFC3F41u, 0x43AA29D0u, 0xFF808080u, 0x00000000u,
	0xE0000000u, 0x43660000u, 0x43400000u, 0x45034000u, 0x3B803F5Eu, 0x43B1EE30u,
	0xFFD0D0D0u, 0x00000000u, 0xE0000000u, 0x436E0000u, 0x42D80000u, 0x45034000u,
	0x3EFC3F41u, 0x43AA29D0u, 0xFF080820u, 0x00000000u, 0xF0000000u, 0x436E0000u,
	0x43400000u, 0x45034000u, 0x3B803F5Eu, 0x43B1EE30u, 0xFF080820u, 0x00000000u,
	0x80880002u, 0xC8000000u, 0x20800000u, 0x00000000u, 0x3EFC3F41u, 0x43AA29D0u,
	0xFF080820u, 0x00000000u, 0xE0000000u, 0x43CD0000u, 0x42D80000u, 0x45034000u,
	0x3B803F5Eu, 0x43B1EE30u, 0xFFE0E0E0u, 0x00000000u, 0xE0000000u, 0x43CD0000u,
	0x43400000u, 0x45034000u, 0x3EFC3F41u, 0x43AA29D0u, 0xFF808080u, 0x00000000u,
	0xE0000000u, 0x43C90000u, 0x42D80000u, 0x45034000u, 0x3B803F5Eu, 0x43B1EE30u,
	0xFF080820u, 0x00000000u, 0xE0000000u, 0x43C90000u, 0x43400000u, 0x45034000u,
	0x3EFC3F41u, 0x43AA29D0u, 0xFF080820u, 0x00000000u, 0xF0000000u, 0x43A00000u,
	0x43160000u, 0x45034000u, 0x3B803F5Eu, 0x43B1EE30u, 0xFF202080u, 0x00000000u,
	0x80880002u, 0xC8000000u, 0x20800000u, 0x00000000u, 0x3EFC3F41u, 0x43AA29D0u,
	0xFF080820u, 0x00000000u, 0xE0000000u, 0x43660000u, 0x42D80064u, 0x45034000u,
	0x3B803F5Eu, 0x43B1EE30u, 0xFF808080u, 0x00000000u, 0xE0000000u, 0x436E0000u,
	0x42D80000u, 0x45034000u, 0x3EFC3F41u, 0x43AA29D0u, 0xFF080820u, 0x00000000u,
	0xE0000000u, 0x436645BFu, 0x42D3DC21u, 0x45034000u, 0x3B803F5Eu, 0x43B1EE30u,
	0xFF808080u, 0x00000000u, 0xF0000000u, 0x4367123Fu, 0x42D00074u, 0x45034000u,
	0x3EFC3F41u, 0x43AA29D0u, 0xFF808080u, 0x00000000u, 0x80880002u, 0xC8000000u,
	0x20800000u, 0x00000000u, 0x3B803F5Eu, 0x43B1EE30u, 0xFF808080u, 0x00000000u,
	0xE0000000u, 0x4367123Fu, 0x42D00074u, 0x45034000u, 0x3EFC3F41u, 0x43AA29D0u,
	0xFF808080u, 0x00000000u, 0xE0000000u, 0x436E0000u, 0x42D80000u, 0x45034000u,
	0x3B803F5Eu, 0x43B1EE30u, 0xFF080820u, 0x00000000u, 0xE0000000u, 0x436857B4u,
	0x42CCAFF7u, 0x45034000u, 0x3EFC3F41u, 0x43AA29D0u, 0xFF808080u, 0x00000000u,
	0xF0000000u, 0x4369FFB7u, 0x42CA2516u, 0x45034000u, 0x3B803F5Eu, 0x43B1EE30u,
	0xFF808080u, 0x00000000u, 0x80880002u, 0xC8000000u, 0x20800000u, 0x00000000u,
	0x3EFC3F41u, 0x43AA29D0u, 0xFF808080u, 0x00000000u, 0xE0000000u, 0x4369FFB7u,
	0x42CA2516u, 0x45034000u, 0x3B803F5Eu, 0x43B1EE30u, 0xFF808080u, 0x00000000u,
	0xE0000000u, 0x436E0000u, 0x42D80000u, 0x45034000u, 0x3EFC3F41u, 0x43AA29D0u,
	0xFF080820u, 0x00000000u, 0xE0000000u, 0x436BEDAFu, 0x42C88BB4u, 0x45034000u,
	0x3B803F5Eu, 0x43B1EE30u, 0xFF808080u, 0x00000000u, 0xF0000000u, 0x436DFFCDu,
	0x42C80000u, 0x45034000u, 0x3EFC3F41u, 0x43AA29D0u, 0xFF808080u, 0x00000000u,
	0x80880002u, 0xC8000000u, 0x20800000u, 0x00000000u, 0x3B803F5Eu, 0x43B1EE30u,
	0xFF808080u, 0x00000000u, 0xE0000000u, 0x43C8FFE6u, 0x42C80000u, 0x45034000u,
	0x3EFC3F41u, 0x43AA29D0u, 0xFFE0E0E0u, 0x00000000u, 0xE0000000u, 0x43C90000u,
	0x42D80000u, 0x45034000u, 0x3B803F5Eu, 0x43B1EE30u, 0xFF080820u, 0x00000000u,
	0xE0000000u, 0x43CA08DFu, 0x42C88B65u, 0x45034000u, 0x3EFC3F41u, 0x43AA29D0u,
	0xFFE0E0E0u, 0x00000000u, 0xF0000000u, 0x43CAFFE2u, 0x42CA247Fu, 0x45034000u,
	0x3B803F5Eu, 0x43B1EE30u, 0xFFE0E0E0u, 0x00000000u, 0x80880002u, 0xC8000000u,
	0x20800000u, 0x00000000u, 0x3EFC3F41u, 0x43AA29D0u, 0xFFE0E0E0u, 0x00000000u,
	0xE0000000u, 0x43CAFFE2u, 0x42CA247Fu, 0x45034000u, 0x3B803F5Eu, 0x43B1EE30u,
	0xFFE0E0E0u, 0x00000000u, 0xE0000000u, 0x43C90000u, 0x42D80000u, 0x45034000u,
	0x3EFC3F41u, 0x43AA29D0u, 0xFF080820u, 0x00000000u, 0xE0000000u, 0x43CBD402u,
	0x42CCAF69u, 0x45034000u, 0x3B803F5Eu, 0x43B1EE30u, 0xFFE0E0E0u, 0x00000000u,
	0xF0000000u, 0x43CC76BAu, 0x42CFFF6Eu, 0x45034000u, 0x3EFC3F41u, 0x43AA29D0u,
	0xFFE0E0E0u, 0x00000000u, 0x80880002u, 0xC8000000u, 0x20800000u, 0x00000000u,
	0x3B803F5Eu, 0x43B1EE30u, 0xFFE0E0E0u, 0x00000000u, 0xE0000000u, 0x43CC76BAu,
	0x42CFFF6Eu, 0x45034000u, 0x3EFC3F41u, 0x43AA29D0u, 0xFFE0E0E0u, 0x00000000u,
	0xE0000000u, 0x43C90000u, 0x42D80000u, 0x45034000u, 0x3B803F5Eu, 0x43B1EE30u,
	0xFF080820u, 0x00000000u, 0xE0000000u, 0x43CCDD13u, 0x42D3DB5Fu, 0x45034000u,
	0x3EFC3F41u, 0x43AA29D0u, 0xFFE0E0E0u, 0x00000000u, 0xF0000000u, 0x43CD0000u,
	0x42D7FF36u, 0x45034000u, 0x3B803F5Eu, 0x43B1EE30u, 0xFFE0E0E0u, 0x00000000u,
	0x80880002u, 0xC8000000u, 0x20800000u, 0x00000000u, 0x3EFC3F41u, 0x43AA29D0u,
	0xFFE0E0E0u, 0x00000000u, 0xE0000000u, 0x43CD0000u, 0x433FFF9Bu, 0x45034000u,
	0x3B803F5Eu, 0x43B1EE30u, 0xFF808080u, 0x00000000u, 0xE0000000u, 0x43C90000u,
	0x43400000u, 0x45034000u, 0x3EFC3F41u, 0x43AA29D0u, 0xFF080820u, 0x00000000u,
	0xE0000000u, 0x43CCDD26u, 0x434211BEu, 0x45034000u, 0x3B803F5Eu, 0x43B1EE30u,
	0xFF808080u, 0x00000000u, 0xF0000000u, 0x43CC76E0u, 0x4343FFC5u, 0x45034000u,
	0x3EFC3F41u, 0x43AA29D0u, 0xFF808080u, 0x00000000u, 0x80880002u, 0xC8000000u,
	0x20800000u, 0x00000000u, 0x3B803F5Eu, 0x43B1EE30u, 0xFF808080u, 0x00000000u,
	0xE0000000u, 0x43CC76E0u, 0x4343FFC5u, 0x45034000u, 0x3EFC3F41u, 0x43AA29D0u,
	0xFF808080u, 0x00000000u, 0xE0000000u, 0x43C90000u, 0x43400000u, 0x45034000u,
	0x3B803F5Eu, 0x43B1EE30u, 0xFF080820u, 0x00000000u, 0xE0000000u, 0x43CBD437u,
	0x4345A7E0u, 0x45034000u, 0x3EFC3F41u, 0x43AA29D0u, 0xFF808080u, 0x00000000u,
	0xF0000000u, 0x43CB0024u, 0x4346ED74u, 0x45034000u, 0x3B803F5Eu, 0x43B1EE30u,
	0xFF808080u, 0x00000000u, 0x80880002u, 0xC8000000u, 0x20800000u, 0x00000000u,
	0x3EFC3F41u, 0x43AA29D0u, 0xFF808080u, 0x00000000u, 0xE0000000u, 0x43CB0024u,
	0x4346ED74u, 0x45034000u, 0x3B803F5Eu, 0x43B1EE30u, 0xFF808080u, 0x00000000u,
	0xE0000000u, 0x43C90000u, 0x43400000u, 0x45034000u, 0x3EFC3F41u, 0x43AA29D0u,
	0xFF080820u, 0x00000000u, 0xE0000000u, 0x43CA0928u, 0x4347BA26u, 0x45034000u,
	0x3B803F5Eu, 0x43B1EE30u, 0xFF808080u, 0x00000000u, 0xF0000000u, 0x43C90032u,
	0x43480000u, 0x45034000u, 0x3EFC3F41u, 0x43AA29D0u, 0xFF808080u, 0x00000000u,
	0x80880002u, 0xC8000000u, 0x20800000u, 0x00000000u, 0x3B803F5Eu, 0x43B1EE30u,
	0xFF808080u, 0x00000000u, 0xE0000000u, 0x436E0064u, 0x43480000u, 0x45034000u,
	0x3EFC3F41u, 0x43AA29D0u, 0xFFD0D0D0u, 0x00000000u, 0xE0000000u, 0x436E0000u,
	0x43400000u, 0x45034000u, 0x3B803F5Eu, 0x43B1EE30u, 0xFF080820u, 0x00000000u,
	0xE0000000u, 0x436BEE41u, 0x4347BA4Du, 0x45034000u, 0x3EFC3F41u, 0x43AA29D0u,
	0xFFD0D0D0u, 0x00000000u, 0xF0000000u, 0x436A0065u, 0x4346EDD9u, 0x45034000u,
	0x3B803F5Eu, 0x43B1EE30u, 0xFFD0D0D0u, 0x00000000u, 0x80880002u, 0xC8000000u,
	0x20800000u, 0x00000000u, 0x3EFC3F41u, 0x43AA29D0u, 0xFFD0D0D0u, 0x00000000u,
	0xE0000000u, 0x436A0065u, 0x4346EDD9u, 0x45034000u, 0x3B803F5Eu, 0x43B1EE30u,
	0xFFD0D0D0u, 0x00000000u, 0xE0000000u, 0x436E0000u, 0x43400000u, 0x45034000u,
	0x3EFC3F41u, 0x43AA29D0u, 0xFF080820u, 0x00000000u, 0xE0000000u, 0x4368581Fu,
	0x4345A86Eu, 0x45034000u, 0x3B803F5Eu, 0x43B1EE30u, 0xFFD0D0D0u, 0x00000000u,
	0xF0000000u, 0x4367128Bu, 0x43440048u, 0x45034000u, 0x3EFC3F41u, 0x43AA29D0u,
	0xFFD0D0D0u, 0x00000000u, 0x80880002u, 0xC8000000u, 0x20800000u, 0x00000000u,
	0x3B803F5Eu, 0x43B1EE30u, 0xFFD0D0D0u, 0x00000000u, 0xE0000000u, 0x4367128Bu,
	0x43440048u, 0x45034000u, 0x3EFC3F41u, 0x43AA29D0u, 0xFFD0D0D0u, 0x00000000u,
	0xE0000000u, 0x436E0000u, 0x43400000u, 0x45034000u, 0x3B803F5Eu, 0x43B1EE30u,
	0xFF080820u, 0x00000000u, 0xE0000000u, 0x436645E7u, 0x43421281u, 0x45034000u,
	0x3EFC3F41u, 0x43AA29D0u, 0xFFD0D0D0u, 0x00000000u, 0xF0000000u, 0x43660000u,
	0x43400064u, 0x45034000u, 0x3B803F5Eu, 0x43B1EE30u, 0xFFD0D0D0u, 0x00000000u
};
#define PAUSE_BLOCKS (sizeof(pause_window) / 32)

/* what the game does with its pointer for the accelerator: blocks to
 * where it points, straight or to memory as its store queue sends them */
static void game_send(u32 slot, const u32 *blocks, u32 count)
{
	const u32 at = get(slot);
	u32 i;

	if (((at >> 26) & 7) == 4)
		pdc_patch_ta((u32 *)blocks, count);
	else
		for (i = 0; i < count * 8; i++)
			put(0x8C000000u | ((at & 0x00FFFFFFu) + i * 4), blocks[i]);
	put(slot, (at & 0xFC000000u) | ((at + count * 32) & 0x03FFFFFFu));
}

static u32 window_polygons(void)
{
	u32 i, n = 0;

	for (i = 0; i < ta_count; i++)
		if (ta_blocks[i][0] == 0x80880002u && ta_blocks[i][1] == 0xC8000000u)
			n++;
	return n;
}

/* The pause window on every picture, at every part of a rate's cadence,
 * before the picture's own and with the game's pointer where sending it
 * would have left it; from a state loaded on a turn that does not step
 * as well. (Before, a picture without a step had none: the window
 * flickered at 90 and 120.) */
static void pause_menu(unsigned fps)
{
	static const u32 picture[8] = { 0x80880002u, 0xC9000000u, 0x20800000u };
	unsigned n, steps = 0, pictures = 0;

	fresh();
	pdc_patch_ta = ta_take;
	pdc_patch_ta_input = ta_input;
	put(DESC + 0x14, 0x10000000u);
	for (n = 0; n < fps * 2; n++)
	{
		int stepped;

		/* the game's start of a scene: its pointer at the start */
		put(DESC, 0x10000000u);
		ta_count = 0;
		stepped = turn(fps);
		if (stepped)
		{
			steps++;
			game_send(DESC, pause_window, PAUSE_BLOCKS);
		}
		sc->call(fps, 2);
		CHECK(get(DESC) == 0x10000000u + PAUSE_BLOCKS * 32 || n == 0);
		game_send(DESC, picture, 1);
		/* the window, and the picture's own after it */
		CHECK(window_polygons() == 15 || n == 0);
		CHECK(ta_count == PAUSE_BLOCKS + 1 || n == 0);
		CHECK(ta_count < 1 || memcmp(ta_blocks[ta_count - 1], picture, 32) == 0);
		CHECK(ta_count < 2 || memcmp(ta_blocks[0], pause_window, 32) == 0);
		pictures++;
		sc->call(fps, 3);
		if (n == fps)
		{
			/* a state saved and loaded: the window is the state's */
			sc->settle();
			sc->loaded(fps);
		}
	}
	CHECK(steps == 120 && pictures == fps * 2);
	pdc_patch_ta = NULL;
	pdc_patch_ta_input = NULL;
}

/* The fade (0x8C02014C) draws: on a turn that steps, between its calls
 * 4 and 5, it adds a sprite to the second list; on one that does not,
 * call 4 alone, the sprite has to be in the list all the same */
static void fade_sprite(unsigned fps)
{
	static const u32 sprite[24] =
	{
		0xA08C0001u, 0x80400000u, 0x9491A4C0u, 0, 0x80000000u, 0, 0, 0,
		0xF0000000u, 0, 0, 0x45505000u, 0x44200000u, 0, 0x45505000u, 0x44200000u,
		0x43F00000u, 0x45505000u, 0, 0x43F00000u, 0, 0, 0, 0
	};
	unsigned n, with = 0;
	u32 i;

	fresh();
	for (i = 0; i < 4; i++)
		put(DESC - 0x24 + i * 4, 0xACD00000u + i * 0x10000);
	for (n = 0; n < fps * 2; n++)
	{
		int stepped;
		u32 end;

		for (i = 0; i < 4; i++)
			put(DESC + 4 + i * 4, 0xACD00020u + i * 0x10000);
		stepped = turn(fps);
		if (stepped)
			put(DESC + 4 + 4, get(DESC + 4 + 4) + 0x40);   /* the step's */
		sc->call(fps, 2);
		put(DESC + 4 + 4, get(DESC + 4 + 4) + 0x20);       /* the picture's */
		sc->call(fps, 3);
		end = get(DESC + 4 + 4);
		sc->call(fps, 4);
		if (stepped)
		{
			for (i = 0; i < 24; i++)
				put(0x8C000000u | ((end & 0x00FFFFFFu) + i * 4), sprite[i] + (i == 3 ? n : 0));
			put(DESC + 4 + 4, end + 96);
			sc->call(fps, 5);
		}
		if (n > 2 && get(DESC + 4 + 4) == end + 96)
		{
			for (i = 0; i < 24; i++)
				if (get(0x8C000000u | ((end & 0x00FFFFFFu) + i * 4)) != sprite[i] + (i == 3 ? n - (stepped ? 0 : 1) : 0))
					break;
			if (i == 24)
				with++;
		}
	}
	/* (the sprite of the step of each picture, on every one) */
	CHECK(with == fps * 2 - 3);
}

/* A fighter's pose, kept twice: each step writes it into the copy the
 * other was the last time and names the two. A picture between two
 * steps shows it between the two steps' poses, in both copies; and the
 * fighter's root as drawn moves as much into every picture. (Before, it
 * was put between the pose of two steps ago and the new: half way at
 * 120, the step before's, so the fighter stood still on one picture of
 * two and moved twice as far on the other.) */
#define POSE_A 0x8C25F134u
#define POSE_B (POSE_A + 0x1A80u)

static float pose_at(unsigned step, u32 k) { return 0.5f + 0.01f * (float)step + 0.001f * (float)(k % 64); }

static void poses(unsigned fps)
{
	unsigned step = 0, n, k;
	float last = 0, moves[3] = { 0, 0, 0 };
	unsigned counted[3] = { 0, 0, 0 };

	fresh();
	put(0x8C250704u, POSE_B);
	put(0x8C25070Cu, POSE_A);
	for (n = 0; n < fps * 2; n++)
	{
		const int stepped = turn(fps);

		if (stepped)
		{
			const u32 now = get(0x8C25070Cu), then = get(0x8C250704u);

			step++;
			put(0x8C250704u, now);
			put(0x8C25070Cu, then);
			for (k = 0; k < 0x1A80u / 4; k++)
				putf(now + k * 4, pose_at(step, k));
		}
		sc->call(fps, 2);
		if (step > WARM + 3)
		{
			const float t = part_of(fps);
			const u32 now = get(0x8C250704u), then = get(0x8C25070Cu);
			/* the root as drawn: from the copy the step wrote */
			const float root = getf(now + 0x70);

			CHECK(near(root, pose_at(step - 1, 0x1C) + (pose_at(step, 0x1C) - pose_at(step - 1, 0x1C)) * t));
			CHECK(near(getf(then + 0x70), pose_at(step - 2, 0x1C) + (pose_at(step - 1, 0x1C) - pose_at(step - 2, 0x1C)) * t));
			if (last != 0)
			{
				moves[n % 3] += root - last;
				counted[n % 3]++;
			}
			last = root;
		}
		sc->call(fps, 3);
	}
	/* as much into every picture: 1/fps of a step's way, each */
	for (k = 0; k < 3; k++)
		CHECK(!counted[k] || near(moves[k] / (float)counted[k], 0.01f * 60.0f / (float)fps));
}

/* Sprites a step sends (the scenery far off), as many as are in view:
 * one more every second step, at the front. Those of the newer step
 * that the step before had are put between the two. */
static void sprites(unsigned fps)
{
	unsigned step = 0, n, i, between = 0;

	fresh();
	for (i = 0; i < 4; i++)
		put(DESC - 0x24 + i * 4, 0xACD00000u + i * 0x10000);
	for (n = 0; n < fps * 2; n++)
	{
		const int stepped = turn(fps);
		const u32 list = 0x8CD10020u;
		u32 at = list;

		for (i = 0; i < 4; i++)
			put(DESC + 4 + i * 4, 0xACD00020u + i * 0x10000);
		if (stepped)
			step++;
		/* (the step's: sprite j at 40 j - 7 step across, 20 wide) */
		{
			const unsigned count = 10 + step / 2;

			for (i = 0; i < count; i++)
			{
				const unsigned j = count - 1 - i;
				const float x = 40.0f * (float)j - 7.0f * (float)step, y = 250.0f;
				u32 k;

				put(at, 0xA0800009u); put(at + 4, 0xCC000000u); put(at + 8, 0x9491A0EDu); put(at + 12, 0x100C4200u);
				for (k = 4; k < 8; k++)
					put(at + k * 4, 0);
				at += 32;
				put(at, 0xF0000000u);
				putf(at + 4, x); putf(at + 8, y); putf(at + 12, 0.1f);
				putf(at + 16, x + 20); putf(at + 20, y); putf(at + 24, 0.1f);
				putf(at + 28, x + 20); putf(at + 32, y + 20); putf(at + 36, 0.1f);
				putf(at + 40, x); putf(at + 44, y + 20);
				for (k = 12; k < 16; k++)
					put(at + k * 4, 0);
				at += 64;
			}
			if (stepped)
				put(DESC + 8, 0xACD00000u | (at & 0x00FFFFFFu));
		}
		if (!stepped)
			put(DESC + 8, 0xACD10020u);
		sc->call(fps, 2);
		if (stepped && step > WARM + 3 && part_of(fps) < 1.0f)
		{
			const float t = part_of(fps);
			const unsigned count = 10 + step / 2;

			/* the last sprite (j = 0) was there the step before */
			const u32 last = list + (count - 1) * 96 + 32;

			CHECK(near(getf(last + 4), -7.0f * (float)(step - 1) - 7.0f * t));
			between++;
		}
		sc->call(fps, 3);
	}
	CHECK(between > 10);
}

/* ---- what a step sends straight that is more than is kept with it ----
 * The opening's steps send up to 565 KB straight to the accelerator. A
 * stand-in for video memory: pdc_patch_ta_keep() keeps blocks in it, as
 * the PowerVR does at the top of a frame's parameters, and
 * pdc_patch_ta_kept() gives them again if their sum still holds. */
#define VIDEO_WORDS 0x20000u
static u32 video[VIDEO_WORDS];

static u32 video_sum(const u32 *w, u32 n)
{
	u32 s = 0, i;

	for (i = 0; i < n; i++)
		s = ((s << 5) | (s >> 27)) + w[i];
	return s;
}

static int video_keep(const u32 *blocks, u32 count, u32 *where, u32 *sum)
{
	if (count * 8 > VIDEO_WORDS)
		return 0;
	memcpy(video + VIDEO_WORDS - count * 8, blocks, count * 32);
	*where = (VIDEO_WORDS - count * 8) * 4;
	*sum   = video_sum(blocks, count * 8);
	return 1;
}

static int video_kept(u32 where, u32 count, u32 sum)
{
	if ((where & 31) || where / 4 + count * 8 > VIDEO_WORDS
			|| video_sum(video + where / 4, count * 8) != sum)
		return 0;
	pdc_patch_ta(video + where / 4, count);
	return 1;
}

/* 2000 blocks (64000 bytes) a step, numbered by the step; every picture
 * has the newest step's, a step's own and those between alike, from a
 * state loaded too; and none where video memory has been written over. */
#define BIG_BLOCKS 2000u

static void big_direct(unsigned fps)
{
	static u32 big[BIG_BLOCKS][8];
	unsigned n, step = 0, pictures = 0, wiped = 0;
	u32 i;

	fresh();
	pdc_patch_ta = ta_take;
	pdc_patch_ta_input = ta_input;
	pdc_patch_ta_keep = video_keep;
	pdc_patch_ta_kept = video_kept;
	memset(video, 0, sizeof(video));
	put(DESC + 0x14, 0x10000000u);
	for (n = 0; n < fps * 2; n++)
	{
		int stepped;

		put(DESC, 0x10000000u);
		ta_count = 0;
		stepped = turn(fps);
		if (stepped)
		{
			step++;
			for (i = 0; i < BIG_BLOCKS; i++)
			{
				big[i][0] = 0x80880002u;
				big[i][1] = step;
				big[i][2] = i;
			}
			game_send(DESC, &big[0][0], BIG_BLOCKS);
			ta_count = BIG_BLOCKS < 4096 ? BIG_BLOCKS : 4096;
		}
		if (!wiped && n > fps && !stepped)
		{
			/* written over since the step: none, and the pointer stays */
			video[VIDEO_WORDS - 1] ^= 1;
			sc->call(fps, 2);
			CHECK(ta_count == 0 && get(DESC) == 0x10000000u);
			wiped = 1;
		}
		else
		{
			sc->call(fps, 2);
			CHECK(n == 0 || (ta_count == BIG_BLOCKS && ta_blocks[0][1] == step
					&& ta_blocks[BIG_BLOCKS - 1][2] == BIG_BLOCKS - 1
					&& get(DESC) == 0x10000000u + BIG_BLOCKS * 32));
			pictures++;
		}
		sc->call(fps, 3);
		if (n == fps / 2)
		{
			/* a state saved and loaded: what video memory holds is the state's */
			sc->settle();
			sc->loaded(fps);
		}
	}
	CHECK(wiped && step == 120 && pictures == fps * 2 - 1);
	pdc_patch_ta = NULL;
	pdc_patch_ta_input = NULL;
	pdc_patch_ta_keep = NULL;
	pdc_patch_ta_kept = NULL;
}

/* Two steps send lists of one shape: the corners of what they draw are
 * put between the two, and the texture's coordinates (two 16-bit
 * numbers to a word, which can look one number) are the newer step's,
 * as the colours are. (Before, a fire's texture scrolled through them
 * came out smeared on the pictures between two steps.) */
static void packed_uv(unsigned fps)
{
	unsigned step = 0, n, between = 0;
	const u32 list = 0x8CD10020u;
	u32 i;

	fresh();
	for (i = 0; i < 4; i++)
		put(DESC - 0x24 + i * 4, 0xACD00000u + i * 0x10000);
	for (n = 0; n < fps * 2; n++)
	{
		const int stepped = turn(fps);
		u32 at = list, k;

		for (i = 0; i < 4; i++)
			put(DESC + 4 + i * 4, 0xACD00020u + i * 0x10000);
		if (stepped)
			step++;
		for (i = 0; i < 6; i++)
		{
			/* a polygon of packed coordinates, a vertex of it, a sprite */
			put(at, 0x80840009u); put(at + 4, 0xC9000000u); put(at + 8, 0x94B1A0D2u); put(at + 12, 0x2A8CC210u);
			for (k = 4; k < 8; k++)
				put(at + k * 4, 0);
			at += 32;
			put(at, 0xF0000000u);
			putf(at + 4, 100.0f + (float)step);
			putf(at + 8, 50.0f * (float)i);
			putf(at + 12, 0.25f);
			put(at + 16, 0x3C003C00u + step * 0x00800080u);
			put(at + 20, 0x40FF8000u + step * 0x10000u);
			put(at + 24, 0);
			put(at + 28, 0);
			at += 32;
			put(at, 0xA0800009u); put(at + 4, 0xCC000000u); put(at + 8, 0x9491A0EDu); put(at + 12, 0x100C4200u);
			put(at + 16, 0x40FF8000u + step * 0x10000u);
			for (k = 5; k < 8; k++)
				put(at + k * 4, 0);
			at += 32;
			put(at, 0xF0000000u);
			for (k = 0; k < 11; k++)
				putf(at + 4 + k * 4, (k % 3) == 2 && k < 9 ? 0.25f
						: (k % 3) == 1 ? 40.0f * (float)i : 300.0f + (float)step + (float)i);
			for (k = 12; k < 16; k++)
				put(at + k * 4, 0x3C003C00u + step * 0x00800080u);
			at += 64;
		}
		if (stepped)
			put(DESC + 8, 0xACD00000u | (at & 0x00FFFFFFu));
		else
			put(DESC + 8, 0xACD10020u);
		sc->call(fps, 2);
		if (stepped && step > WARM + 3 && part_of(fps) < 1.0f)
		{
			const float t = part_of(fps);

			at = list;
			for (i = 0; i < 6; i++)
			{
				CHECK(sc_near_px(getf(at + 36), 100.0f + (float)(step - 1) + t));
				CHECK(get(at + 48) == 0x3C003C00u + step * 0x00800080u);
				CHECK(get(at + 52) == 0x40FF8000u + step * 0x10000u);
				CHECK(get(at + 80) == 0x40FF8000u + step * 0x10000u);
				CHECK(sc_near_px(getf(at + 100), 300.0f + (float)(step - 1) + (float)i + t));
				CHECK(get(at + 148) == 0x3C003C00u + step * 0x00800080u);
				at += 160;
			}
			between++;
		}
		sc->call(fps, 3);
	}
	CHECK(between > 10);
}

/* The view turns as the fighters circle, and the scenery far off the
 * step sends with it, by 29 pixels a step, while more of what it sends
 * stands still on the screen: the scenery is put between two steps all
 * the same, where the newer step's view shows the place the step
 * before's showed it at. (Before, only what moved as most of it did,
 * within 12 pixels, was: the scenery jumped once a step.) */
static void view_turn(unsigned fps)
{
	unsigned step = 0, n, between = 0;
	const u32 list = 0x8CD10020u;
	u32 i, k;

	fresh();
	for (i = 0; i < 4; i++)
		put(DESC - 0x24 + i * 4, 0xACD00000u + i * 0x10000);
	for (n = 0; n < fps * 2; n++)
	{
		const int stepped = turn(fps);
		u32 at = list;
		float c, s;

		for (i = 0; i < 4; i++)
			put(DESC + 4 + i * 4, 0xACD00020u + i * 0x10000);
		if (stepped)
			step++;
		{
			/* the view: turned about the upright by 0.05 a step, back and
			 * forth between -0.2 and 0.2, at the middle */
			const int turned = (int)(step % 16) - 8;
			const double a = 0.05 * ((turned < 0 ? -turned : turned) - 4);

			c = (float)cos(a);
			s = (float)sin(a);
		}
		for (i = 0; i < 16; i++)
			putf(CAMERA + i * 4, 0.0f);
		putf(CAMERA, c); putf(CAMERA + 8, s); putf(CAMERA + 20, 1.0f);
		putf(CAMERA + 32, -s); putf(CAMERA + 40, c); putf(CAMERA + 60, 1.0f);
		/* (as many standing still as there are in view: one more every
		 * second step, so that two steps seldom send lists of one shape) */
		for (i = 0; i < 20u + (step & 1); i++)
		{
			const int far_off = i < 8;
			float x, y, z;

			if (far_off)
			{
				/* a place 100 away, 0.1 apart from the next */
				const float a = 0.04f * (float)i - 0.14f;
				const float px = 100.0f * (float)sin(a), pz = 100.0f * (float)cos(a);
				const float vx = px * c - pz * s, vz = px * s + pz * c;

				x = 320.0f + 576.7f * vx / vz;
				y = 200.0f;
				z = 1.0f / vz;
			}
			else
			{
				/* standing still on the screen */
				x = 30.0f * (float)i;
				y = 400.0f;
				z = 0.5f;
			}
			put(at, 0xA0800009u); put(at + 4, 0xCC000000u);
			put(at + 8, far_off ? 0x8491A0DBu : 0x9491A0EDu); put(at + 12, 0x2AACC250u);
			for (k = 4; k < 8; k++)
				put(at + k * 4, 0);
			at += 32;
			put(at, 0xF0000000u);
			putf(at + 4, x - 5); putf(at + 8, y - 5); putf(at + 12, z);
			putf(at + 16, x + 5); putf(at + 20, y - 5); putf(at + 24, z);
			putf(at + 28, x + 5); putf(at + 32, y + 5); putf(at + 36, z);
			putf(at + 40, x - 5); putf(at + 44, y + 5);
			for (k = 12; k < 16; k++)
				put(at + k * 4, 0);
			at += 64;
		}
		if (stepped)
			put(DESC + 8, 0xACD00000u | (at & 0x00FFFFFFu));
		else
			put(DESC + 8, 0xACD10020u);
		if (stepped && step > 1)
		{
			/* (one step's place and the step before's, for the check) */
			static float was[8];
			float now[8];

			for (i = 0; i < 8; i++)
				now[i] = getf(list + i * 96 + 36);
			sc->call(fps, 2);
			if (step > WARM + 3 && part_of(fps) < 1.0f)
			{
				const float t = part_of(fps);

				for (i = 0; i < 8; i++)
					CHECK(sc_near_px(getf(list + i * 96 + 36), was[i] + (now[i] - was[i]) * t)
							&& sc_far_px(now[i], was[i]));
				between++;
			}
			memcpy(was, now, sizeof(was));
		}
		else
			sc->call(fps, 2);
		sc->call(fps, 3);
	}
	CHECK(between > 10);
}

/* Past a bound the picture is the step's own, and nothing is written
 * past anything */
/* the first vertex's x of the list bounds() sends */
#define BOUND_X 0x8CD00044u

static void bounds(void)
{
	const u32 over = pdc_patch_sc_counts[N_BLENDS_OVER];
	const u32 sent_over = pdc_patch_sc_counts[N_SENT_OVER];
	const u32 list_over = pdc_patch_sc_counts[N_LIST_OVER];
	unsigned step = 0;
	u32 i;

	/* more words to put between two steps than there is room for:
	 * 40000 of the game's own variables move at once */
	fresh();
	while (step < WARM + 7)
	{
		const int stepped = turn(120);
/* (all but the view, which would be a cut) */
#define MANY_AT(i) (0x8C24B000u + (i) * 4 + ((i) >= 27000 ? 0x2000u : 0))
#define MANY(i, step) ((float)((i) % 50) + 0.25f * (float)((i) < 100 || (step) > WARM + 3 ? (step) : WARM + 3))
		if (stepped)
		{
			step++;
			for (i = 0; i < 40000; i++)
				putf(MANY_AT(i), MANY(i, step));
		}
		sc->call(120, 2);
		if (stepped && step > WARM + 1)
		{
			unsigned mixed = 0;

			for (i = 0; i < 40000; i++)
				if (getf(MANY_AT(i)) != MANY(i, step))
					mixed++;
			if (step <= WARM + 3)
				CHECK(mixed == 100);
			else
				CHECK(mixed == 0);
		}
		sc->call(120, 3);
		for (i = 0; step && i < 40000; i += 7)
			CHECK(getf(MANY_AT(i)) == MANY(i, step));
	}
	CHECK(pdc_patch_sc_counts[N_BLENDS_OVER] >= over + 2);
	CHECK(pdc_patch_sc_counts[N_BLENDS] == 32768);

	/* a step sends a list more than is kept of one: its numbers are the
	 * step's; and a list that reaches past where one is taken to end:
	 * the picture is the step's own */
	fresh();
	step = 0;
	for (i = 0; i < 4; i++)
		put(DESC - 0x24 + i * 4, 0xACD00000u + i * 0x100000);
	while (step < WARM + 8)
	{
		const int stepped = turn(120);
		const u32 words = step >= WARM + 5 ? 0x48000u : step >= WARM + 3 ? 40000u : 64u;

		/* (the list sent as the step left it, once a turn begins) */
		CHECK(!step || getf(BOUND_X) == (float)step);

		for (i = 0; i < 4; i++)
			put(DESC + 4 + i * 4, 0xACD00020u + i * 0x100000);
		if (stepped)
		{
			step++;
			put(DESC + 4, 0xACD00020u + words * 4);
			/* a polygon: its parameter and seven vertices, x y z */
			put(0x8CD00020u, 0x80800000u);
			for (i = 1; i < 8; i++)
				put(0x8CD00020u + i * 4, 0);
			for (i = 0; i < 7; i++)
			{
				const u32 v = 0x8CD00040u + i * 32;
				u32 k;

				put(v, i == 6 ? 0xF0000000u : 0xE0000000u);
				putf(v + 4, (float)step + (float)i);
				putf(v + 8, (float)i);
				putf(v + 12, 0.5f);
				for (k = 4; k < 8; k++)
					put(v + k * 4, 0);
			}
			putf(OWN, place(step));
		}
		sc->call(120, 2);
		if (stepped && step > WARM + 1)
		{
			const int list_mixed = getf(BOUND_X) != (float)step;
			const int own_mixed = getf(OWN) != place(step);

			if (step <= WARM + 3)
				CHECK(list_mixed && own_mixed);
			else if (step <= WARM + 5)
				CHECK(!list_mixed && own_mixed);
			else
				CHECK(!list_mixed && !own_mixed);
		}
		sc->call(120, 3);
	}
	CHECK(pdc_patch_sc_counts[N_SENT_OVER] > sent_over);
	CHECK(pdc_patch_sc_counts[N_LIST_OVER] > list_over);
}

/* What a picture wrote of the game's own variables is taken back before
 * the next picture of its step only where nothing else has written
 * since (an interrupt's handler, the fade the loop steps after the
 * picture); and a picture that writes more than is kept has none of it
 * taken back, with nothing written past the bound */
static void undo(void)
{
	const u32 over = pdc_patch_sc_counts[N_UNDO_OVER];
	unsigned step = 0, taken = 0, left = 0, all = 0;
	u32 i, irqs = 0;

	fresh();
	while (step < WARM + 8)
	{
		const int stepped = turn(120);
		u32 many;

		if (stepped)
		{
			step++;
			putf(OWN, place(step));
			for (i = 0; i < 5000; i++)
				put(0x8C24C000u + i * 4, step);
			put(OWN + 12, step);
		}
		many = step >= WARM + 5 ? 5000 : 3;
		sc->call(120, 2);
		if (!stepped && step > WARM + 1)
		{
			/* the second picture of a step */
			if (many == 3)
			{
				CHECK(get(0x8C24C000u) == step && get(0x8C24C008u) == step);
				taken++;
			}
			else
			{
				CHECK(get(0x8C24C000u) == step + 100 && get(0x8C24C000u + 4999 * 4) == step + 100);
				all++;
			}
			/* (what the handler wrote after the picture is the handler's) */
			CHECK(get(OWN + 12) == step + 7);
			left++;
		}
		for (i = 0; i < many; i++)
			put(0x8C24C000u + i * 4, step + 100);
		put(OWN + 12, step + 1000);
		/* (an interrupt in the middle of the picture: the pad's library
		 * and the counts of vertical blanks are its handler's) */
		put(0x8C24A4DCu, get(0x8C24A4DCu) + 1);
		put(BLANKS, get(BLANKS) + 1);
		irqs++;
		sc->call(120, 3);
		/* between two pictures memory holds what the picture wrote */
		CHECK(get(0x8C24C000u) == step + 100);
		put(OWN + 12, step + 7);
	}
	CHECK(taken >= 3 && all >= 2 && left == taken + all);
	/* nothing an interrupt's handler wrote was taken back */
	CHECK(get(0x8C24A4DCu) == irqs && get(BLANKS) == irqs);
	CHECK(pdc_patch_sc_counts[N_UNDO_OVER] >= over + 2);
	CHECK(pdc_patch_sc_counts[N_UNDO] <= 4096);
}

/* ---- Widescreen ----
 *
 * The tables (OFF, 16:9, 21:9, 32:9): the same places, none of FPS
 * Unlock's or the idle loops', the game's own words OFF; written only
 * while the game's program is there (wide_ready), at once when a state is
 * loaded, the game's words again with the option off, and nothing of
 * them put back before a state is saved. And the code they write, run
 * here by the SH4's instructions it has against the game's own: the
 * models' cull makes the same vertices and counts those inside its limit
 * (320 OFF), and the fade's rectangle is as wide as the picture. */
#define WIDE_CULL  0x8C03A9CCu
#define WIDE_LIMIT 0x8C03AA34u
#define WIDE_FADE  0x8C020388u
#define WIDE_STACK 0x8C600000u
#define WIDE_IN    0x8C610000u
#define WIDE_OUT   0x8C620000u
#define WIDE_OUT2  0x8C630000u

typedef struct wide_cpu
{
	u32 r[16];
	float fr[16];
	float xf[16];
	int t;
	u32 pc;
} wide_cpu_t;

/* One instruction at @pc; *@to set for a branch (delayed or not, as
 * *@delayed says). Returns 0 for one the test does not know. */
static int wide_op(wide_cpu_t *c, u32 pc, u32 *to, int *delayed)
{
	const u16 op = _vmem_ReadMem16(pc);
	const unsigned hi = op >> 12, n = (op >> 8) & 15, m = (op >> 4) & 15, lo = op & 15;
	const int d8 = (int)(signed char)(op & 0xFF);
	u32 v;

	if (op == 0x0009)
		return 1;
	if (op == 0x000B)
	{
		*to = 0;
		*delayed = 1;
		return 1;
	}
	if (hi == 0x4 && lo == 0xB && m == 0)
	{
		/* jsr: where the test stops */
		*to = 1;
		*delayed = 1;
		return 1;
	}
	if (hi == 0x4 && m == 1 && lo == 5)
		c->t = (s32)c->r[n] > 0;
	else if (hi == 0x4 && m == 1 && lo == 0)
		c->t = --c->r[n] == 0;
	else if (hi == 0x8 && (n == 0xB || n == 0xF || n == 0x9 || n == 0xD))
	{
		const int taken = (n == 0xB || n == 0xF) ? !c->t : c->t;

		if (taken)
		{
			*to = pc + 4 + (u32)(d8 * 2);
			*delayed = n == 0xF || n == 0xD;
		}
		else if (n == 0xF || n == 0xD)
		{
			*to = pc + 4;
			*delayed = 1;
		}
	}
	else if (hi == 0xA)
	{
		int d = op & 0xFFF;

		if (d & 0x800)
			d -= 0x1000;
		*to = pc + 4 + (u32)(d * 2);
		*delayed = 1;
	}
	else if (hi == 0xC && n == 7)
		c->r[0] = ((pc & ~3u) + 4) + (op & 0xFFu) * 4;
	else if (hi == 0xD)
		c->r[n] = get(((pc & ~3u) + 4) + (op & 0xFFu) * 4);
	else if (hi == 0xE)
		c->r[n] = (u32)d8;
	else if (hi == 0x7)
		c->r[n] += (u32)d8;
	else if (hi == 0x6 && lo == 6)
	{
		c->r[n] = get(c->r[m]);
		c->r[m] += 4;
	}
	else if (hi == 0x6 && lo == 3)
		c->r[n] = c->r[m];
	else if (hi == 0x6 && lo == 1)
		c->r[n] = (u32)(s32)(s16)_vmem_ReadMem16(c->r[m]);
	else if (hi == 0x2 && lo == 8)
		c->t = (c->r[n] & c->r[m]) == 0;
	else if (hi == 0x3 && lo == 0xE)
	{
		const u32 a = c->r[n], s1 = a + c->r[m], s2 = s1 + (u32)c->t;

		c->t = s1 < a || s2 < s1;
		c->r[n] = s2;
	}
	else if (hi == 0x0 && lo == 3 && m == 0xC)
		put(c->r[n], c->r[0]);
	else if (hi == 0x1)
		put(c->r[n] + lo * 4u, c->r[m]);
	else if (hi == 0x8 && n == 5)
	{
		v = _vmem_ReadMem16(c->r[m] + lo * 2u);
		c->r[0] = (u32)(s32)(s16)v;
	}
	else if (hi == 0xF && lo == 0xD && m == 8)
		c->fr[n] = 0.0f;
	else if (hi == 0xF && lo == 0xD && m == 9)
		c->fr[n] = 1.0f;
	else if (hi == 0xF && lo == 0xD && m == 5)
		c->fr[n] = (float)fabs(c->fr[n]);
	else if (hi == 0xF && op == (u16)(0xF1FDu | ((op & 0x0C00u))) && (op & 0x03FFu) == 0x01FDu)
	{
		/* ftrv xmtrx,fvN */
		const unsigned b = ((op >> 10) & 3) * 4;
		float o[4];
		unsigned i;

		for (i = 0; i < 4; i++)
			o[i] = c->xf[i] * c->fr[b] + c->xf[4 + i] * c->fr[b + 1] + c->xf[8 + i] * c->fr[b + 2]
				+ c->xf[12 + i] * c->fr[b + 3];
		memcpy(&c->fr[b], o, sizeof(o));
	}
	else if (hi == 0xF && lo == 9)
	{
		c->fr[n] = getf(c->r[m]);
		c->r[m] += 4;
	}
	else if (hi == 0xF && lo == 8)
		c->fr[n] = getf(c->r[m]);
	else if (hi == 0xF && lo == 0xB)
	{
		c->r[n] -= 4;
		putf(c->r[n], c->fr[m]);
	}
	else if (hi == 0xF && lo == 0xA)
		putf(c->r[n], c->fr[m]);
	else if (hi == 0xF && lo == 7)
		putf(c->r[0] + c->r[n], c->fr[m]);
	else if (hi == 0xF && lo == 0xC)
		c->fr[n] = c->fr[m];
	else if (hi == 0xF && lo == 0)
		c->fr[n] += c->fr[m];
	else if (hi == 0xF && lo == 2)
		c->fr[n] *= c->fr[m];
	else if (hi == 0xF && lo == 3)
		c->fr[n] /= c->fr[m];
	else if (hi == 0xF && lo == 5)
		c->t = c->fr[n] > c->fr[m];
	else
		return 0;
	return 1;
}

/* The SH4 from @pc until rts, or a jsr's delay slot: whether it got there */
static int wide_run(wide_cpu_t *c, u32 pc)
{
	int n;

	for (n = 0; n < 100000; n++)
	{
		u32 to = 0xFFFFFFFFu, to2 = 0xFFFFFFFFu;
		int delayed = 0, delayed2 = 0;

		if (!wide_op(c, pc, &to, &delayed))
		{
			printf("wide: %08x: %04x\n", (unsigned)pc, (unsigned)_vmem_ReadMem16(pc));
			return 0;
		}
		if (to == 0xFFFFFFFFu)
		{
			pc += 2;
			continue;
		}
		if (delayed)
		{
			if (!wide_op(c, pc + 2, &to2, &delayed2) || to2 != 0xFFFFFFFFu)
				return 0;
		}
		if (to == 0 || to == 1)
		{
			c->pc = pc;
			return 1;
		}
		pc = to;
	}
	return 0;
}

static u32 wide_word(const pdc_patch_write_t *t, size_t n, u32 address)
{
	const pdc_patch_write_t *w = find(t, n, address);

	return w ? w->value : 0xDEADBEEFu;
}

static float wide_float(const pdc_patch_write_t *t, size_t n, u32 address)
{
	const u32 v = wide_word(t, n, address);
	float f;

	memcpy(&f, &v, 4);
	return f;
}

/* The table's words into memory */
static void wide_put(const pdc_patch_write_t *t, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++)
		put(t[i].address, t[i].value);
}

/* The models' cull, as written there, over @count vertices; how many it
 * counts, and the vertices it makes at @out */
static u32 wide_cull(u32 count, u32 out)
{
	wide_cpu_t c;
	static const float view[16] =
	{
		/* a projection the game's way: x and y to the screen, z the depth */
		1.0f, 0.1f, 0.0f, 0.0f,
		-0.1f, 1.0f, 0.0f, 0.0f,
		0.0f, 0.0f, 1.0f, 0.0f,
		0.0f, 0.0f, 0.0f, 1.0f
	};

	memset(&c, 0, sizeof(c));
	memcpy(c.xf, view, sizeof(view));
	c.r[4] = out;
	c.r[5] = WIDE_IN;
	c.r[6] = count;
	c.fr[4] = 614.7f;
	CHECK(wide_run(&c, WIDE_CULL));
	return c.r[0];
}

static void wide_check(void)
{
	static const float aspect[4] = { 1.0f, 4.0f / 3.0f, 7.0f / 4.0f, 8.0f / 3.0f };
	const pdc_patch_write_t *t[4], *off, *idle;
	size_t n[4], off_n = 0, idle_n = 0, i, k;
	u32 v, count, own_count;

	CHECK(sc->option_wide && !strcmp(sc->option_wide, "patch_sc_widescreen") && sc->wide && sc->ready && !sc->wide_ready);
	CHECK(!sc->option_gfx && !sc->gfx);
	CHECK(sc->wide(4, &i) == NULL && i == 0);
	for (v = 0; v < 4; v++)
	{
		t[v] = sc->wide(v, &n[v]);
		CHECK(t[v] && n[v] == n[0]);
	}
	if (!t[0])
		return;
	off  = sc->fps_unlock(120, &off_n);
	idle = sc->idle_loops(1, &idle_n);
	for (i = 0; i < n[0]; i++)
	{
		for (v = 1; v < 4; v++)
			CHECK(t[v][i].address == t[0][i].address && t[v][i].bits == 32);
		/* nothing FPS Unlock or the idle loops write, nothing of the
		 * patch's own, and all of it in the game's program */
		CHECK(!find(off, off_n, t[0][i].address) && !find(idle, idle_n, t[0][i].address & ~3u));
		CHECK(!find(idle, idle_n, (t[0][i].address & ~3u) + 2));
		CHECK(t[0][i].address >= 0x8C010000u && t[0][i].address < 0x8C24A000u && !(t[0][i].address & 3));
	}
	/* OFF: the game's own words */
	CHECK(wide_word(t[0], n[0], WIDE_CULL) == 0x8B254615u);
	CHECK(wide_word(t[0], n[0], WIDE_CULL + 0x54u) == 0x8C03AA30u);
	CHECK(wide_word(t[0], n[0], WIDE_FADE) == 0xF48DE004u);
	CHECK(wide_float(t[0], n[0], 0x8C070528u) == -100.0f && wide_float(t[0], n[0], 0x8C07052Cu) == 740.0f);
	CHECK(wide_float(t[0], n[0], 0x8C070854u) == -80.0f && wide_float(t[0], n[0], 0x8C070858u) == 720.0f);
	CHECK(wide_float(t[0], n[0], 0x8C08D97Cu) == -100.0f && wide_float(t[0], n[0], 0x8C08D980u) == 740.0f);
	CHECK(wide_float(t[0], n[0], 0x8C1366D0u) == 0.0f && wide_float(t[0], n[0], 0x8C1366D8u) == 640.0f);
	/* each limit as far from the middle as the game's, that many times */
	for (v = 1; v < 4; v++)
	{
		const float k = aspect[v];

		CHECK(fabs(wide_float(t[v], n[v], WIDE_LIMIT) - 320.0f * k) < 0.01f);
		CHECK(fabs(wide_float(t[v], n[v], 0x8C070528u) - (320.0f - 420.0f * k)) < 0.01f);
		CHECK(fabs(wide_float(t[v], n[v], 0x8C07052Cu) - (320.0f + 420.0f * k)) < 0.01f);
		CHECK(fabs(wide_float(t[v], n[v], 0x8C070854u) - (320.0f - 400.0f * k)) < 0.01f);
		CHECK(fabs(wide_float(t[v], n[v], 0x8C070858u) - (320.0f + 400.0f * k)) < 0.01f);
		CHECK(fabs(wide_float(t[v], n[v], 0x8C08D97Cu) - (320.0f - 420.0f * k)) < 0.01f);
		CHECK(fabs(wide_float(t[v], n[v], 0x8C08D980u) - (320.0f + 420.0f * k)) < 0.01f);
		/* the band from a unit past the picture's left to past its right */
		CHECK(fabs(wide_float(t[v], n[v], 0x8C1366D0u) + (320.0f * k - 320.0f) + 1.0f) < 0.01f);
		CHECK(fabs(wide_float(t[v], n[v], 0x8C1366D8u) - (640.0f * k + 2.0f)) < 0.01f);
		/* and the film's bars and the challenger's band */
		for (i = 0; i < 5; i++)
		{
			static const u32 bands[5] = { 0x8C126970u, 0x8C126984u, 0x8C13C734u, 0x8C13C748u, 0x8C13C75Cu };

			CHECK(wide_float(t[0], n[0], bands[i]) == 0.0f && wide_float(t[0], n[0], bands[i] + 8) == 640.0f);
			CHECK(fabs(wide_float(t[v], n[v], bands[i]) + (320.0f * k - 320.0f) + 1.0f) < 0.01f);
			CHECK(fabs(wide_float(t[v], n[v], bands[i] + 8) - (640.0f * k + 2.0f)) < 0.01f);
		}
	}

	/* The cull, the game's and the table's, over the same vertices: some
	 * behind the view, some on either side of each limit */
	memset(mem, 0, MEM_SIZE);
	/* (the game's word after the table's: the function's infinity) */
	put(0x8C03AA38u, 0x7F800000u);
	for (i = 0; i < 64; i++)
	{
		const float z = i % 9 == 0 ? -1.0f - (float)i : 1.0f + (float)(i % 7);
		const float x = ((float)i - 31.5f) * 0.05f * z;

		putf(WIDE_IN + (u32)i * 16, x);
		putf(WIDE_IN + (u32)i * 16 + 4, (float)(i % 5) - 2.0f);
		putf(WIDE_IN + (u32)i * 16 + 8, z);
		put(WIDE_IN + (u32)i * 16 + 12, 0xFF000000u | (u32)i);
	}
	wide_put(t[0], n[0]);
	own_count = wide_cull(64, WIDE_OUT);
	for (v = 0; v < 4; v++)
	{
		const float lim = v ? 320.0f * aspect[v] : 320.0f;
		u32 want = 0;

		wide_put(t[v], n[v]);
		memset(at(WIDE_OUT2), 0, 64 * 16);
		count = wide_cull(64, WIDE_OUT2);
		/* the same vertices, to the bit */
		CHECK(!memcmp(at(WIDE_OUT), at(WIDE_OUT2), 64 * 16));
		for (i = 0; i < 64; i++)
		{
			const float z = getf(WIDE_IN + (u32)i * 16 + 8);
			const float x = getf(WIDE_IN + (u32)i * 16) + 0.1f * getf(WIDE_IN + (u32)i * 16 + 4);

			if (z > 0.0f && fabs(x * (1.0f / z)) < lim)
				want++;
		}
		CHECK(count == want);
		if (!v)
			CHECK(count == own_count);
		/* a model all of whose vertices are past the game's 320 and
		 * inside the limit: left out OFF, drawn wide */
		if (v)
		{
			const u32 at2 = WIDE_IN + 64 * 16;

			for (k = 0; k < 4; k++)
			{
				putf(at2 + (u32)k * 16, (k & 1 ? -1.0f : 1.0f) * (320.0f + (lim - 320.0f) / 2.0f) * 2.0f);
				putf(at2 + (u32)k * 16 + 4, 0.0f);
				putf(at2 + (u32)k * 16 + 8, 2.0f);
				put(at2 + (u32)k * 16 + 12, 0);
			}
			memmove(at(WIDE_IN), at(at2), 64);
			CHECK(wide_cull(4, WIDE_OUT2) == 4);
			wide_put(t[0], n[0]);
			CHECK(wide_cull(4, WIDE_OUT2) == 0);
			/* (the vertices back) */
			for (i = 0; i < 4; i++)
			{
				const float z = i % 9 == 0 ? -1.0f - (float)i : 1.0f + (float)(i % 7);

				putf(WIDE_IN + (u32)i * 16, ((float)i - 31.5f) * 0.05f * z);
				putf(WIDE_IN + (u32)i * 16 + 4, (float)(i % 5) - 2.0f);
				putf(WIDE_IN + (u32)i * 16 + 8, z);
				put(WIDE_IN + (u32)i * 16 + 12, 0xFF000000u | (u32)i);
			}
		}
	}

	/* The fade's rectangle: the game's 0, 0, 640, 480 at depth 3333, and
	 * the table's as wide as the picture, with the same registers at the
	 * call (r3 the function, fr4 0, fr3 the depth) */
	for (v = 0; v < 4; v++)
	{
		wide_cpu_t c;
		const float s = v ? 320.0f * aspect[v] - 320.0f : 0.0f;

		memset(mem, 0, MEM_SIZE);
		put(0x8C020424u, 0x44200000u);
		put(0x8C020428u, 0x43F00000u);
		put(0x8C02042Cu, 0x45505000u);
		put(0x8C020430u, 0x8C01BEA0u);
		/* (the game's words after the table's, to the call) */
		put(0x8C0203ACu, 0x85B16603u);
		put(0x8C0203B0u, 0x430B6503u);
		put(0x8C0203B4u, 0xDB1F64B1u);
		wide_put(t[v], n[v]);
		memset(&c, 0, sizeof(c));
		c.r[15] = WIDE_STACK;
		c.r[11] = WIDE_STACK + 0x100;
		c.fr[4] = 99.0f;
		CHECK(wide_run(&c, WIDE_FADE));
		CHECK(c.r[3] == 0x8C01BEA0u && c.fr[4] == 0.0f && c.fr[3] == 3333.0f);
		CHECK(fabs(getf(WIDE_STACK) - (v ? -s - 1.0f : 0.0f)) < 0.01f && getf(WIDE_STACK + 4) == 0.0f);
		CHECK(fabs(getf(WIDE_STACK + 8) - (v ? 640.0f + 2.0f * s + 2.0f : 640.0f)) < 0.01f);
		CHECK(getf(WIDE_STACK + 12) == 480.0f && getf(WIDE_STACK + 16) == 3333.0f);
	}

	/* The manager: the shape in force, the words written only once the
	 * game's program is there, the game's again when a state is loaded
	 * with it off, and nothing of them put back before a save */
	memset(mem, 0, MEM_SIZE);
	memcpy(ip_meta.product_number, "T1401N", 6);
	memcpy(ip_meta.product_version, "V1.000", 6);
	pdc_patch_manager_set_wide(PDC_PATCH_WIDE_32_9);
	CHECK(pdc_patch_manager_start(0, 0) == 0 && pdc_patch_manager_wide() == PDC_PATCH_WIDE_32_9);
	/* (the film player the disc runs first: its code where FPS Unlock's
	 * turn goes, the game's own words of which are zeros, and 0 where an
	 * idle loop is; none of it is written, OFF as on) */
	put(0x8C010118u, 0xD827D928u);
	put(0x8C03144Cu, 0x89F72238u);
	pdc_patch_manager_vblank();
	CHECK(get(WIDE_LIMIT) == 0 && get(WIDE_CULL) == 0);
	CHECK(get(0x8C010118u) == 0xD827D928u && get(0x8C03144Cu) == 0x89F72238u);
	CHECK(_vmem_ReadMem16(0x8C2247FCu) == 0);
	{
		static const u32 own[17][2] =
		{
			{ 0x8C03A9A0u, 0x8B114615u }, { 0x8C070460u, 0x64F2DE2Fu }, { 0x8C08D8F0u, 0xF129F029u },
			{ 0x8C0203B0u, 0x430B6503u }, { 0x8C1366DCu, 0x43480000u }, { 0x8C13C744u, 0x44F06277u },
			{ 0x8C031440u, 0xDB31DA30u }, { 0x8C031510u, 0x8C24A494u }, { 0x8C2247F8u, 0x6232D321u },
			{ 0x8C229F8Cu, 0xD212890Bu }, { 0x8C0EE770u, 0x2FB62FA6u }, { 0x8C03C924u, 0x65526755u },
			{ 0x8C03C99Cu, 0xF609F509u }, { 0x8C03C9F0u, 0x4615E71Fu }, { 0x8C03CAA0u, 0x2FB62FA6u },
			{ 0x8C03CC1Cu, 0x2F962F86u }, { 0x8C046D20u, 0x2FB62FC6u }
		};

		/* (each word of the program alone is not enough) */
		for (i = 0; i < 16; i++)
		{
			put(own[i][0], own[i][1]);
			pdc_patch_manager_vblank();
			CHECK(get(WIDE_LIMIT) == 0 && get(0x8C010118u) == 0xD827D928u);
		}
		put(own[16][0], own[16][1]);
	}
	pdc_patch_manager_vblank();
	for (i = 0; i < n[3]; i++)
		CHECK(get(t[3][i].address) == t[3][i].value);
	/* (and the game's own words of FPS Unlock and the idle loops) */
	CHECK(get(0x8C010118u) == 0 && get(0x8C03144Cu) == 0x9447D82Bu);
	CHECK(_vmem_ReadMem16(0x8C2247FCu) == 0x420B);
	pdc_patch_manager_settle();
	CHECK(get(WIDE_LIMIT) == wide_word(t[3], n[3], WIDE_LIMIT));
	/* (at 120 too, and none of its pages is one a hook writes in) */
	CHECK(pdc_patch_manager_start(120, 0) == 120 && pdc_patch_manager_wide() == PDC_PATCH_WIDE_32_9);
	for (i = 0; i < n[3]; i++)
		for (k = 0; k < off_n; k++)
			CHECK((t[3][i].address >> 12) != (off[k].address >> 12) || off[k].address < 0x8C010000u);
	pdc_patch_manager_set_wide(0);
	CHECK(pdc_patch_manager_start(0, 0) == 0 && pdc_patch_manager_wide() == 0);
	CHECK(pdc_patch_manager_loaded());
	for (i = 0; i < n[0]; i++)
		CHECK(get(t[0][i].address) == t[0][i].value);
	memset(&ip_meta, ' ', sizeof(ip_meta));
	/* and the shapes' names */
	CHECK(pdc_patch_manager_wide_value("16:9") == PDC_PATCH_WIDE_16_9
			&& pdc_patch_manager_wide_value("21:9") == PDC_PATCH_WIDE_21_9
			&& pdc_patch_manager_wide_value("32:9") == PDC_PATCH_WIDE_32_9
			&& pdc_patch_manager_wide_value("disabled") == 0 && pdc_patch_manager_wide_value(NULL) == 0);
}

/* ---- the decoder (Code Optimizations) ----
 *
 * The game's decoder, its own instructions run by the small SH4 below,
 * against the title's trap, which does the routine's work at once: the
 * same memory, word for word of all of it, and the same registers, on
 * streams made here (every kind of flag, a copy's longest and farthest,
 * copies from before where the output starts, the packed and unpacked
 * overlapping, bytes of either sign, every rounding of the end) and on
 * random ones. With Code Optimizations off, or memory the trap does not
 * take, the trap runs the instruction it stands for and the routine goes
 * on. And, given the disc (sc_disc.sh), every packed stream of it. */
#define LZ       0x8C0EE76Cu
#define LZ_END   0x8C0EE812u
#define LZ_BACK  0x8C001000u     /* the caller, where the routine returns */
#define LZ_STACK 0x8C7F0000u

/* the routine as the disc has it, 0x8C0EE76C to 0x8C0EE812 */
static const u16 lz_code[83] =
{
	0x2F86, 0x2F96, 0x2FA6, 0x2FB6, 0x2FC6, 0x6853, 0xD908, 0xDA09, 0xDB09, 0xDC0A, 0x6744, 0x677C,
	0x3A70, 0x8D11, 0x2778, 0x8937, 0x3970, 0x89F7, 0x4701, 0x8B1D, 0x6144, 0x2510, 0xAFF8, 0x7501,
	0x0001, 0x0000, 0x00FF, 0x0000, 0x07FF, 0x0000, 0xFFF5, 0xFFFF, 0x6044, 0x6144, 0x6244, 0x6344,
	0x7504, 0x2534, 0x2524, 0x2514, 0x2504, 0x6044, 0x6144, 0x6244, 0x7507, 0x2524, 0x2514, 0x2504,
	0xAFD8, 0x7503, 0x6044, 0x6144, 0x4018, 0x611C, 0x201B, 0x6103, 0x40CD, 0x70FF, 0x71FF, 0xC91F,
	0x21B9, 0x7001, 0x7101, 0x6353, 0x3318, 0x6134, 0x4010, 0x2510, 0x8FFB, 0x7501, 0xAFC8, 0x0009,
	0x3588, 0x7503, 0x4509, 0x4508, 0x6053, 0x6CF6, 0x6BF6, 0x6AF6, 0x69F6, 0x000B, 0x68F6
};

typedef struct { u32 r[16], pr, t, pc; } lz_cpu_t;

static u32 lz_rd32(u32 a) { u32 v; memcpy(&v, at(a), 4); return v; }
static void lz_wr32(u32 a, u32 v) { memcpy(at(a), &v, 4); }

/* One instruction of the routine at c->pc; 0 for one it does not have.
 * *to is where a branch goes after its delay slot, 0 for none. */
static int lz_op(lz_cpu_t *c, u16 op, u32 *to)
{
	u32 *r = c->r;
	const unsigned hi = op >> 12, n = (op >> 8) & 15, m = (op >> 4) & 15, lo = op & 15;
	const u32 pc = c->pc;
	const int d8 = (int)(signed char)(op & 0xFF);
	int d12 = op & 0xFFF;

	if (d12 & 0x800)
		d12 -= 0x1000;
	*to = 0;
	if (hi == 0x2 && lo == 6) { r[n] -= 4; lz_wr32(r[n], r[m]); }
	else if (hi == 0x6 && lo == 3) r[n] = r[m];
	else if (hi == 0xD) r[n] = lz_rd32(((pc + 4) & ~3u) + (op & 0xFFu) * 4);
	else if (hi == 0x6 && lo == 4) { const u32 v = (u32)(int)(signed char)*at(r[m]); if (n != m) r[m]++; r[n] = v; }
	else if (hi == 0x6 && lo == 0xC) r[n] = r[m] & 0xFFu;
	else if (hi == 0x6 && lo == 6) { const u32 v = lz_rd32(r[m]); if (n != m) r[m] += 4; r[n] = v; }
	else if (hi == 0x3 && lo == 0) c->t = r[n] == r[m];
	else if (hi == 0x3 && lo == 8) r[n] -= r[m];
	else if (hi == 0x2 && lo == 8) c->t = (r[n] & r[m]) == 0;
	else if (hi == 0x2 && lo == 0) *at(r[n]) = (u8)r[m];
	else if (hi == 0x2 && lo == 4) { r[n]--; *at(r[n]) = (u8)r[m]; }
	else if (hi == 0x2 && lo == 0xB) r[n] |= r[m];
	else if (hi == 0x2 && lo == 9) r[n] &= r[m];
	else if (hi == 0x7) r[n] += (u32)d8;
	else if ((op & 0xF0FFu) == 0x4001u) { c->t = r[n] & 1; r[n] >>= 1; }
	else if ((op & 0xF0FFu) == 0x4018u) r[n] <<= 8;
	else if ((op & 0xF0FFu) == 0x4009u) r[n] >>= 2;
	else if ((op & 0xF0FFu) == 0x4008u) r[n] <<= 2;
	else if ((op & 0xF0FFu) == 0x4010u) c->t = --r[n] == 0;
	else if (hi == 0x4 && lo == 0xD)
		r[n] = (int)r[m] >= 0 ? r[n] << (r[m] & 31)
			: (r[m] & 31) == 0 ? 0 : r[n] >> ((~r[m] & 31) + 1);
	else if ((op & 0xFF00u) == 0xC900u) r[0] &= op & 0xFFu;
	else if ((op & 0xFF00u) == 0x8900u) { if (c->t) c->pc = pc + 4 + (u32)(d8 * 2) - 2; }
	else if ((op & 0xFF00u) == 0x8B00u) { if (!c->t) c->pc = pc + 4 + (u32)(d8 * 2) - 2; }
	else if ((op & 0xFF00u) == 0x8D00u) { if (c->t) *to = pc + 4 + (u32)(d8 * 2); }
	else if ((op & 0xFF00u) == 0x8F00u) { if (!c->t) *to = pc + 4 + (u32)(d8 * 2); }
	else if (hi == 0xA) *to = pc + 4 + (u32)(d12 * 2);
	else if (op == 0x000B) *to = c->pr;
	else if (op == 0x0009) ;
	else return 0;
	return 1;
}

/* The routine from c->pc until it returns: the instructions it ran, 0
 * for one it does not know or no return */
static unsigned long lz_sh4(lz_cpu_t *c)
{
	unsigned long count = 0;
	u32 to = 0, slot_to;

	while (count < 400000000ul)
	{
		const u16 op = _vmem_ReadMem16(c->pc);

		if (!lz_op(c, op, &to))
			return 0;
		count++;
		if (to)
		{
			/* the delay slot, then the branch */
			c->pc += 2;
			if (!lz_op(c, _vmem_ReadMem16(c->pc), &slot_to) || slot_to)
				return 0;
			count++;
			c->pc = to;
			if (to == LZ_BACK)
				return count;
		}
		else
			c->pc += 2;
	}
	return 0;
}

static void lz_routine(void)
{
	size_t i;

	for (i = 0; i < sizeof(lz_code) / sizeof(lz_code[0]); i++)
		_vmem_WriteMem16(LZ + (u32)i * 2, lz_code[i]);
}

/* The SH4's registers as a call of the routine has them */
static void lz_regs(lz_cpu_t *c, Sh4Context *x, u32 src, u32 dst, u32 seed)
{
	u32 i;

	memset(c, 0, sizeof(*c));
	memset(x, 0, sizeof(*x));
	for (i = 0; i < 16; i++)
		c->r[i] = 0x51000000u + seed * 16 + i;
	c->r[4]  = src;
	c->r[5]  = dst;
	c->r[15] = LZ_STACK;
	c->pr    = LZ_BACK;
	c->pc    = LZ;
	c->t     = seed & 1;
	memcpy(x->r, c->r, sizeof(c->r));
	x->pr   = c->pr;
	x->sr.T = c->t;
}

static u8 *lz_after;          /* the memory the SH4 left */
static unsigned long lz_count; /* the instructions it ran, of every stream so far */
static unsigned long lz_bytes; /* and the bytes they wrote */

/* The trap and the routine from the same memory and registers: the same
 * memory after, all of it, and the same registers. full: compare every
 * byte of memory (otherwise [lo, hi) and the stack). Returns the bytes
 * written, rounded, or -1. */
static long lz_same(u32 src, u32 dst, u32 seed, int full, u32 lo, u32 hi)
{
	lz_cpu_t c;
	Sh4Context x;
	unsigned long count;
	u32 i;
	int ok = 1;

	const u32 s0 = (LZ_STACK - 32) - 0x8C000000u, l0 = lo - 0x8C000000u;

	lz_routine();
	if (full)
		memcpy(kept_mem, mem, MEM_SIZE);
	else
	{
		memcpy(&kept_mem[s0], &mem[s0], 40);
		memcpy(&kept_mem[l0], &mem[l0], hi - lo);
	}
	lz_regs(&c, &x, src, dst, seed);
	CHECK(sc->trap(0, LZ, &x) == 1);
	if (full)
	{
		memcpy(lz_after, mem, MEM_SIZE);
		memcpy(mem, kept_mem, MEM_SIZE);
	}
	else
	{
		memcpy(&lz_after[s0], &mem[s0], 40);
		memcpy(&lz_after[l0], &mem[l0], hi - lo);
		memcpy(&mem[s0], &kept_mem[s0], 40);
		memcpy(&mem[l0], &kept_mem[l0], hi - lo);
	}
	count = lz_sh4(&c);
	if (!count)
	{
		printf("FAIL: the routine did not return (stream at %08X)\n", src);
		fails++;
		return -1;
	}
	lz_count += count;
	lz_bytes += c.r[0];
	for (i = 0; i < 16; i++)
		if (c.r[i] != x.r[i])
		{
			printf("FAIL: r%u %08X, the routine's %08X (stream at %08X)\n", i, x.r[i], c.r[i], src);
			ok = 0;
		}
	if (x.pc != LZ_BACK || x.pr != c.pr || x.sr.T != c.t)
	{
		printf("FAIL: pc %08X pr %08X T %u, the routine's %08X %08X %u (stream at %08X)\n",
				x.pc, x.pr, x.sr.T, LZ_BACK, c.pr, c.t, src);
		ok = 0;
	}
	if (full)
	{
		if (memcmp(lz_after, mem, MEM_SIZE) != 0)
		{
			for (i = 0; i < MEM_SIZE && lz_after[i] == mem[i]; i++)
				;
			printf("FAIL: memory differs at %08X: %02X, the routine's %02X (stream at %08X)\n",
					0x8C000000u + i, lz_after[i], mem[i], src);
			ok = 0;
		}
	}
	else
	{
		if (memcmp(&lz_after[s0], &mem[s0], 40) != 0 || memcmp(&lz_after[l0], &mem[l0], hi - lo) != 0)
		{
			printf("FAIL: memory differs (stream at %08X)\n", src);
			ok = 0;
		}
	}
	if (!ok)
		fails++;
	return ok ? (long)c.r[0] : -1;
}

/* a stream's bytes, from a list of its pieces: 'L' n bytes as they are, 'C'
 * a copy of n back o, 'F' seven as they are (a flag of 0xFF), 'E' an
 * empty flag (1) */
static u8 lz_stream[1 << 16];
static size_t lz_make(const char *kinds, const u32 *arg, size_t pieces, u32 seed)
{
	size_t len = 0, flag_at = 0, i;
	unsigned bits = 8;
	u32 rnd = seed * 2654435761u + 1;

	for (i = 0; i < pieces; i++)
	{
		if (kinds[i] == 'F' || kinds[i] == 'E')
		{
			if (bits < 8)
				lz_stream[flag_at] |= (u8)(1u << bits);    /* the last flag's end */
			bits = 8;
			lz_stream[len++] = kinds[i] == 'F' ? 0xFF : 0x01;
			if (kinds[i] == 'F')
			{
				unsigned k;

				for (k = 0; k < 7; k++)
				{
					rnd = rnd * 1103515245u + 12345u;
					lz_stream[len++] = (u8)(rnd >> 16);
				}
			}
			continue;
		}
		if (bits == 7 || bits == 8)
		{
			if (bits == 7)
				lz_stream[flag_at] |= 0x80;
			flag_at = len;
			lz_stream[len++] = 0;
			bits = 0;
		}
		if (kinds[i] == 'L')
		{
			lz_stream[flag_at] |= (u8)(1u << bits);
			rnd = rnd * 1103515245u + 12345u;
			lz_stream[len++] = (u8)(arg[i] < 256 ? arg[i] : rnd >> 16);
		}
		else
		{
			/* arg: length 1 to 32 in the upper half, back 1 to 2048 in the lower */
			const u32 w = ((arg[i] >> 16) & 31) << 11 | (arg[i] & 0x7FF);

			lz_stream[len++] = (u8)(w >> 8);
			lz_stream[len++] = (u8)w;
		}
		bits++;
	}
	if (bits < 8)
		lz_stream[flag_at] |= (u8)(1u << bits);
	lz_stream[len++] = 0;
	return len;
}

static void lz_place(u32 at_, const u8 *bytes, size_t len)
{
	memcpy(at(at_), bytes, len);
}

/* memory with something in it everywhere: copies from before the output
 * read it */
static void lz_fill(u32 seed)
{
	u32 i, v = seed | 1;

	for (i = 0; i < MEM_SIZE; i += 4)
	{
		v = v * 1664525u + 1013904223u;
		memcpy(&mem[i], &v, 4);
	}
}

static void lz_tests(void)
{
	static const char k_lit[] = "LLLLLLLLLLL";
	static const u32 a_lit[] = { 0x00, 0x7F, 0x80, 0xFF, 0x41, 0x100, 0x100, 0x100, 0x100, 0x100, 0x100 };
	/* every rounding of the end: 0 to 4 bytes */
	static const char k_copy[] = "LLLCCCCCLC";
	/* (lengths and backs: 32 (0), 2048 (0), 1 (a run), past the start) */
	static const u32 a_copy[] = { 0x10, 0x91, 0x100, 0x00030003u, 0x00000001u, 0x00100000u,
			0x00010002u, 0x001F07FFu, 0x100, 0x00020800u };
	static const char k_mix[] = "FLCEFLLLLLLLLCFFECL";
	static const u32 a_mix[] = { 0, 0x100, 0x00050002u, 0, 0, 0x100, 0x100, 0x100, 0x100, 0x100,
			0x100, 0x100, 0x100, 0x00200009u, 0, 0, 0, 0x00000001u, 0x100 };
	static const char k_ovl[] = "FLLLLLEFFLLLLLLLLLFL";
	static const u32 a_ovl[] = { 0, 0x100, 0x100, 0x100, 0x100, 0x100, 0, 0, 0, 0x100, 0x100,
			0x100, 0x100, 0x100, 0x100, 0x100, 0x100, 0x100, 0, 0x100 };
	char kinds[512];
	u32 args[512];
	size_t len, n, i;
	unsigned s;
	long out;

	memcpy(ip_meta.product_number, "T1401N", 6);
	memcpy(ip_meta.product_version, "V1.000", 6);
	pdc_patch_manager_start(0, 1);
	CHECK(pdc_patch_manager_code());

	/* the table: the trap on, the routine's first instruction off */
	{
		const pdc_patch_write_t *on, *off, *fps, *idle;
		size_t on_n = 0, off_n = 0, fps_n = 0, idle_n = 0;

		on  = sc->code(1, &on_n);
		off = sc->code(0, &off_n);
		CHECK(on && off && on_n == off_n && on_n >= 1);
		CHECK(on[0].address == LZ && on[0].bits == 16 && on[0].value == PDC_PATCH_TRAP);
		CHECK(off[0].address == LZ && off[0].bits == 16 && off[0].value == lz_code[0]);
		fps  = sc->fps_unlock(120, &fps_n);
		idle = sc->idle_loops(1, &idle_n);
		CHECK(!find(fps, fps_n, LZ & ~3u) && !find(idle, idle_n, LZ));
	}

	/* empty, then literals of either sign (r1 of the last) */
	lz_fill(1);
	lz_stream[0] = 0;
	lz_place(0x8C200000u, lz_stream, 1);
	CHECK(lz_same(0x8C200000u, 0x8C400000u, 1, 1, 0, 0) == 0);
	for (n = 1; n <= sizeof(a_lit) / sizeof(a_lit[0]); n++)
	{
		lz_fill((u32)n);
		len = lz_make(k_lit, a_lit, n, (u32)n);
		lz_place(0x8C200000u, lz_stream, len);
		CHECK(lz_same(0x8C200000u, 0x8C400001u, (u32)n, 1, 0, 0) == (long)((n + 3) & ~3u));
	}
	/* copies: the longest, the farthest, a run of one byte, from before the start */
	for (n = 1; n <= sizeof(a_copy) / sizeof(a_copy[0]); n++)
	{
		lz_fill(100 + (u32)n);
		len = lz_make(k_copy, a_copy, n, (u32)n);
		lz_place(0x8C200000u, lz_stream, len);
		CHECK(lz_same(0x8C200000u, 0x8C400003u, (u32)n, 1, 0, 0) >= 0);
	}
	/* seven as they are, empty flags, and all of it in P2 */
	lz_fill(7);
	len = lz_make(k_mix, a_mix, sizeof(a_mix) / sizeof(a_mix[0]), 7);
	lz_place(0x8C200000u, lz_stream, len);
	CHECK(lz_same(0x8C200000u, 0x8C400002u, 7, 1, 0, 0) >= 0);
	CHECK(lz_same(0xAC200000u, 0xAC400002u, 8, 1, 0, 0) >= 0);
	/* the packed and the unpacked overlapping, the unpacked just behind:
	 * a 0xFF's seven read four and three, each written before the next
	 * are read. (A stream that writes ahead of what it has read runs
	 * into its own output, in the routine as in the trap.) */
	for (n = 1; n <= 12; n++)
	{
		lz_fill(200 + (u32)n);
		len = lz_make(k_ovl, a_ovl, sizeof(a_ovl) / sizeof(a_ovl[0]), 9 + (u32)n);
		lz_place(0x8C200000u, lz_stream, len);
		CHECK(lz_same(0x8C200000u, 0x8C200000u - (u32)n, (u32)n, 1, 0, 0) >= 0);
	}
	/* random streams */
	lz_fill(1000);
	for (s = 0; s < 300; s++)
	{
		u32 rnd = s * 747796405u + 2891336453u;

		n = 20 + s % 400;
		for (i = 0; i < n; i++)
		{
			rnd = rnd * 1103515245u + 12345u;
			kinds[i] = (rnd >> 16) % 16 == 0 ? 'F' : (rnd >> 16) % 23 == 0 ? 'E'
				: (rnd >> 16) % 3 == 0 ? 'C' : 'L';
			rnd = rnd * 1103515245u + 12345u;
			args[i] = kinds[i] == 'C' ? ((rnd >> 8) & 0x1F0000u) | ((rnd >> 4) & 0x7FFu) : 0x100;
		}
		if (s < 20)
			lz_fill(1000 + s);
		len = lz_make(kinds, args, n, s);
		lz_place(0x8C300000u + s * 3, lz_stream, len);
		out = lz_same(0x8C300000u + s * 3, 0x8C500000u + s * 5, s, s < 20, 0x8C2F0000u, 0x8C600000u);
		CHECK(out >= 0);
	}
	/* bytes that are not a stream made here: what follows them decides */
	lz_fill(5000);
	for (s = 0; s < 100; s++)
		CHECK(lz_same(0x8C300000u + s * 7, 0x8C500000u + s, s, 0, 0x8C2F0000u, 0x8C700000u) >= 0);

	/* off: the trap is the routine's first instruction, and the routine goes on */
	{
		lz_cpu_t c, d;
		Sh4Context x;

		pdc_patch_manager_start(0, 0);
		CHECK(!pdc_patch_manager_code());
		lz_fill(9);
		len = lz_make(k_mix, a_mix, sizeof(a_mix) / sizeof(a_mix[0]), 9);
		lz_place(0x8C200000u, lz_stream, len);
		memcpy(kept_mem, mem, MEM_SIZE);
		lz_routine();
		lz_regs(&d, &x, 0x8C200000u, 0x8C400000u, 9);
		CHECK(lz_sh4(&d) != 0);
		memcpy(lz_after, mem, MEM_SIZE);
		memcpy(mem, kept_mem, MEM_SIZE);
		lz_routine();
		_vmem_WriteMem16(LZ, PDC_PATCH_TRAP);
		lz_regs(&c, &x, 0x8C200000u, 0x8C400000u, 9);
		CHECK(sc->trap(0, LZ, &x) == 1 && x.pc == LZ + 2 && x.r[15] == LZ_STACK - 4);
		memcpy(c.r, x.r, sizeof(c.r));
		c.pc = x.pc;
		CHECK(lz_sh4(&c) != 0);
		_vmem_WriteMem16(LZ, lz_code[0]);
		CHECK(memcmp(c.r, d.r, sizeof(c.r)) == 0 && c.t == d.t);
		CHECK(memcmp(lz_after, mem, MEM_SIZE) == 0);
		/* on, with memory the trap does not take (P0, video memory): the same */
		pdc_patch_manager_start(0, 1);
		lz_regs(&c, &x, 0x0C200000u, 0x8C400000u, 9);
		CHECK(sc->trap(0, LZ, &x) == 1 && x.pc == LZ + 2);
		lz_regs(&c, &x, 0x8C200000u, 0xA5000000u, 9);
		CHECK(sc->trap(0, LZ, &x) == 1 && x.pc == LZ + 2);
		/* and another pc is not the title's */
		CHECK(sc->trap(0, LZ + 2, &x) == 0);
	}
	memset(&ip_meta, ' ', sizeof(ip_meta));
	pdc_patch_manager_start(0, 0);
	printf("sc_test: decoder: %lu bytes, the routine %.2f instructions a byte\n",
			lz_bytes, lz_bytes ? (double)lz_count / (double)lz_bytes : 0.0);
}

/* ---- every packed stream of the disc (sc_disc.sh) ----
 *
 * sc_test lz TRACK MANIFEST: TRACK the disc's high-density track (2352
 * bytes a sector from LBA 45000), MANIFEST what tools/patch/sc_lz_blobs.py
 * found in its files: "R lba offset" the routine in the boot file, "F lba
 * size name" a file, "C offset length exact" a place in it that may be a
 * stream. A place is a stream where the routine, run there, ends its
 * input at the place's end (exact: as the archive's table has the
 * pieces, but for up to 3 bytes, or zeros or the archive's filler
 * after it) or wherever (exact 0: one the
 * program names itself). Each stream: the trap and the routine, the
 * same memory where either wrote and the same registers. */
#define LZ_SRC 0x8C100000u
#define LZ_DST 0x8C600000u
#define LZ_MAX (4u * 1024u * 1024u)
#define LZ_FILE_MAX (96u * 1024u * 1024u)

static FILE *lz_track;
static u8 *lz_file;
static u32 lz_file_size;

static int lz_read(u32 lba, u32 size, u8 *to)
{
	u8 sector[2352];
	u32 done = 0;

	while (done < size)
	{
		const u32 n = size - done < 2048 ? size - done : 2048;

		if (fseek(lz_track, (long)(lba - 45000u) * 2352L, SEEK_SET) != 0
				|| fread(sector, 1, sizeof(sector), lz_track) != sizeof(sector))
			return 0;
		memcpy(to + done, sector + 16, n);
		done += n;
		lba++;
	}
	return 1;
}

static int lz_disc(const char *track, const char *manifest)
{
	FILE *m = fopen(manifest, "r");
	char line[512], name[256];
	u8 *pristine = (u8 *)malloc(MEM_SIZE);
	u32 lba, size, off, len, exact;
	unsigned long streams = 0, places = 0, in_bytes = 0, out_bytes = 0, files = 0, file_streams = 0;
	unsigned long count_before;
	int routine = 0;
	clock_t host = 0;

	lz_track = fopen(track, "rb");
	lz_file = (u8 *)malloc(LZ_FILE_MAX);
	if (!m || !lz_track || !lz_file || !pristine)
	{
		printf("FAIL: sc_test lz: cannot read %s or %s\n", track, manifest);
		return 1;
	}
	memcpy(ip_meta.product_number, "T1401N", 6);
	memcpy(ip_meta.product_version, "V1.000", 6);
	pdc_patch_manager_start(0, 1);
	lz_fill(77);
	lz_routine();
	memcpy(pristine, mem, MEM_SIZE);
	count_before = lz_count;
	name[0] = 0;
	while (fgets(line, sizeof(line), m))
	{
		if (sscanf(line, "R %u %u", &lba, &off) == 2)
		{
			u8 code[sizeof(lz_code)];
			size_t i;

			routine = lz_read(lba, off + (u32)sizeof(code), lz_file);
			memcpy(code, lz_file + off, sizeof(code));
			for (i = 0; routine && i < sizeof(lz_code) / sizeof(lz_code[0]); i++)
				if ((code[i * 2] | code[i * 2 + 1] << 8) != lz_code[i])
					routine = 0;
			CHECK(routine);
		}
		else if (sscanf(line, "F %u %u %255s", &lba, &size, name) == 3)
		{
			if (files)
				printf("%lu streams\n", file_streams);
			file_streams = 0;
			files++;
			lz_file_size = size <= LZ_FILE_MAX && lz_read(lba, size, lz_file) ? size : 0;
			CHECK(lz_file_size == size);
			printf("sc_test lz: %s: ", name);
			fflush(stdout);
		}
		else if (sscanf(line, "C %u %u %u", &off, &len, &exact) == 3 && lz_file_size)
		{
			lz_cpu_t c;
			Sh4Context x;
			u32 used, wrote, i, lo, hi;
			unsigned long count;
			clock_t t0;

			places++;
			if (off > lz_file_size || len > lz_file_size - off || len > LZ_MAX)
				continue;
			memcpy(at(LZ_SRC), lz_file + off, len);
			memset(at(LZ_SRC + len), 0, 65536);
			lz_regs(&c, &x, LZ_SRC, LZ_DST, (u32)places);
			t0 = clock();
			CHECK(sc->trap(0, LZ, &x) == 1);
			t0 = clock() - t0;
			used  = x.r[4] - LZ_SRC;
			wrote = x.r[0];
			lo = LZ_DST - 2048;
			hi = LZ_DST + wrote + 64;
			for (i = used; exact && i < len && used <= len && lz_file[off + i] == 0; i++)
				;
			/* (the archives pad with zeros, or with their filler
			 * "\xCC\xB5\xC2\xCC") */
			if (exact && i < len && len - i >= 4 && !memcmp(&lz_file[off + i], "\xCC\xB5\xC2\xCC", 4))
				i = len;
			if (exact && (used > len || (len - used > 3 && i < len)))
			{
				/* (not a stream: put back what it wrote) */
				if (hi - 0x8C000000u <= (u32)MEM_SIZE && hi > lo)
				{
					memcpy(at(lo), &pristine[lo - 0x8C000000u], hi - lo);
					memcpy(at(LZ_SRC), &pristine[LZ_SRC - 0x8C000000u], len + 65536);
					memcpy(at(LZ_STACK - 32), &pristine[LZ_STACK - 32 - 0x8C000000u], 40);
				}
				else
					memcpy(mem, pristine, MEM_SIZE);
				continue;
			}
			if (hi - 0x8C000000u > (u32)MEM_SIZE || hi <= lo)
			{
				printf("FAIL: %s +%u: a stream longer than the test's memory\n", name, off);
				fails++;
				memcpy(mem, pristine, MEM_SIZE);
				continue;
			}
			memcpy(&lz_after[lo - 0x8C000000u], at(lo), hi - lo);
			memcpy(&lz_after[LZ_STACK - 32 - 0x8C000000u], at(LZ_STACK - 32), 40);
			memcpy(at(lo), &pristine[lo - 0x8C000000u], hi - lo);
			memcpy(at(LZ_STACK - 32), &pristine[LZ_STACK - 32 - 0x8C000000u], 40);
			/* (the input as it was: a stream may write over it) */
			memcpy(at(LZ_SRC), lz_file + off, len);
			host += t0;
			count = lz_sh4(&c);
			lz_count += count;
			if (!count)
			{
				printf("FAIL: %s +%u: the routine did not return\n", name, off);
				fails++;
				continue;
			}
			for (i = 0; i < 16; i++)
				if (c.r[i] != x.r[i])
					break;
			if (i < 16 || c.t != x.sr.T || memcmp(&lz_after[lo - 0x8C000000u], at(lo), hi - lo) != 0
					|| memcmp(&lz_after[LZ_STACK - 32 - 0x8C000000u], at(LZ_STACK - 32), 40) != 0)
			{
				printf("FAIL: %s +%u (%u bytes): the trap's memory or registers are not the routine's\n",
						name, off, len);
				fails++;
			}
			streams++;
			file_streams++;
			in_bytes += used;
			out_bytes += wrote;
			memcpy(at(lo), &pristine[lo - 0x8C000000u], hi - lo);
			memcpy(at(LZ_SRC), &pristine[LZ_SRC - 0x8C000000u], len + 65536);
			memcpy(at(LZ_STACK - 32), &pristine[LZ_STACK - 32 - 0x8C000000u], 40);
		}
	}
	if (files)
		printf("%lu streams\n", file_streams);
	printf("sc_test lz: %lu streams of %lu places in %lu files: %lu bytes packed, %lu unpacked,"
			" the same from the trap as from the routine; the routine %.2f instructions a byte,"
			" the trap %.1f ms for the streams\n",
			streams, places, files, in_bytes, out_bytes,
			out_bytes ? (double)(lz_count - count_before) / (double)out_bytes : 0.0,
			(double)host * 1000.0 / (double)CLOCKS_PER_SEC);
	CHECK(routine && streams > 0);
	fclose(m);
	fclose(lz_track);
	free(lz_file);
	free(pristine);
	return fails != 0;
}

int main(int argc, char **argv)
{
	mem = (u8 *)malloc(MEM_SIZE);
	other_mem = (u8 *)malloc(MEM_SIZE);
	kept_mem = (u8 *)malloc(MEM_SIZE);
	lz_after = (u8 *)malloc(MEM_SIZE);
	if (!mem || !other_mem || !kept_mem || !lz_after)
		return 1;
	memset(&ip_meta, ' ', sizeof(ip_meta));
	/* (the disc's streams alone: sc_disc.sh) */
	if (argc == 4 && !strcmp(argv[1], "lz"))
		return lz_disc(argv[2], argv[3]);

	CHECK(!strcmp(sc->product, "T1401N") && !strcmp(sc->version, "V1.000"));
	CHECK(sc->vblank && sc->call && sc->settle && sc->loaded);
	tables();
	cadence(90);
	cadence(120);
	between(90);
	between(120);
	blank();
	settled(90);
	settled(120);
	save_as_load(90);
	save_as_load(120);
	load(90, 1);
	load(120, 1);
	load(120, 0);
	ahead(90);
	ahead(120);
	cut();
	lists();
	pause_menu(90);
	pause_menu(120);
	fade_sprite(90);
	fade_sprite(120);
	poses(90);
	poses(120);
	sprites(90);
	sprites(120);
	big_direct(90);
	big_direct(120);
	packed_uv(90);
	packed_uv(120);
	view_turn(90);
	view_turn(120);
	volumes(90);
	volumes(120);
	chooser();
	colour();
	spark();
	bounds();
	undo();
	wide_check();
	lz_tests();
	/* at 60 and off the patch's side does nothing */
	fresh();
	sc->call(60, 1);
	sc->vblank(60);
	CHECK(get(FLAG) == 0 && get(ACC) == 0);

	free(mem);
	free(other_mem);
	free(kept_mem);
	free(lz_after);
	if (fails)
	{
		printf("sc_test: %d FAILED\n", fails);
		return 1;
	}
	printf("sc_test: ok\n");
	return 0;
}
