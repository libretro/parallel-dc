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
static int sc_near(float a, float b) { return a - b < 0.0001f && b - a < 0.0001f; }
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

			CHECK(sc_near(getf(OWN), want));
			if (want != now)
				mixed++;
			/* (a page of the heap is found to change within some steps) */
			if (step > 80)
				CHECK(sc_near(getf(HEAP), -want));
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
					CHECK(sc_near(getf(OWN), place(step - 1) + 0.5f * part_of(fps)));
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
						CHECK(got != fixtures[f].now[w] && sc_near(getf(fixtures[f].address + (u32)w * 4), c));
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

			CHECK(sc_near(root, pose_at(step - 1, 0x1C) + (pose_at(step, 0x1C) - pose_at(step - 1, 0x1C)) * t));
			CHECK(sc_near(getf(then + 0x70), pose_at(step - 2, 0x1C) + (pose_at(step - 1, 0x1C) - pose_at(step - 2, 0x1C)) * t));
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
		CHECK(!counted[k] || sc_near(moves[k] / (float)counted[k], 0.01f * 60.0f / (float)fps));
}

/* A fighter's bones as the game keeps them: 106 matrices of 4 by 4 in
 * each copy of a pose, a bone's rows of its turn, then its place, the
 * fourth column 0 0 0 1; a bone the fighter has not, all 0; a place
 * alone, its turn 0. Here a root that turns and walks, hips above it, an
 * arm of four bones that each turn by up to 70 degrees about z over a
 * step, a weapon (its turn scaled by 0.93) that spins 69 degrees a step
 * about x, and a place alone. On a picture between two steps each bone's
 * turn is a turn still, each of the arm's and the weapon's bones as far
 * from the one it hangs from as at the steps, and the arm's joints turned
 * the part of the way the picture is drawn at; after the picture both
 * copies are the steps' again, to the bit. A step on which the root
 * jumps is drawn as the newer step has it. (Word by word, a bone that
 * turned by 70 degrees was 0.82 of its length half way.) */
#define BONES 106u

static float bone_arm(unsigned step, unsigned k) { return 1.2f * (float)sin((double)step * 1.3 + (double)k); }
static float bone_spin(unsigned step) { return 1.2f * (float)step; }
static float bone_root_x(unsigned step) { return (step == 40 ? 3.0f : 0.0f) + 0.02f * (float)step; }

static void bone_mul(const float *l, const float *p, float *o)
{
	unsigned i, k;

	/* rows: o = l p, the place l's through p's turn plus p's */
	for (i = 0; i < 3; i++)
		for (k = 0; k < 3; k++)
			o[i * 4 + k] = l[i * 4] * p[k] + l[i * 4 + 1] * p[4 + k] + l[i * 4 + 2] * p[8 + k];
	for (k = 0; k < 3; k++)
		o[12 + k] = l[12] * p[k] + l[13] * p[4 + k] + l[14] * p[8 + k] + p[12 + k];
	o[3] = o[7] = o[11] = 0;
	o[15] = 1;
}

static void bone_local(float *l, int axis, float a, float scale, float x, float y, float z)
{
	const float c = (float)cos((double)a) * scale, s = (float)sin((double)a) * scale;

	memset(l, 0, 16 * sizeof(float));
	l[0] = l[5] = l[10] = scale;
	if (axis == 1)      /* about y */
	{
		l[0] = c; l[2] = -s; l[8] = s; l[10] = c;
	}
	else if (axis == 2) /* about z */
	{
		l[0] = c; l[1] = s; l[4] = -s; l[5] = c;
	}
	else if (axis == 0) /* about x */
	{
		l[5] = c; l[6] = s; l[9] = -s; l[10] = c;
	}
	l[12] = x; l[13] = y; l[14] = z; l[15] = 1;
}

static void bone_pose(unsigned step, float m[BONES][16])
{
	float l[16];
	unsigned k;

	memset(m, 0, BONES * 16 * sizeof(float));
	bone_local(m[0], 1, 0.05f * (float)step, 1, bone_root_x(step), 0, 0.5f);
	bone_local(l, -1, 0, 1, 0, 0.9f, 0);
	bone_mul(l, m[0], m[1]);
	for (k = 2; k < 6; k++)
	{
		bone_local(l, 2, bone_arm(step, k), 1, k == 2 ? 0.2f : 0.3f, 0, 0);
		bone_mul(l, m[k - 1], m[k]);
	}
	bone_local(l, 0, bone_spin(step), 0.93f, 0.25f, 0, 0);
	bone_mul(l, m[5], m[96]);
	/* (a place alone) */
	m[32][12] = 0.5f + 0.01f * (float)step;
	m[32][14] = -0.25f;
}

static void bone_put(u32 copy, float m[BONES][16])
{
	unsigned j, i;

	for (j = 0; j < BONES; j++)
		for (i = 0; i < 16; i++)
			putf(copy + (j * 16 + i) * 4, m[j][i]);
}

static float bone_row(u32 copy, unsigned j, unsigned r)
{
	const float x = getf(copy + (j * 16 + r * 4) * 4), y = getf(copy + (j * 16 + r * 4 + 1) * 4),
		z = getf(copy + (j * 16 + r * 4 + 2) * 4);

	return (float)sqrt((double)(x * x + y * y + z * z));
}

static float bone_apart(u32 copy, unsigned a, unsigned b)
{
	const float x = getf(copy + (a * 16 + 12) * 4) - getf(copy + (b * 16 + 12) * 4);
	const float y = getf(copy + (a * 16 + 13) * 4) - getf(copy + (b * 16 + 13) * 4);
	const float z = getf(copy + (a * 16 + 14) * 4) - getf(copy + (b * 16 + 14) * 4);

	return (float)sqrt((double)(x * x + y * y + z * z));
}

/* bone k's turn about z against the bone it hangs from (rows: k's times
 * the other's transposed) */
static float bone_joint(u32 copy, unsigned k)
{
	float c = 0, s = 0;
	unsigned i;

	for (i = 0; i < 3; i++)
	{
		c += getf(copy + (k * 16 + i) * 4) * getf(copy + ((k - 1) * 16 + i) * 4);
		s += getf(copy + (k * 16 + i) * 4) * getf(copy + ((k - 1) * 16 + 4 + i) * 4);
	}
	return (float)atan2((double)s, (double)c);
}

/* (each picture between two steps' copies, for the SIMD path and the one
 * a bone at a time to be held to each other) */
extern int pdc_patch_sc_rig_scalar;
#define BONE_PICTURES 256u
static float bone_seen[2][BONE_PICTURES][2][BONES * 16];

static void bones(unsigned fps, int path)
{
	static float m[3][BONES][16];
	unsigned step = 0, n, j, k, r, checked = 0, jumped = 0, pictures = 0;

	pdc_patch_sc_rig_scalar = path;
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
			memcpy(m[2], m[1], sizeof(m[1]));
			memcpy(m[1], m[0], sizeof(m[0]));
			bone_pose(step, m[0]);
			bone_put(now, m[0]);
		}
		sc->call(fps, 2);
		if (step > WARM + 3)
		{
			const float t = part_of(fps);
			u32 copy[2];

			copy[0] = get(0x8C250704u);
			copy[1] = get(0x8C25070Cu);
			if (t < 1.0f && pictures < BONE_PICTURES)
			{
				for (k = 0; k < 2; k++)
					for (j = 0; j < BONES * 16; j++)
						bone_seen[path][pictures][k][j] = getf(copy[k] + j * 4);
				pictures++;
			}
			for (k = 0; k < 2 && t < 1.0f; k++)
			{
				/* (the newest copy between the step before and the step; the
				 * other between the step two before and the step before) */
				const unsigned s = step - k;
				const int jump = bone_root_x(s) - bone_root_x(s - 1) > 1.0f;

				if (jump)
				{
					/* the root jumped: the newer step's */
					CHECK(getf(copy[k] + 12 * 4) == m[k][0][12]);
					jumped++;
					continue;
				}
				for (j = 1; j < 6; j++)
					for (r = 0; r < 3; r++)
						CHECK(sc_near(bone_row(copy[k], j, r), 1.0f));
				for (r = 0; r < 3; r++)
					CHECK(sc_near(bone_row(copy[k], 96, r), 0.93f));
				CHECK(sc_near(bone_apart(copy[k], 3, 2), 0.3f));
				CHECK(sc_near(bone_apart(copy[k], 4, 3), 0.3f));
				CHECK(sc_near(bone_apart(copy[k], 5, 4), 0.3f));
				CHECK(sc_near(bone_apart(copy[k], 96, 5), 0.25f));
				for (j = 3; j < 6; j++)
				{
					const float a = bone_arm(s - 1, j), b = bone_arm(s, j);
					const float want = a + (b - a) * t;
					const float got = bone_joint(copy[k], j);

					CHECK(got - want < 0.003f && want - got < 0.003f);
				}
				/* the place alone, in a line */
				CHECK(sc_near(getf(copy[k] + (32 * 16 + 12) * 4), m[k + 1][32][12] + (m[k][32][12] - m[k + 1][32][12]) * t));
				CHECK(get(copy[k] + (32 * 16 + 15) * 4) == 0);
				/* the bones the fighter has not are nothing still */
				CHECK(get(copy[k] + 50 * 64) == 0 && get(copy[k] + 50 * 64 + 60) == 0);
				checked++;
			}
			sc->call(fps, 3);
			/* the steps' own again, to the bit */
			for (k = 0; k < 2; k++)
			{
				int same = 1;

				for (j = 0; j < BONES * 16; j++)
				{
					float f;
					u32 w;

					f = m[k][j / 16][j % 16];
					memcpy(&w, &f, 4);
					if (get(copy[k] + j * 4) != w)
						same = 0;
				}
				CHECK(same);
			}
			continue;
		}
		sc->call(fps, 3);
	}
	CHECK(checked > (fps == 120 ? 50u : 70u));
	CHECK(jumped == 2);
	pdc_patch_sc_rig_scalar = 0;
	/* the second time, a bone at a time: the same pictures as four at once */
	if (path)
	{
		float most = 0;

		for (n = 0; n < pictures; n++)
			for (k = 0; k < 2; k++)
				for (j = 0; j < BONES * 16; j++)
				{
					const float d = bone_seen[0][n][k][j] - bone_seen[1][n][k][j];

					if (d > most)
						most = d;
					if (-d > most)
						most = -d;
				}
		CHECK(pictures > 50 && most < 0.0001f);
		printf("sc_test: bones at %u: %u pictures, four bones at once and one at a time %g apart at most\n",
				fps, pictures, (double)most);
	}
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

			CHECK(sc_near(getf(last + 4), -7.0f * (float)(step - 1) - 7.0f * t));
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
	else if (hi == 0xF && lo == 6)
		c->fr[n] = getf(c->r[0] + c->r[m]);
	else if (hi == 0xF && lo == 1)
		c->fr[n] -= c->fr[m];
	else if (hi == 0x5)
		c->r[n] = get(c->r[m] + (op & 15u) * 4u);
	else if (hi == 0x6 && lo == 2)
		c->r[n] = get(c->r[m]);
	else if (hi == 0x3 && lo == 2)
		c->t = c->r[n] >= c->r[m];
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
		/* the film's bars, from a unit past the picture's left to past its right */
		for (i = 0; i < 2; i++)
		{
			static const u32 bands[2] = { 0x8C126970u, 0x8C126984u };

			CHECK(wide_float(t[0], n[0], bands[i]) == 0.0f && wide_float(t[0], n[0], bands[i] + 8) == 640.0f);
			CHECK(fabs(wide_float(t[v], n[v], bands[i]) + (320.0f * k - 320.0f) + 1.0f) < 0.01f);
			CHECK(fabs(wide_float(t[v], n[v], bands[i] + 8) - (640.0f * k + 2.0f)) < 0.01f);
		}
	}

	/* The rectangle routine's hook, run with the game's own words around
	 * it: a rectangle as wide as the screen is as wide as the picture, one
	 * narrower is the game's, and the registers after it are the game's */
	for (v = 0; v < 4; v++)
	{
		static const u16 code[] =
		{
			0xE004, 0xF548, 0xF446, 0xE008, 0xF346, 0xE00C, 0xF65C, 0x7620, 0xF630,
			0xF346, /* 0x8C063334: the table's, with this */
			0xF74C, 0xE010, 0xF730, 0x000B, 0x0009
		};
		static const float rect[3][4] = { { 0.0f, 10.0f, 640.0f, 20.0f }, { 0.0f, 10.0f, 639.0f, 20.0f }, { 50.0f, 10.0f, 100.0f, 20.0f } };
		const float left = v ? 320.0f - 320.0f * aspect[v] - 1.0f : 0.0f;
		unsigned j;

		memset(mem, 0, MEM_SIZE);
		for (j = 0; j < sizeof(code) / sizeof(code[0]); j++)
		{
			const u32 a = 0x8C063324u + j * 2u;
			u32 w = get(a & ~3u);

			w = (a & 2u) ? (w & 0xFFFFu) | ((u32)code[j] << 16) : (w & 0xFFFF0000u) | code[j];
			put(a & ~3u, w);
		}
		wide_put(t[v], n[v]);
		for (i = 0; i < 3; i++)
		{
			wide_cpu_t c;
			float want_l = left, want_r = 640.0f - left;

			memset(&c, 0, sizeof(c));
			c.r[4] = 0x8C620000u;
			c.r[6] = 0x8C630000u;
			for (j = 0; j < 4; j++)
				putf(c.r[4] + j * 4u, rect[i][j]);
			CHECK(wide_run(&c, 0x8C063324u));
			if (i == 2 || v == 0)
			{
				want_l = rect[i][0];
				want_r = rect[i][0] + rect[i][2];
			}
			else if (i == 1)
				want_r = 639.0f - left;
			CHECK(fabs(c.fr[5] - want_l) < 0.01f && fabs(c.fr[6] - want_r) < 0.01f);
			CHECK(c.fr[7] == 30.0f && c.fr[3] == 20.0f && c.fr[4] == 10.0f && c.r[0] == 16 && c.r[6] == 0x8C630000u + 32);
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
		static const u32 own[19][2] =
		{
			{ 0x8C03A9A0u, 0x8B114615u }, { 0x8C070460u, 0x64F2DE2Fu }, { 0x8C08D8F0u, 0xF129F029u },
			{ 0x8C0203B0u, 0x430B6503u }, { 0x8C1366DCu, 0x43480000u }, { 0x8C13C744u, 0x44F06277u },
			{ 0x8C031440u, 0xDB31DA30u }, { 0x8C031510u, 0x8C24A494u }, { 0x8C2247F8u, 0x6232D321u },
			{ 0x8C229F8Cu, 0xD212890Bu }, { 0x8C0EE770u, 0x2FB62FA6u }, { 0x8C03C924u, 0x65526755u },
			{ 0x8C03C99Cu, 0xF609F509u }, { 0x8C03C9F0u, 0x4615E71Fu }, { 0x8C03CAA0u, 0x2FB62FA6u },
			{ 0x8C03CC1Cu, 0x2F962F86u }, { 0x8C046D20u, 0x2FB62FC6u }, { 0x8C0AC9C0u, 0x2FC62FD6u },
			{ 0x8C039EE4u, 0x2FB62FC6u }
		};

		/* (each word of the program alone is not enough) */
		for (i = 0; i < 18; i++)
		{
			put(own[i][0], own[i][1]);
			pdc_patch_manager_vblank();
			CHECK(get(WIDE_LIMIT) == 0 && get(0x8C010118u) == 0xD827D928u);
		}
		put(own[18][0], own[18][1]);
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

/* ---- The models' geometry and the fighters' motion (Code Optimizations) ----
 *
 * The six routines' own instructions (the disc's, below), run by a small
 * SH4 of the test's with the core's arithmetic, against the trap, from
 * the same memory and registers: every byte of memory, every register
 * (the FPU's, FPUL, MACL, T, FPSCR), and the store queues' sends and
 * words the same after. Random bones, lights, colours, projections,
 * strips and motions, with the floats' odd values among them; where the
 * trap leaves a call to the game (a count of 0, memory not taken, the
 * strips not to the store queues) it does the routine's first
 * instruction, and the routine run on from there leaves the same. And
 * a broken result (a register, a byte, T, FPUL, a block sent) is found. */

/* the routines (patch_sc.c's) */
#define SC_SKIN    0x8C03C920u
#define SC_PROJECT 0x8C03C998u
#define SC_LIGHT   0x8C03C9ECu
#define SC_COLOUR  0x8C03CA9Cu
#define SC_STRIPS  0x8C03CC1Au
#define SC_MOTION  0x8C046D1Cu
#define SC_BITS    0x8C046C5Cu

/* the models' routines, their literals with them: 0x8C03C920 to 0x8C03CD18 */
static const u16 geo_code[508] =
{
	0x2F86, 0x6655, 0x6755, 0x6552, 0xD118, 0xD219, 0xD819, 0x4615, 0x8B12, 0x8556, 0x402D, 0x2019,
	0x304C, 0xF059, 0xF159, 0xF259, 0xF359, 0x700C, 0xF1FD, 0x2808, 0x8B00, 0x00C3, 0x4610, 0xF02B,
	0xF01B, 0xF00B, 0x8FF1, 0x7010, 0x4715, 0x8B13, 0xF059, 0xF159, 0xF259, 0x6052, 0xF359, 0x402D,
	0x2019, 0xF1FD, 0x304C, 0xF409, 0xF509, 0xF609, 0xF040, 0xF150, 0xF260, 0x4710, 0xF02B, 0xF01B,
	0x8FEC, 0xF00B, 0x68F6, 0x000B, 0x6053, 0x0000, 0xFFF0, 0x0000, 0x0004, 0x0000, 0x001F, 0x0000,
	0xD008, 0xF409, 0xF509, 0xF609, 0xF78D, 0xF049, 0xF149, 0xF249, 0xF39D, 0xF275, 0xF323, 0x8907,
	0xF062, 0xF162, 0xF46B, 0xF41B, 0xA00A, 0xF40B, 0xC9E0, 0x8C03, 0xF83C, 0xF032, 0xF182, 0xF040,
	0xF150, 0xF43B, 0xF41B, 0xF40B, 0x4510, 0x7410, 0x8FE6, 0xF049, 0x000B, 0x0009, 0x0009, 0x0009,
	0x0000, 0x43A0, 0x0000, 0x4370, 0x0000, 0x7F80, 0xD117, 0xD218, 0xE71F, 0x4615, 0x8B50, 0x5353,
	0x432D, 0x2319, 0x334C, 0xF88D, 0xF99D, 0xF059, 0xF159, 0xF259, 0x6051, 0xF359, 0xF21D, 0x4011,
	0x8B26, 0xF1FD, 0x2738, 0x8B00, 0x03C3, 0x7310, 0xF805, 0x8F01, 0xF815, 0xF08D, 0x8F01, 0xF825,
	0xF18D, 0x8F01, 0xF835, 0xF28D, 0x8F01, 0x005A, 0xF38D, 0xF33B, 0xF32B, 0xF31B, 0xF30B, 0x4610,
	0x2300, 0x8FDE, 0x7310, 0x000B, 0x6053, 0x0000, 0xFFF0, 0x0000, 0x0004, 0x0000, 0xF059, 0xF159,
	0xF259, 0x6051, 0xF359, 0xF21D, 0x402D, 0x2019, 0x304C, 0xF1FD, 0xF409, 0xF509, 0xF609, 0xF709,
	0xF805, 0x8D01, 0xF815, 0xF400, 0x8D01, 0xF825, 0xF510, 0x8D01, 0xF835, 0xF620, 0x8D01, 0x035A,
	0xF730, 0x4610, 0xF07B, 0xF06B, 0xF05B, 0xF04B, 0x8FDE, 0x2030, 0x000B, 0x6053, 0x2F86, 0x2F96,
	0x2FA6, 0x2FB6, 0x2FC6, 0x2FD6, 0x2FE6, 0xFBFD, 0xF069, 0xF169, 0xF269, 0x7604, 0xF469, 0xF569,
	0xF669, 0x7604, 0xF869, 0xF969, 0xFA69, 0x7604, 0xFC69, 0xFD69, 0xFE69, 0x7604, 0xF38D, 0xF78D,
	0xFB8D, 0xFF8D, 0xFBFD, 0xD32F, 0x5060, 0x5C61, 0x5D62, 0x5E63, 0x6B33, 0x2309, 0x4018, 0x2B09,
	0xD62B, 0xF049, 0xF149, 0xF249, 0xF349, 0x74F0, 0xD829, 0xF1FD, 0x6740, 0xD928, 0x677C, 0xDA27,
	0xF03D, 0x005A, 0xF13D, 0x015A, 0xF23D, 0x025A, 0x30CC, 0x3607, 0x890B, 0x6803, 0x3868, 0x288E,
	0x081A, 0x4819, 0x287E, 0x081A, 0x4819, 0x3687, 0x8D01, 0x6063, 0x6863, 0x31DC, 0x3617, 0x890B,
	0x6913, 0x3968, 0x299E, 0x091A, 0x4919, 0x297E, 0x091A, 0x4919, 0x3697, 0x8D01, 0x6163, 0x6963,
	0x32EC, 0x3627, 0x890B, 0x6A23, 0x3A68, 0x2AAE, 0x0A1A, 0x4A19, 0x2A7E, 0x0A1A, 0x4A19, 0x36A7,
	0x8D01, 0x6263, 0x6A63, 0x4028, 0x4118, 0x220B, 0x221B, 0x223B, 0x1420, 0x4828, 0x4918, 0x2A8B,
	0x2A9B, 0x2ABB, 0x14A1, 0x4510, 0x8FB3, 0x7410, 0x6EF6, 0x6DF6, 0x6CF6, 0x6BF6, 0x6AF6, 0x69F6,
	0x000B, 0x68F6, 0x0000, 0xFF00, 0x00FF, 0x0000, 0x0000, 0x0000, 0x0583, 0xD10F, 0xD20F, 0xE71F,
	0x4615, 0x8B34, 0x5353, 0x432D, 0x2319, 0x334C, 0xF88D, 0xF99D, 0xF059, 0xF159, 0xF259, 0x6051,
	0xF359, 0x4011, 0x8B10, 0xF1FD, 0x2378, 0x8B00, 0x03C3, 0x730C, 0xF32B, 0xF31B, 0xF30B, 0x4610,
	0x8FEE, 0x7310, 0x000B, 0x6053, 0xFFF0, 0x0000, 0x0004, 0x0000, 0x75F0, 0xF059, 0xF159, 0xF259,
	0x6351, 0xF359, 0xF1FD, 0x432D, 0x2319, 0x334C, 0xF439, 0xF539, 0xF639, 0xF400, 0xF510, 0xF620,
	0xF36B, 0xF35B, 0xF34B, 0x4610, 0x005A, 0x8FEA, 0x2300, 0x000B, 0x6053, 0x63F2, 0x2F86, 0x2F96,
	0x2FA6, 0x2FB6, 0x2FC6, 0x2FD6, 0x2FE6, 0xD00D, 0xF809, 0xF909, 0x6B53, 0x6552, 0x77F8, 0x5A61,
	0x5660, 0x990F, 0xEE04, 0xE020, 0xF48A, 0xF487, 0x6254, 0x6854, 0x6154, 0x6054, 0xE201, 0x421D,
	0x2238, 0x8B07, 0x4000, 0x4008, 0xA048, 0x350C, 0x3FFF, 0x0000, 0xCD10, 0x8C03, 0x4815, 0x891A,
	0x6055, 0x6155, 0x6256, 0x4111, 0x2099, 0x2199, 0x40ED, 0x41ED, 0x306C, 0x31AC, 0x5C00, 0x5D01,
	0x5002, 0x14C1, 0x14D2, 0x1403, 0x5C10, 0x5D11, 0x1424, 0x14C6, 0x14D7, 0x4228, 0x8F2A, 0x1425,
	0x0483, 0xAFE5, 0x7420, 0x4800, 0x4808, 0x387C, 0xF289, 0xF389, 0x6055, 0x6155, 0x6252, 0xF059,
	0x4228, 0x4111, 0x425A, 0x2099, 0x2199, 0x40ED, 0x41ED, 0x306C, 0x31AC, 0x5C00, 0x5D01, 0x5002,
	0x14C1, 0x14D2, 0x1403, 0x5C10, 0x5D11, 0x14C6, 0x14D7, 0xF10D, 0xF020, 0xF130, 0xE010, 0xF407,
	0xE014, 0x8F03, 0xF417, 0x0483, 0xAFDE, 0x7420, 0x8453, 0xF49A, 0x4015, 0x0483, 0x8DA3, 0x7420,
	0x7504, 0x2B52, 0x6EF6, 0x6DF6, 0x6CF6, 0x6BF6, 0x6AF6, 0x69F6, 0x68F6, 0x000B, 0x6043, 0x0009,
	0x0000, 0xE000, 0x0000, 0xF000
};
/* the motion's reader of bits and the motion: 0x8C046C5C to 0x8C046E04 */
static const u16 mot_code[212] =
{
	0x2FE6, 0x6053, 0x2FD6, 0x4015, 0x2FC6, 0xEC00, 0x2FB6, 0x67C3, 0x2F96, 0x6EC3, 0x5641, 0xD918,
	0x6660, 0x6D42, 0x8F42, 0xEB08, 0x62B3, 0x32D8, 0x3203, 0x8B2D, 0x039C, 0x626C, 0x61DB, 0x421D,
	0x633C, 0x2329, 0x3D0C, 0x437C, 0x3DB3, 0x2E3B, 0x8F04, 0x370C, 0x5241, 0x6DC3, 0x7201, 0x1421,
	0xA02A, 0x60C3, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009,
	0x0009, 0x0009, 0x5DAC, 0x02F4, 0x5C30, 0x1800, 0x5D3C, 0x0000, 0x91E8, 0x8C11, 0x3050, 0x8C04,
	0x94E9, 0x8C11, 0x0009, 0x0009, 0x0009, 0x0009, 0x63DB, 0x61B3, 0x666C, 0x463D, 0x467C, 0x2E6B,
	0x5641, 0x31D8, 0x6DC3, 0x7601, 0x1461, 0x3018, 0x6660, 0x371C, 0x4015, 0x89BD, 0x24D2, 0xE420,
	0x69F6, 0x3478, 0x4E4C, 0x6BF6, 0x634B, 0x64E3, 0x443C, 0x6CF6, 0x6043, 0x6DF6, 0x000B, 0x6EF6,
	0x2FE6, 0x2FD6, 0x2FC6, 0x2FB6, 0x2FA6, 0x2F96, 0x2F86, 0x4F22, 0x7FF8, 0xF43D, 0x2668, 0x0B5A,
	0x8F03, 0x6D63, 0xD331, 0x6632, 0x6D63, 0x6243, 0x720C, 0x4508, 0x352C, 0x62B3, 0x6452, 0x8541,
	0x6543, 0x750E, 0x6703, 0x8542, 0x697D, 0x637D, 0x4901, 0x4211, 0x600D, 0x6433, 0x8D01, 0x340C,
	0x7207, 0x4221, 0x60B3, 0x4221, 0x4221, 0x4011, 0x0247, 0x021A, 0x352C, 0x8B01, 0xA005, 0xC907,
	0x6007, 0x7001, 0xC907, 0x6007, 0x7001, 0x6493, 0x4415, 0x8F06, 0x6B03, 0x6355, 0x74FF, 0x4415,
	0x2631, 0x8DFA, 0x7602, 0xE300, 0x64F3, 0x2432, 0x1451, 0xA018, 0xEA03, 0x6E93, 0x4E15, 0x8F14,
	0x68D3, 0xE502, 0xBF54, 0x64F3, 0x6C03, 0x2CA9, 0x65C3, 0x7501, 0x2F86, 0x4508, 0x64F3, 0x7802,
	0xBF4A, 0x7404, 0x62F6, 0x7EFF, 0x4E15, 0x6321, 0x330C, 0x2231, 0x89EB, 0x4B15, 0x8DE5, 0x7BFF,
	0x60D3, 0x7F08, 0x4F26, 0x68F6, 0x69F6, 0x6AF6, 0x6BF6, 0x6CF6, 0x6DF6, 0x000B, 0x6EF6, 0x0009,
	0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x6C5C, 0x8C26
};
/* the reader's masks, 0x8C1194E9 */
static const u8 mot_masks[17] = { 0x00, 0x01, 0x03, 0x07, 0x0F, 0x1F, 0x3F, 0x7F, 0xFF, 0x02, 0x01, 0x02, 0x02, 0x06, 0x02, 0x01, 0x01 };

#define GEO_BACK  0x8C7F0000u  /* where a call returns to */
#define GEO_STACK 0x8C7E0000u
#define GEO_SQ    0xE1000000u  /* the store queues the strips go to */
#define GEO_SENT_MAX 8192u
#define GEO_CASES 60u

typedef struct geo_cpu
{
	u32 r[16];
	float fr[16], xf[16];
	u32 fpul, macl, mach, pr, pc, fpscr, old_fpscr;
	int t;
} geo_cpu_t;

/* a side's store queues and what it sent */
typedef struct geo_sq
{
	u8 q[64];
	u32 at[GEO_SENT_MAX];
	u32 block[GEO_SENT_MAX][8];
	u32 n;
} geo_sq_t;
static geo_sq_t geo_sq_a, geo_sq_b, *geo_sq_now;
static unsigned long geo_ran;  /* instructions the SH4 ran */

static u8 *geo_q(void) { return geo_sq_now->q; }
static void geo_send(u32 a)
{
	geo_sq_t *s = geo_sq_now;

	if (s->n < GEO_SENT_MAX)
	{
		s->at[s->n] = a;
		memcpy(s->block[s->n], &s->q[a & 32u], 32);
	}
	s->n++;
}

static float geo_f(u32 v) { float f; memcpy(&f, &v, 4); return f; }
static u32 geo_u(float f) { u32 v; memcpy(&v, &f, 4); return v; }
static float geo_nan(float f)
{
#if HOST_CPU != CPU_ARM && HOST_CPU != CPU_ARM64
	if (f != f)
		f = geo_f(0x7FC00000u);
#endif
	return f;
}
static u32 geo_rd(u32 a, unsigned size)
{
	return size == 1 ? _vmem_ReadMem8(a) : size == 2 ? _vmem_ReadMem16(a) : _vmem_ReadMem32(a);
}
static void geo_wr(u32 a, u32 v, unsigned size)
{
	if ((a >> 26) == 0x38u)
	{
		u32 i;

		for (i = 0; i < size; i++)
			geo_sq_now->q[(a + i) & 63u] = (u8)(v >> (8 * i));
	}
	else if (size == 1)
		_vmem_WriteMem8(a, (u8)v);
	else if (size == 2)
		_vmem_WriteMem16(a, (u16)v);
	else
		_vmem_WriteMem32(a, v);
}
static u32 geo_shift(u32 n, u32 m, int arith)
{
	if (!(m & 0x80000000u))
		return n << (m & 31u);
	if (!(m & 31u))
		return arith ? (u32)((s32)n >> 31) : 0;
	return arith ? (u32)((s32)n >> ((~m & 31u) + 1)) : n >> ((~m & 31u) + 1);
}

/* One instruction, not a branch: 0 for one the test does not know */
static int geo_op(geo_cpu_t *c, u32 pc, u16 op)
{
	const unsigned hi = op >> 12, n = (op >> 8) & 15, m = (op >> 4) & 15, lo = op & 15;
	u32 *r = c->r;
	float *fr = c->fr;

	geo_ran++;
	switch (hi)
	{
	case 0x0:
		if (op == 0x0009) return 1;
		if (lo == 3 && m == 0xC) { geo_wr(r[n], r[0], 4); return 1; }          /* movca.l */
		if (lo == 3 && m == 8)                                                  /* pref */
		{
			if ((r[n] >> 26) == 0x38u)
				geo_send(r[n]);
			return 1;
		}
		if (lo == 7) { c->macl = r[n] * r[m]; return 1; }                     /* mul.l */
		if (lo == 0xA && m == 1) { r[n] = c->macl; return 1; }
		if (lo == 0xA && m == 5) { r[n] = c->fpul; return 1; }
		if (lo == 0xC) { r[n] = (u32)(s32)(s8)geo_rd(r[0] + r[m], 1); return 1; }
		if (lo == 0xE) { r[n] = geo_rd(r[0] + r[m], 4); return 1; }
		return 0;
	case 0x1: geo_wr(r[n] + lo * 4u, r[m], 4); return 1;
	case 0x2:
		switch (lo)
		{
		case 0: geo_wr(r[n], r[m], 1); return 1;
		case 1: geo_wr(r[n], r[m], 2); return 1;
		case 2: geo_wr(r[n], r[m], 4); return 1;
		case 6: geo_wr(r[n] - 4, r[m], 4); r[n] -= 4; return 1;
		case 8: c->t = (r[n] & r[m]) == 0; return 1;
		case 9: r[n] &= r[m]; return 1;
		case 0xB: r[n] |= r[m]; return 1;
		case 0xE: c->macl = (r[n] & 0xFFFFu) * (r[m] & 0xFFFFu); return 1;
		}
		return 0;
	case 0x3:
		switch (lo)
		{
		case 3: c->t = (s32)r[n] >= (s32)r[m]; return 1;
		case 7: c->t = (s32)r[n] > (s32)r[m]; return 1;
		case 8: r[n] -= r[m]; return 1;
		case 0xC: r[n] += r[m]; return 1;
		}
		return 0;
	case 0x4:
		if (lo == 0xC) { r[n] = geo_shift(r[n], r[m], 1); return 1; }
		if (lo == 0xD) { r[n] = geo_shift(r[n], r[m], 0); return 1; }
		switch (op & 0xFF)
		{
		case 0x00: c->t = r[n] >> 31; r[n] <<= 1; return 1;
		case 0x01: c->t = r[n] & 1; r[n] >>= 1; return 1;
		case 0x08: r[n] <<= 2; return 1;
		case 0x10: c->t = --r[n] == 0; return 1;
		case 0x11: c->t = (s32)r[n] >= 0; return 1;
		case 0x15: c->t = (s32)r[n] > 0; return 1;
		case 0x18: r[n] <<= 8; return 1;
		case 0x19: r[n] >>= 8; return 1;
		case 0x21: c->t = r[n] & 1; r[n] = (u32)((s32)r[n] >> 1); return 1;
		case 0x22: geo_wr(r[n] - 4, c->pr, 4); r[n] -= 4; return 1;
		case 0x26: c->pr = geo_rd(r[n], 4); r[n] += 4; return 1;
		case 0x28: r[n] <<= 16; return 1;
		case 0x29: r[n] >>= 16; return 1;
		case 0x5A: c->fpul = r[n]; return 1;
		}
		return 0;
	case 0x5: r[n] = geo_rd(r[m] + lo * 4u, 4); return 1;
	case 0x6:
		switch (lo)
		{
		case 0: r[n] = (u32)(s32)(s8)geo_rd(r[m], 1); return 1;
		case 1: r[n] = (u32)(s32)(s16)geo_rd(r[m], 2); return 1;
		case 2: r[n] = geo_rd(r[m], 4); return 1;
		case 3: r[n] = r[m]; return 1;
		case 4: { const u32 v = (u32)(s32)(s8)geo_rd(r[m], 1); if (n != m) r[m] += 1; r[n] = v; return 1; }
		case 5: { const u32 v = (u32)(s32)(s16)geo_rd(r[m], 2); if (n != m) r[m] += 2; r[n] = v; return 1; }
		case 6: { const u32 v = geo_rd(r[m], 4); if (n != m) r[m] += 4; r[n] = v; return 1; }
		case 7: r[n] = ~r[m]; return 1;
		case 0xB: r[n] = 0u - r[m]; return 1;
		case 0xC: r[n] = r[m] & 0xFFu; return 1;
		case 0xD: r[n] = r[m] & 0xFFFFu; return 1;
		}
		return 0;
	case 0x7: r[n] += (u32)(s32)(s8)(op & 0xFF); return 1;
	case 0x8:
		if (n == 4) { r[0] = (u32)(s32)(s8)geo_rd(r[m] + lo, 1); return 1; }
		if (n == 5) { r[0] = (u32)(s32)(s16)geo_rd(r[m] + lo * 2u, 2); return 1; }
		return 0;
	case 0x9: r[n] = (u32)(s32)(s16)geo_rd(pc + 4 + (op & 0xFFu) * 2, 2); return 1;
	case 0xC:
		if (n == 9) { r[0] &= op & 0xFFu; return 1; }
		if (n == 8) { c->t = (r[0] & op & 0xFFu) == 0; return 1; }
		return 0;
	case 0xD: r[n] = geo_rd(((pc & ~3u) + 4) + (op & 0xFFu) * 4, 4); return 1;
	case 0xE: r[n] = (u32)(s32)(s8)(op & 0xFF); return 1;
	case 0xF:
		if (c->fpscr & 0x00180000u)
			return 0;  /* the test's SH4 knows single moves and precision only */
		switch (lo)
		{
		case 0: fr[n] = geo_nan(fr[n] + fr[m]); return 1;
		case 1: fr[n] = geo_nan(fr[n] - fr[m]); return 1;
		case 2: fr[n] = geo_nan(fr[n] * fr[m]); return 1;
		case 3: fr[n] = geo_nan(fr[n] / fr[m]); return 1;
		case 5: c->t = fr[n] > fr[m]; return 1;
		case 7: geo_wr(r[0] + r[n], geo_u(fr[m]), 4); return 1;
		case 8: fr[n] = geo_f(geo_rd(r[m], 4)); return 1;
		case 9: fr[n] = geo_f(geo_rd(r[m], 4)); r[m] += 4; return 1;
		case 0xA: geo_wr(r[n], geo_u(fr[m]), 4); return 1;
		case 0xB: geo_wr(r[n] - 4, geo_u(fr[m]), 4); r[n] -= 4; return 1;
		case 0xC: fr[n] = fr[m]; return 1;
		case 0xD:
			switch (m)
			{
			case 0: fr[n] = geo_f(c->fpul); return 1;
			case 1: c->fpul = geo_u(fr[n]); return 1;
			case 3:
			{
				const float f = fr[n];

				c->fpul = f != f ? 0x80000000u : f >= 2147483648.0f ? 0x7FFFFFFFu
					: f <= -2147483648.0f ? 0x80000000u : (u32)(s32)f;
				return 1;
			}
			case 8: fr[n] = 0.0f; return 1;
			case 9: fr[n] = 1.0f; return 1;
			case 0xF:
				if (n == 0xB)
				{
					float t[16];

					memcpy(t, c->fr, sizeof(t));
					memcpy(c->fr, c->xf, sizeof(t));
					memcpy(c->xf, t, sizeof(t));
					c->fpscr ^= 0x00200000u;
					c->old_fpscr = c->fpscr;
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
						fr[b + i] = geo_nan((float)s[i]);
					return 1;
				}
			}
		}
		return 0;
	}
	return 0;
}

/* The SH4 from c->pc until it returns to GEO_BACK: whether it got there */
static int geo_sh4(geo_cpu_t *c)
{
	unsigned long n;

	for (n = 0; n < 50000000ul && c->pc != GEO_BACK; n++)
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

			geo_ran++;
			delayed = k == 0xD || k == 0xF;
			to = taken ? pc + 4 + (u32)((s32)(s8)(op & 0xFF) * 2) : pc + (delayed ? 4u : 2u);
		}
		else if (hi == 0xA || hi == 0xB)
		{
			s32 d = op & 0xFFF;

			if (d & 0x800)
				d -= 0x1000;
			geo_ran++;
			to = pc + 4 + (u32)(d * 2);
			if (hi == 0xB)
				c->pr = pc + 4;
		}
		else if (op == 0x000B)
		{
			geo_ran++;
			to = c->pr;
		}
		else
		{
			if (!geo_op(c, pc, op))
			{
				printf("FAIL: the test's SH4 does not know %04X at %08X\n", op, pc);
				fails++;
				return 0;
			}
			c->pc = pc + 2;
			continue;
		}
		if (delayed && !geo_op(c, pc + 2, _vmem_ReadMem16(pc + 2)))
		{
			printf("FAIL: the test's SH4 does not know the slot %04X at %08X\n", _vmem_ReadMem16(pc + 2), pc + 2);
			fails++;
			return 0;
		}
		c->pc = to;
	}
	return c->pc == GEO_BACK;
}

static void geo_to_x(const geo_cpu_t *c, Sh4Context *x)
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

static void geo_from_x(geo_cpu_t *c, const Sh4Context *x)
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
enum { GEO_WHOLE, GEO_BREAK_REG, GEO_BREAK_FR, GEO_BREAK_BYTE, GEO_BREAK_T, GEO_BREAK_FPUL, GEO_BREAK_SENT, GEO_BREAKS };
static unsigned long geo_calls[7], geo_fell[7], geo_instr[7];

/* The routine at pc and the trap, from the same memory and registers (c):
 * 1 the same after, 0 not. took: whether the trap did it at once. */
static int geo_same(const geo_cpu_t *c0, u32 pc, int k, int brk, int *took)
{
	geo_cpu_t a = *c0, b;
	Sh4Context x;
	unsigned long before = geo_ran;
	u32 i;
	int ok = 1;

	memcpy(kept_mem, mem, MEM_SIZE);
	/* the routine */
	geo_sq_a.n = 0;
	memset(geo_sq_a.q, 0x5A, 64);
	geo_sq_now = &geo_sq_a;
	if (!geo_sh4(&a))
	{
		printf("FAIL: %08X did not return\n", pc);
		fails++;
		return 0;
	}
	geo_instr[k] += geo_ran - before;
	memcpy(other_mem, mem, MEM_SIZE);
	memcpy(mem, kept_mem, MEM_SIZE);
	/* the trap, and the routine on from where it leaves it */
	geo_sq_b.n = 0;
	memset(geo_sq_b.q, 0x5A, 64);
	geo_sq_now = &geo_sq_b;
	geo_to_x(c0, &x);
	CHECK(sc->trap(0, pc, &x) == 1);
	*took = x.pc == GEO_BACK;
	geo_from_x(&b, &x);
	if (!*took && !geo_sh4(&b))
	{
		printf("FAIL: %08X did not return after the trap\n", pc);
		fails++;
		memcpy(mem, kept_mem, MEM_SIZE);
		return 0;
	}
	switch (brk)
	{
		case GEO_BREAK_REG:  b.r[(unsigned)k % 8] ^= 1; break;
		case GEO_BREAK_FR:   b.fr[3] = geo_f(geo_u(b.fr[3]) ^ 1); break;
		case GEO_BREAK_BYTE: mem[0x00610000 + (unsigned)k] ^= 1; break;
		case GEO_BREAK_T:    b.t = !b.t; break;
		case GEO_BREAK_FPUL: b.fpul ^= 0x100; break;
		case GEO_BREAK_SENT: if (geo_sq_b.n) geo_sq_b.block[0][3] ^= 1; else geo_sq_b.n++; break;
	}
	if (memcmp(a.r, b.r, sizeof(a.r)) || memcmp(a.fr, b.fr, sizeof(a.fr)) || memcmp(a.xf, b.xf, sizeof(a.xf))
			|| a.fpul != b.fpul || a.macl != b.macl || a.mach != b.mach || a.pr != b.pr || a.t != b.t
			|| a.fpscr != b.fpscr || a.old_fpscr != b.old_fpscr)
		ok = 0;
	if (memcmp(other_mem, mem, MEM_SIZE))
		ok = 0;
	if (memcmp(geo_sq_a.q, geo_sq_b.q, 64) || geo_sq_a.n != geo_sq_b.n)
		ok = 0;
	for (i = 0; ok && i < geo_sq_a.n && i < GEO_SENT_MAX; i++)
		if (geo_sq_a.at[i] != geo_sq_b.at[i] || memcmp(geo_sq_a.block[i], geo_sq_b.block[i], 32))
			ok = 0;
	if (!ok && brk == GEO_WHOLE)
	{
		for (i = 0; i < 16; i++)
			if (a.r[i] != b.r[i])
				printf("  r%u %08X, the trap's %08X\n", i, a.r[i], b.r[i]);
		for (i = 0; i < 16; i++)
			if (geo_u(a.fr[i]) != geo_u(b.fr[i]) || geo_u(a.xf[i]) != geo_u(b.xf[i]))
				printf("  fr%u/xf%u %08X %08X, the trap's %08X %08X\n", i, i, geo_u(a.fr[i]), geo_u(a.xf[i]),
						geo_u(b.fr[i]), geo_u(b.xf[i]));
		printf("  fpul %08X macl %08X T %d, the trap's %08X %08X %d; sent %u, %u\n", a.fpul, a.macl, a.t,
				b.fpul, b.macl, b.t, geo_sq_a.n, geo_sq_b.n);
		for (i = 0; i < MEM_SIZE && other_mem[i] == mem[i]; i++)
			;
		if (i < MEM_SIZE)
			printf("  memory at %08X: %02X, the trap's %02X\n", 0x8C000000u + i, other_mem[i], mem[i]);
	}
	memcpy(mem, kept_mem, MEM_SIZE);
	return ok;
}

static u32 geo_seed;
static u32 geo_rnd(void)
{
	geo_seed = geo_seed * 1664525u + 1013904223u;
	return geo_seed >> 8;
}
/* a float, now and then one of the odd ones */
static float geo_float(float range)
{
	const u32 k = geo_rnd() % 64;

	switch (k)
	{
		case 0: return 0.0f;
		case 1: return geo_f(0x80000000u);
		case 2: return geo_f(0x7F800000u);
		case 3: return geo_f(0xFF800000u);
		case 4: return geo_f(0x7FC00000u | (geo_rnd() & 0xFFu));
		case 5: return geo_f(0x00000001u + (geo_rnd() & 0x7FFFFu));
		case 6: return geo_f(0x7F000000u | (geo_rnd() & 0x7FFFFFu));
	}
	return ((float)(geo_rnd() % 200001u) / 100000.0f - 1.0f) * range;
}
static void geo_putf(u32 a, float f) { put(a, geo_u(f)); }

static void geo_cpu(geo_cpu_t *c, u32 pc)
{
	u32 i;

	memset(c, 0, sizeof(*c));
	for (i = 0; i < 16; i++)
	{
		c->r[i] = geo_rnd() | geo_rnd() << 24;
		c->fr[i] = geo_float(4.0f);
		c->xf[i] = geo_float(2.0f);
	}
	c->r[15] = GEO_STACK;
	c->pr = GEO_BACK;
	c->pc = pc;
	c->fpul = geo_rnd();
	c->macl = geo_rnd();
	c->mach = geo_rnd();
	c->t = (int)(geo_rnd() & 1);
	c->fpscr = 0x00040001u;
	c->old_fpscr = c->fpscr;
}

#define GEO_IN   0x8C600000u
#define GEO_OUT  0x8C640000u
#define GEO_OUT2 0x8C680000u
#define GEO_TAB  0x8C700000u  /* the strips' two tables */

static void geo_case(geo_cpu_t *c, int k)
{
	u32 i, n, n2, idx;

	switch (k)
	{
	case 4: /* the bones' vertices */
		geo_cpu(c, SC_SKIN);
		n = geo_rnd() % 41; n2 = geo_rnd() % 31;
		if (geo_rnd() % 8 == 0) n = 0u - (geo_rnd() % 3);
		_vmem_WriteMem16(GEO_IN, (u16)n);
		_vmem_WriteMem16(GEO_IN + 2, (u16)n2);
		put(GEO_IN + 4, GEO_IN + 0x100);
		for (i = 0; i < 4 * (41 + 31); i++)
			geo_putf(GEO_IN + 0x100 + i * 4, geo_float(100.0f));
		_vmem_WriteMem16(GEO_IN + 0x100 + 12, (u16)(geo_rnd() % 4000));
		for (i = 0; i < 31; i++)
			put(GEO_IN + 0x100 + (n < 41 ? n : 0) * 16 + i * 16 + 12, geo_rnd());
		for (i = 0; i < 4 * 4097; i++)
			geo_putf(GEO_OUT + i * 4, geo_float(50.0f));
		c->r[4] = GEO_OUT + (geo_rnd() % 2) * 4;   /* (a table a word off: the cache's allocate written) */
		c->r[5] = GEO_IN;
		break;
	case 1: /* the projection */
		geo_cpu(c, SC_PROJECT);
		n = 1 + geo_rnd() % 200;
		for (i = 0; i < 4 * 201; i++)
			geo_putf(GEO_OUT + i * 4, geo_float(i % 4 == 2 && geo_rnd() % 4 ? 1000.0f : 500.0f));
		c->r[4] = GEO_OUT;
		c->r[5] = n;
		break;
	case 5: /* the light */
		geo_cpu(c, SC_LIGHT);
		n = geo_rnd() % 60;
		if (geo_rnd() % 8 == 0) n = 0u - (geo_rnd() % 3);
		idx = geo_rnd() % 70;
		for (i = 0; i < 64; i++)
		{
			geo_putf(GEO_IN + i * 16, geo_float(1.5f));
			geo_putf(GEO_IN + i * 16 + 4, geo_float(1.5f));
			geo_putf(GEO_IN + i * 16 + 8, geo_float(1.5f));
			put(GEO_IN + i * 16 + 12, (geo_rnd() & 0xFFFF0000u) | (geo_rnd() % 4096u) | (i >= idx ? 0x8000u : 0));
		}
		for (i = 0; i < 4 * 4096; i++)
			geo_putf(GEO_OUT2 + i * 4, geo_float(3.0f));
		c->r[4] = GEO_OUT2;
		c->r[5] = GEO_IN;
		c->r[6] = n;
		break;
	case 6: /* the colours */
		geo_cpu(c, SC_COLOUR);
		n = 1 + geo_rnd() % 100;
		for (i = 0; i < 4 * 101; i++)
			geo_putf(GEO_OUT2 + i * 4, geo_rnd() % 4 ? geo_float(2.0f) + 1.0f : geo_float(300.0f));
		for (i = 0; i < 16; i++)
			geo_putf(GEO_IN + i * 4, geo_float(200.0f));
		put(GEO_IN + 64, geo_rnd() | geo_rnd() << 24);
		for (i = 1; i < 4; i++)
			put(GEO_IN + 64 + i * 4, geo_rnd() % 4 ? geo_rnd() % 300 : (u32)-(s32)(geo_rnd() % 300));
		c->r[4] = GEO_OUT2;
		c->r[5] = n;
		c->r[6] = GEO_IN;
		break;
	case 2: /* the strips */
	{
		u32 p = GEO_IN + 0x400, strips = 1 + geo_rnd() % 12, s, e;

		geo_cpu(c, SC_STRIPS);
		c->r[4] = GEO_SQ + (geo_rnd() % 64) * 32;
		c->r[5] = GEO_IN;
		put(GEO_IN, p);
		c->r[6] = GEO_IN + 8;
		put(GEO_IN + 8, GEO_TAB);
		put(GEO_IN + 12, GEO_TAB + 0x40000u);
		c->r[7] = GEO_IN + 0x100 + 8;
		for (i = 0; i < 2 * 128; i++)
			geo_putf(GEO_IN + 0x100 + i * 4, geo_float(1.0f));
		c->r[15] = GEO_STACK;
		put(GEO_STACK, geo_rnd() % 8 ? geo_rnd() | 1u : 0);
		for (i = 0; i < 0x80000u / 4; i++)
			put(GEO_TAB + i * 4, geo_rnd() | geo_rnd() << 24);
		for (s = 0; s < strips; s++)
		{
			const u32 entries = 1 + geo_rnd() % 20;
			const u32 uv = geo_rnd() % 3 ? 0 : geo_rnd() % 2 ? 1 + geo_rnd() % 120 : 0x80u | geo_rnd();

			_vmem_WriteMem8(p, (u8)geo_rnd());
			_vmem_WriteMem8(p + 1, (u8)uv);
			_vmem_WriteMem8(p + 2, (u8)(geo_rnd() % 32));
			_vmem_WriteMem8(p + 3, (u8)entries);
			p += 4;
			for (e = 0; e < entries; e++)
			{
				_vmem_WriteMem16(p, (u16)geo_rnd());
				_vmem_WriteMem16(p + 2, (u16)((geo_rnd() & 0x7FFFu) | (e + 1 == entries ? 0x8000u : 0)));
				put(p + 4, geo_rnd() | geo_rnd() << 24);
				p += 8;
			}
		}
		put(p, geo_rnd() & 0x00FFFFFFu);
		if (geo_rnd() % 2)
			_vmem_WriteMem8(p + 3, (u8)(0x80u | geo_rnd()));
		break;
	}
	case 3: /* the motion */
	{
		const u32 parts = 4, half = geo_rnd() % 61, blocks = 1 + geo_rnd() % 4;
		const u32 bits = (half * 7 * 18 / 8 + 8) & ~1u, block = half * 2 + bits + (geo_rnd() % 8 == 0);
		u32 key, frame;

		geo_cpu(c, SC_MOTION);
		for (i = 0; i < 17; i++)
			_vmem_WriteMem8(0x8C1194E9u + i, mot_masks[i]);
		for (i = 0; i < parts; i++)
			put(GEO_IN + 12 + i * 4, GEO_IN + 0x1000 + i * 0x8000);
		n = geo_rnd() % parts;
		key = GEO_IN + 0x1000 + n * 0x8000;
		_vmem_WriteMem16(key, (u16)geo_rnd());
		_vmem_WriteMem16(key + 2, (u16)(half * 2));
		_vmem_WriteMem16(key + 4, (u16)bits);
		for (i = 0; i < blocks * block + 8; i++)
			_vmem_WriteMem8(key + 14 + i, (u8)geo_rnd());
		c->r[4] = GEO_IN;
		c->r[5] = n;
		c->r[6] = geo_rnd() % 4 ? GEO_OUT : 0;
		put(0x8C266C5Cu, GEO_OUT2);
		frame = geo_rnd() % (blocks * 8);
		c->fr[4] = (float)frame + (geo_rnd() % 2 ? 0.0f : 0.5f);
		if (geo_rnd() % 16 == 0)
			c->fr[4] = -(float)(geo_rnd() % 8);
		for (i = 0; i < 64; i++)
			_vmem_WriteMem16(GEO_OUT + i * 2, (u16)geo_rnd());
		break;
	}
	}
}

static void geo_tests(void)
{
	static const char *names[7] = { "", "projection", "strips", "motion", "vertices", "light", "colours" };
	static const u32 pcs[7] = { 0, SC_PROJECT, SC_STRIPS, SC_MOTION, SC_SKIN, SC_LIGHT, SC_COLOUR };
	geo_cpu_t c;
	int k, brk, took;
	u32 i, j;

	memcpy(ip_meta.product_number, "T1401N", 6);
	memcpy(ip_meta.product_version, "V1.000", 6);
	pdc_patch_manager_start(0, 1);
	CHECK(pdc_patch_manager_code());
	pdc_patch_sq = geo_q;
	pdc_patch_sq_send = geo_send;
	memset(mem, 0, MEM_SIZE);
	/* the routines, as the game has them */
	for (i = 0; i < sizeof(geo_code) / sizeof(geo_code[0]); i++)
		_vmem_WriteMem16(SC_SKIN + i * 2, geo_code[i]);
	for (i = 0; i < sizeof(mot_code) / sizeof(mot_code[0]); i++)
		_vmem_WriteMem16(SC_BITS + i * 2, mot_code[i]);
	/* the table: the traps on, the routines' own first words off */
	{
		const pdc_patch_write_t *on, *off;
		size_t on_n = 0, off_n = 0, m;

		on  = sc->code(1, &on_n);
		off = sc->code(0, &off_n);
		for (k = 1; k < 7; k++)
		{
			int found = 0;

			for (m = 0; m < on_n; m++)
				if (on[m].address == pcs[k])
				{
					found = 1;
					CHECK(on[m].bits == 16 && on[m].value == PDC_PATCH_TRAP);
					CHECK(off[m].address == pcs[k] && off[m].value == _vmem_ReadMem16(pcs[k]));
				}
			CHECK(found);
		}
	}
	for (k = 1; k < 7; k++)
	{
		geo_seed = 0x5C0000u + (u32)k * 977u;
		for (i = 0; i < GEO_CASES; i++)
		{
			geo_case(&c, k);
			if (!geo_same(&c, pcs[k], k, GEO_WHOLE, &took))
			{
				printf("FAIL: %s, case %u\n", names[k], i);
				fails++;
			}
			geo_calls[k]++;
			geo_fell[k] += !took;
		}
		/* each way of breaking the trap's result is found */
		for (brk = GEO_BREAK_REG; brk < GEO_BREAKS; brk++)
		{
			if (brk == GEO_BREAK_SENT && k != 2)
				continue;
			geo_seed = 0x5C1000u + (u32)k * 31u + (u32)brk;
			geo_case(&c, k);
			if (k == 2)
				put(GEO_STACK, 0xFFFFFFFFu);
			CHECK(!geo_same(&c, pcs[k], k, brk, &took));
		}
		/* what the trap leaves to the game: the routine goes on from its
		 * first instruction done */
		for (j = 0; j < 3; j++)
		{
			geo_seed = 0x5C2000u + (u32)k * 7u + j;
			geo_case(&c, k);
			switch (j)
			{
				case 0: /* memory it does not take */
					if (k == 2) c.r[4] = GEO_OUT;
					else if (k == 3) c.r[4] = 0x0C600000u;
					else if (k == 1 || k == 6) c.r[4] = 0xA5600000u;
					else c.r[5] = 0x8F600000u;
					break;
				case 1: /* a count of 0 or too many, a stack or a stream past memory */
					if (k == 1 || k == 6) c.r[5] = 0;
					else if (k == 5) c.r[6] = 0x20000u;
					else if (k == 2) put(GEO_IN, 0x8FFFFFF0u);
					else if (k == 3) c.r[15] = 0x8C000020u;
					else c.r[15] = 0x80000000u;
					break;
				case 2: /* the strips to main memory, not the store queues */
					if (k != 2)
						continue;
					c.r[4] = 0xA0000000u | GEO_OUT;
					break;
			}
			{
				Sh4Context x;

				geo_to_x(&c, &x);
				memcpy(kept_mem, mem, MEM_SIZE);
				geo_sq_now = &geo_sq_b;
				CHECK(sc->trap(0, pcs[k], &x) == 1 && x.pc == pcs[k] + 2);
				memcpy(mem, kept_mem, MEM_SIZE);
			}
			if (j == 1)
				continue;   /* (the game's routine would count 2^32 down, or run past memory) */
			if (!geo_same(&c, pcs[k], k, GEO_WHOLE, &took) || took)
			{
				printf("FAIL: %s, left to the game (%u)\n", names[k], j);
				fails++;
			}
		}
		/* with double moves or precision, the game's */
		{
			Sh4Context x;

			geo_case(&c, k);
			geo_to_x(&c, &x);
			x.fpscr.SZ = 1;
			memcpy(kept_mem, mem, MEM_SIZE);
			CHECK(sc->trap(0, pcs[k], &x) == 1 && x.pc == pcs[k] + 2);
			memcpy(mem, kept_mem, MEM_SIZE);
		}
		printf("sc_test: %s: %lu calls, %lu left to the game, the routine %lu instructions\n", names[k],
				geo_calls[k], geo_fell[k], geo_instr[k]);
	}
	/* off: the routine's first instruction, and on */
	pdc_patch_manager_start(0, 0);
	{
		Sh4Context x;

		geo_seed = 99;
		geo_case(&c, 4);
		geo_to_x(&c, &x);
		CHECK(sc->trap(0, SC_SKIN, &x) == 1 && x.pc == SC_SKIN + 2 && x.r[15] == GEO_STACK - 4
				&& get(GEO_STACK - 4) == c.r[8]);
	}
	pdc_patch_sq = NULL;
	pdc_patch_sq_send = NULL;
}


/* (with the disc: the routines above are the disc's own, in its boot
 * file, loaded at 0x8C010000; sc_disc.sh) */
static int geo_disc(const char *track, const char *manifest)
{
	FILE *m = fopen(manifest, "r");
	char line[512];
	u32 lba, off, i;
	int ok = 0;
	const u32 size = SC_BITS - 0x8C010000u + (u32)sizeof(mot_code);
	u8 *boot = (u8 *)malloc(size);

	lz_track = fopen(track, "rb");
	while (m && lz_track && boot && fgets(line, sizeof(line), m))
		if (sscanf(line, "R %u %u", &lba, &off) == 2)
		{
			ok = 1;
			if (!lz_read(lba, size, boot))
				ok = 0;
			for (i = 0; ok && i < sizeof(geo_code) / sizeof(geo_code[0]); i++)
				ok = (boot[SC_SKIN - 0x8C010000u + i * 2] | boot[SC_SKIN - 0x8C010000u + i * 2 + 1] << 8)
					== geo_code[i];
			for (i = 0; ok && i < sizeof(mot_code) / sizeof(mot_code[0]); i++)
				ok = (boot[SC_BITS - 0x8C010000u + i * 2] | boot[SC_BITS - 0x8C010000u + i * 2 + 1] << 8)
					== mot_code[i];
			break;
		}
	if (m)
		fclose(m);
	if (lz_track)
		fclose(lz_track);
	free(boot);
	printf("sc_test lz: the models' and the motion's routines %s the disc's\n", ok ? "are" : "are NOT");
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

/* ---- Fast I/O Enhancements: the game's read against the hook ----
 *
 * The game's own read layer, its words as the boot file has them from
 * 0x8C0AC9BE to 0x8C0AD14C (the read of a file's bytes, the queue's
 * start, the piece queued, what the drive's interrupt runs when a piece
 * is read, and what moves a waiting piece on between two of the
 * music's), run by the test's SH4 with a file system and a drive of the
 * test's own behind it: a seek, a read of sectors that ends later, when
 * the test says so, and then calls the game's routine as the library
 * does. Against it, the hook from the same memory and registers: every
 * word of memory the same when the game's read has ended, but the
 * queues' own places for their pieces. */
#define FIO_CODE   0x8C0AC9BEu
#define FIO_WORDS  967u
static const u16 fio_code[FIO_WORDS] =
{
	0x2FE6, 0x2FD6, 0x2FC6, 0x2FB6, 0x2FA6, 0x2F96, 0x2F86, 0x4F22, 0x7FF0, 0x9818, 0x6C53, 0x1F41,
	0x64C3, 0x2489, 0xDB0D, 0x2448, 0x2F62, 0x50FD, 0x6E73, 0x5AFC, 0xE900, 0xCB01, 0x8D40, 0x1F02,
	0x950A, 0x3E57, 0x8B15, 0x6D53, 0x6593, 0x3D48, 0xA015, 0x1F93, 0x0009, 0x0124, 0x010C, 0x07FF,
	0x0800, 0xDFF0, 0x8C0F, 0xDF40, 0x8C0F, 0xD90C, 0x8C27, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009,
	0x0009, 0xE201, 0x6DE3, 0x1F23, 0x65A3, 0x2F46, 0x67D3, 0x53F3, 0x2F36, 0x2F56, 0x65C3, 0x2FA6,
	0x56F4, 0xB0C2, 0x54F5, 0x7F10, 0x62F2, 0x3CDC, 0xE3F5, 0x6403, 0x32DC, 0x2F22, 0x1BE1, 0x3ED8,
	0x65E3, 0x358C, 0x3D8C, 0x4D3C, 0x453C, 0x35DC, 0x1B52, 0x4518, 0x4508, 0x4500, 0x1B53, 0x52F3,
	0x2228, 0x890B, 0xA036, 0x0009, 0x64E3, 0xE3F5, 0x348C, 0x1BE1, 0x443C, 0x1B42, 0x4418, 0x4408,
	0x4400, 0x1B43, 0x6DE3, 0x2D89, 0x3ED8, 0x4E15, 0x8B18, 0x4D15, 0x8F03, 0x2F96, 0x6493, 0xA002,
	0x6B93, 0xEB01, 0x64A3, 0x53FE, 0x65C3, 0x67E3, 0x2F36, 0x2F46, 0x2FA6, 0x56F4, 0xB089, 0x54F5,
	0x7F10, 0x2BB8, 0x8F12, 0x6403, 0x63F2, 0x3CEC, 0x33EC, 0x2F32, 0x4D15, 0x8B0B, 0x2F96, 0x65C3,
	0x52F3, 0x67D3, 0x2F26, 0x2FA6, 0x2FA6, 0x56F4, 0xB075, 0x54F5, 0x7F10, 0x6403, 0x6043, 0x7F10,
	0x4F26, 0x68F6, 0x69F6, 0x6AF6, 0x6BF6, 0x6CF6, 0x6DF6, 0x000B, 0x6EF6, 0xD52D, 0xE301, 0x9054,
	0xE400, 0xD12A, 0x6653, 0xE740, 0x1542, 0x7614, 0x1541, 0x2542, 0x0536, 0x7004, 0x0546, 0x2642,
	0x77FE, 0x7628, 0x2778, 0x2642, 0x8FF9, 0x7628, 0x9242, 0xE301, 0x903F, 0xE640, 0x352C, 0x1542,
	0x1541, 0x2542, 0x0536, 0x7004, 0x0546, 0x7514, 0x2542, 0x76FE, 0x7528, 0x2668, 0x2542, 0x8FF9,
	0x7528, 0xE064, 0x0146, 0xE068, 0xE3FF, 0x000B, 0x0136, 0x2FE6, 0xE06C, 0x2FD6, 0xDD14, 0x2FC6,
	0x4F22, 0x0EDE, 0xE070, 0xD313, 0x0CDE, 0x430B, 0x54E3, 0x50E1, 0xE43F, 0x62E3, 0x7214, 0x70FF,
	0x2409, 0x6543, 0x4508, 0x6343, 0x353C, 0x4508, 0x4500, 0x352C, 0x6352, 0x2338, 0x8900, 0x1E41,
	0x900B, 0xE301, 0x0E36, 0x0C36, 0xE06C, 0x0DC6, 0xE070, 0x0DE6, 0x4F26, 0x6CF6, 0x6DF6, 0x000B,
	0x6EF6, 0x0A14, 0x0A1C, 0xD90C, 0x8C27, 0xF358, 0x8C28, 0xE842, 0x8C21, 0x0009, 0x0009, 0x0009,
	0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x2FE6, 0x2FD6, 0x2FC6, 0x2FB6, 0x2FA6, 0x4F22, 0x7FFC,
	0x6B63, 0xD613, 0xE068, 0x5DF9, 0x006E, 0x5EF7, 0x88FF, 0x8D05, 0x6A73, 0xEC02, 0x2CD8, 0x8B01,
	0xA001, 0xEC00, 0xEC01, 0x2CC8, 0x8902, 0xE06C, 0xA00A, 0x076E, 0x2EE8, 0xE070, 0x8D06, 0x076E,
	0x62E2, 0x4211, 0x8902, 0x61E2, 0x611B, 0x2E12, 0x5272, 0xE340, 0x3233, 0x8B16, 0xA05A, 0xE000,
	0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0xD90C, 0x8C27, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009,
	0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x5372, 0x6273, 0x7214,
	0x7301, 0x1732, 0x6672, 0x6363, 0x2F62, 0x60F2, 0x4608, 0x363C, 0x7001, 0x4608, 0xC93F, 0x4600,
	0x4511, 0x2702, 0x362C, 0x8D02, 0x2642, 0x933A, 0x353C, 0xE3F5, 0x453C, 0x1651, 0xE201, 0xD51B,
	0x22D8, 0x8907, 0x9032, 0xE301, 0x6152, 0x1612, 0x1633, 0x027E, 0xA00C, 0x7201, 0x64A3, 0x4411,
	0x8D02, 0x16B2, 0x9325, 0x343C, 0x9024, 0xE3F5, 0x443C, 0x1643, 0x027E, 0x324C, 0x0726, 0x2CC8,
	0x16E4, 0x53F8, 0x1635, 0x16D6, 0x6352, 0x52FA, 0x323C, 0x1627, 0x16B8, 0x8D05, 0x16A9, 0x5072,
	0x8801, 0x8B01, 0xB01D, 0xE400, 0x60A3, 0x30BC, 0x7F04, 0x4F26, 0x6AF6, 0x6BF6, 0x6CF6, 0x6DF6,
	0x000B, 0x6EF6, 0x0009, 0x0009, 0x0009, 0x07FF, 0x0A18, 0x09A4, 0x8C29, 0x0009, 0x0009, 0x0009,
	0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x2FE6, 0x2FD6, 0x2FC6,
	0x2FB6, 0x4F22, 0xD32E, 0x430B, 0x0009, 0x2008, 0x8901, 0xA080, 0x0009, 0xD32B, 0xED3F, 0x6E32,
	0x50E1, 0x61E3, 0x7114, 0x70FF, 0x2D09, 0x62D3, 0x4D08, 0x3D2C, 0x4D08, 0x4D00, 0x3D1C, 0x64D2,
	0x2448, 0x891A, 0x50D6, 0xC801, 0x8904, 0xD222, 0x55D7, 0x56D9, 0x420B, 0x54D8, 0x9039, 0x53D3,
	0x02EE, 0x3238, 0x0E26, 0x54D5, 0x2448, 0x8D07, 0xE500, 0x6242, 0xE301, 0x902F, 0x7201, 0x2422,
	0xA002, 0x0E36, 0x902A, 0x0E56, 0x2D52, 0x53E2, 0x4315, 0x8B50, 0x5DE1, 0x62E3, 0x7214, 0x63D3,
	0x4D08, 0x3D3C, 0x4D08, 0x4D00, 0x3D2C, 0x5CD4, 0x2CC8, 0x8D28, 0x6BD2, 0x62C2, 0x4211, 0x8924,
	0xD20E, 0xE600, 0x55D1, 0x420B, 0x64B3, 0x63C2, 0x633B, 0xA038, 0x2C32, 0x0009, 0x0009, 0x0009,
	0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0A18, 0x0A14, 0xEB8C,
	0x8C21, 0xD978, 0x8C27, 0x4058, 0x8C06, 0xE2EA, 0x8C21, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009,
	0x0009, 0x905E, 0x01EE, 0x2118, 0x8904, 0xD32E, 0xE600, 0x55D1, 0x430B, 0x64B3, 0xD22D, 0x55D3,
	0x56D2, 0x420B, 0x64B3, 0x6403, 0x4415, 0x8B01, 0x62D2, 0x1E23, 0x53D6, 0x1E34, 0x52E2, 0x72FF,
	0x1E22, 0x50E1, 0x7001, 0xC93F, 0x1E01, 0x4F26, 0x6BF6, 0x6CF6, 0x6DF6, 0x000B, 0x6EF6, 0xD321,
	0x2FE6, 0x2FD6, 0x4F22, 0x6032, 0x88FF, 0x8B23, 0xD11F, 0x410B, 0x0009, 0x2008, 0x8B1E, 0xD11D,
	0x6E12, 0x53E2, 0x4315, 0x8B19, 0x5DE1, 0x62E3, 0x7214, 0x63D3, 0x4D08, 0x3D3C, 0xD315, 0x4D08,
	0x4D00, 0x3D2C, 0x56D2, 0x64D2, 0x430B, 0x55D3, 0x6403, 0x4415, 0x8B01, 0x63D2, 0x1E33, 0x52E2,
	0x72FF, 0x1E22, 0x50E1, 0x7001, 0xC93F, 0x1E01, 0x4F26, 0x6DF6, 0x000B, 0x6EF6, 0x0009, 0x0009,
	0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009,
	0x0009, 0x0A14, 0x0000, 0xE2EA, 0x8C21, 0xE4F4, 0x8C21, 0xD974, 0x8C27, 0xEB8C, 0x8C21, 0xD978,
	0x8C27, 0x0009, 0x0009, 0x0009, 0x0009, 0x4F22, 0x7FFC, 0xD206, 0x6322, 0x6433, 0x2F32, 0xD305,
	0x430B, 0x5443, 0x7F04, 0xAE0C, 0x4F26, 0x0009, 0x0009, 0x0009, 0x0009, 0xD978, 0x8C27, 0xE842,
	0x8C21, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009,
	0x0009, 0x2FE6, 0xE06C, 0x2FD6, 0x2FC6, 0xDC46, 0x2FB6, 0x2FA6, 0x2F96, 0x4F22, 0x0ECE, 0xE070,
	0xD344, 0x0DCE, 0x430B, 0x54E3, 0x53E2, 0xE73F, 0x6BE2, 0xE902, 0x7301, 0x7BFF, 0x6233, 0x4215,
	0x2B79, 0x1E32, 0x8F43, 0xEA00, 0x65B3, 0x4508, 0x63B3, 0x353C, 0x62E3, 0x4508, 0x7214, 0x4500,
	0x352C, 0x5356, 0x2398, 0x8B2C, 0x6152, 0x2118, 0x8929, 0x52D2, 0x9063, 0x7201, 0x1D22, 0x62D3,
	0x53D1, 0x7214, 0x73FF, 0x2379, 0x6633, 0x4608, 0x363C, 0x1D31, 0x4608, 0x6352, 0x4600, 0x362C,
	0x2632, 0x5251, 0x1621, 0x5352, 0x1632, 0x5453, 0x1643, 0x02EE, 0x3248, 0x0E26, 0x03DE, 0x334C,
	0x0D36, 0x5254, 0x1624, 0x5355, 0x1635, 0x5256, 0x1626, 0x5357, 0x1637, 0x5258, 0x1628, 0x5359,
	0x1639, 0x63B3, 0x73FF, 0x6B33, 0x25A2, 0x52E2, 0x72FF, 0x4215, 0x1E22, 0x8DBD, 0x2B79, 0x9031,
	0xE301, 0x61E2, 0x1E11, 0x0E36, 0x0D36, 0xE06C, 0x0CD6, 0xE070, 0x0CE6, 0xE064, 0x0CA6, 0xE068,
	0xE3FF, 0x0C36, 0x52D2, 0x4215, 0x8B08, 0x4F26, 0xE400, 0x69F6, 0x6AF6, 0x6BF6, 0x6CF6, 0x6DF6,
	0xAE87, 0x6EF6, 0x4F26, 0x69F6, 0x6AF6, 0x6BF6, 0x6CF6, 0x6DF6, 0x000B, 0x6EF6, 0x0009, 0x0009,
	0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009,
	0x0009, 0x0A18, 0x0A14, 0xD90C, 0x8C27, 0xE842, 0x8C21, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009,
	0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0xD440, 0xE06C, 0x2FE6, 0x2FD6, 0x2FC6, 0x2FB6, 0x064E,
	0xE070, 0x0D4E, 0x53D2, 0x4315, 0x8B65, 0x9072, 0xE110, 0x026E, 0x3217, 0x8960, 0x5362, 0x6263,
	0x7214, 0x7301, 0x1632, 0x6562, 0x6053, 0x6353, 0x6753, 0x4708, 0x373C, 0x4708, 0x4700, 0x372C,
	0x62D3, 0x7214, 0x7001, 0xC93F, 0x2602, 0xE068, 0x55D1, 0x0B4E, 0x6353, 0x4508, 0x353C, 0x4508,
	0x4500, 0x352C, 0x5C53, 0x4C18, 0x4C08, 0x4C00, 0x3CB3, 0x8D01, 0x6252, 0x6BC3, 0x2722, 0x6EB3,
	0x5351, 0x4E11, 0x1731, 0x5252, 0x8D02, 0x1722, 0x9342, 0x3E3C, 0x903F, 0xE3F5, 0x4E3C, 0x17E3,
	0x026E, 0x32EC, 0x0626, 0x03DE, 0x33E8, 0x0D36, 0x5254, 0x1724, 0x5455, 0x2448, 0x8B00, 0xD41A,
	0x3CB8, 0x1745, 0x5256, 0x2CC8, 0x1726, 0x5357, 0x1737, 0x5258, 0x1728, 0x5359, 0x8F0A, 0x1739,
	0x53D2, 0x73FF, 0x1D32, 0xE300, 0x50D1, 0x7001, 0xC93F, 0x1D01, 0xA00D, 0x2532, 0x5151, 0x4C11,
	0x31EC, 0x1511, 0x5352, 0x33BC, 0x1532, 0x8901, 0x9312, 0x3C3C, 0xE3F5, 0x4C3C, 0x15C3, 0x6BF6,
	0x6CF6, 0x6DF6, 0x000B, 0x6EF6, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009, 0x0009,
	0x0009, 0x0A18, 0x07FF, 0xD90C, 0x8C27, 0x6488, 0x8C1F
};
#define FIO_READ   0x8C0AC9BEu  /* the read: r4 file, r5 at, r6 to, r7 bytes; a counter and flags on the stack */
#define FIO_START  0x8C0ACAF0u  /* the queues emptied */
#define FIO_PIECE  0x8C0ACBC0u  /* a piece queued (the music's own way in) */
#define FIO_ENDED  0x8C0ACD00u  /* what the file system calls when a read has ended */
#define FIO_MOVE   0x8C0AD040u  /* a waiting piece, or some sectors of it, moved on */
#define FIO_BUSY   0x8C21EB8Cu  /* the file system's: whether a read is going on */
#define FIO_SEEK   0x8C21E2EAu  /*   a file's place set */
#define FIO_REQ    0x8C21E4F4u  /*   sectors asked for */
#define FIO_COPY   0x8C064058u  /* the game's memcpy */
#define FIO_BASE   0x8C27D90Cu
#define FIO_QA     0x8C28F358u
#define FIO_QB     (FIO_QA + 0xA1Cu)
#define FIO_BUF_AT 0x8C2909A4u
#define FIO_BUF    0x8C3A2000u  /* the buffer of one sector */
#define FIO_FILE   0x8C329AF8u  /* a file's words: +8 its first sector, +16 its sectors, +20 its place, +76 open */
#define FIO_MUSIC  0x8C329B4Cu
#define FIO_SPARE  0x8C1F6488u  /* the counter the game gives a piece moved on that has none */
#define FIO_COUNT  0x8C24A714u  /* a caller's counter */
#define FIO_TO     0x8C500000u  /* where a caller reads to */
#define FIO_TUNE   0x8C281C00u  /* where the music reads to */
#define FIO_VOLUME 45150u
#define FIO_DATA   (FIO_VOLUME + 100u)
#define FIO_DATA_BYTES (40u * 2048u + 777u)
#define FIO_SONG   (FIO_VOLUME + 200u)
#define FIO_SONG_BYTES (64u * 2048u)

static u32 fio_no_sector;   /* a sector the image cannot give (0: none) */
static unsigned long fio_reads; /* the image's reads the hook made */

static u8 fio_byte(u32 fad, u32 i) { return (u8)((fad * 131u + i * 7u + (i >> 8)) ^ 0x5Au); }

static void fio_record(u8 *r, u32 lba, u32 size, int dir, const char *name)
{
	const size_t n = strlen(name);

	memset(r, 0, 34 + n);
	r[0] = (u8)((33 + n + 1) & ~1u);
	r[2] = (u8)lba; r[3] = (u8)(lba >> 8); r[4] = (u8)(lba >> 16); r[5] = (u8)(lba >> 24);
	r[10] = (u8)size; r[11] = (u8)(size >> 8); r[12] = (u8)(size >> 16); r[13] = (u8)(size >> 24);
	r[25] = dir ? 2 : 0;
	r[32] = (u8)n;
	memcpy(r + 33, name, n);
}

/* the disc's directory: a volume descriptor, a root with two files */
static int fio_disc_sector(void *from, u8 *to, u32 fad)
{
	(void)from;
	memset(to, 0, 2048);
	if (fad == FIO_VOLUME + 16)
	{
		to[0] = 1;
		memcpy(to + 1, "CD001", 5);
		fio_record(to + 156, FIO_VOLUME + 20 - 150, 2048, 1, "\0");
		to[156 + 32] = 1;
	}
	else if (fad == FIO_VOLUME + 20)
	{
		u8 *r = to;

		fio_record(r, FIO_VOLUME + 20 - 150, 2048, 1, "\0"); r[32] = 1; r += r[0];
		fio_record(r, FIO_VOLUME + 20 - 150, 2048, 1, "\1"); r += r[0];
		fio_record(r, FIO_DATA - 150, FIO_DATA_BYTES, 0, "DATA.DAT;1"); r += r[0];
		fio_record(r, FIO_SONG - 150, FIO_SONG_BYTES, 0, "BGM01L.P16;1");
	}
	return 1;
}

static int fio_disc_read(u8 *to, u32 fad, u32 n)
{
	u32 s, i;

	fio_reads++;
	if (fio_no_sector && fio_no_sector >= fad && fio_no_sector < fad + n)
		return 0;
	for (s = 0; s < n; s++)
		for (i = 0; i < 2048; i++)
			to[s * 2048u + i] = fio_byte(fad + s, i);
	return 1;
}

/* the test's drive: the read the file system was last asked for */
static struct { u32 file, sectors, to; int busy; unsigned long asked; } fio_drive;

/* One more instruction of the game's than geo_op() knows */
static int fio_op(geo_cpu_t *c, u32 pc, u16 op)
{
	const unsigned hi = op >> 12, n = (op >> 8) & 15, m = (op >> 4) & 15, lo = op & 15;
	u32 *r = c->r;

	switch (hi)
	{
	case 0x0:
		if (lo == 4) { geo_wr(r[0] + r[n], r[m], 1); geo_ran++; return 1; }
		if (lo == 5) { geo_wr(r[0] + r[n], r[m], 2); geo_ran++; return 1; }
		if (lo == 6) { geo_wr(r[0] + r[n], r[m], 4); geo_ran++; return 1; }
		if (lo == 0xD) { r[n] = (u32)(s32)(s16)geo_rd(r[0] + r[m], 2); geo_ran++; return 1; }
		break;
	case 0x2:
		if (lo == 0xA) { r[n] ^= r[m]; geo_ran++; return 1; }
		break;
	case 0x3:
		if (lo == 0) { c->t = r[n] == r[m]; geo_ran++; return 1; }
		if (lo == 2) { c->t = r[n] >= r[m]; geo_ran++; return 1; }
		if (lo == 6) { c->t = r[n] > r[m]; geo_ran++; return 1; }
		break;
	case 0x4:
		if ((op & 0xFF) == 0x09) { r[n] >>= 2; geo_ran++; return 1; }
		break;
	case 0x8:
		if (n == 8) { c->t = r[0] == (u32)(s32)(s8)(op & 0xFF); geo_ran++; return 1; }
		if (n == 0) { geo_wr(r[m] + lo, r[0], 1); geo_ran++; return 1; }
		if (n == 1) { geo_wr(r[m] + lo * 2u, r[0], 2); geo_ran++; return 1; }
		break;
	case 0xC:
		if (n == 7) { r[0] = ((pc & ~3u) + 4) + (op & 0xFFu) * 4; geo_ran++; return 1; }
		if (n == 0xA) { r[0] ^= op & 0xFFu; geo_ran++; return 1; }
		if (n == 0xB) { r[0] |= op & 0xFFu; geo_ran++; return 1; }
		break;
	}
	return geo_op(c, pc, op);
}

/* The SH4 from c->pc until it returns to GEO_BACK, the file system's
 * functions and the game's memcpy the test's own: whether it got there */
static int fio_sh4(geo_cpu_t *c)
{
	unsigned long n;

	for (n = 0; n < 4000000ul && c->pc != GEO_BACK; n++)
	{
		const u32 pc = c->pc;
		const u16 op = _vmem_ReadMem16(pc);
		const unsigned hi = op >> 12, k = (op >> 8) & 15;
		u32 to;
		int delayed = 1;

		if (pc == FIO_BUSY) { c->r[0] = (u32)fio_drive.busy; c->pc = c->pr; continue; }
		if (pc == FIO_COPY) { memmove(at(c->r[4]), at(c->r[5]), c->r[6]); c->pc = c->pr; continue; }
		if (pc == FIO_SEEK) { put(c->r[4] + 20, c->r[5]); c->r[0] = 0; c->pc = c->pr; continue; }
		if (pc == FIO_REQ)
		{
			u32 sectors = c->r[5];
			const u32 left = get(c->r[4] + 16) - get(c->r[4] + 20);

			if (fio_drive.busy)
			{
				printf("FAIL: the game asks for a read with one going on\n");
				fails++;
				return 0;
			}
			if (sectors > left)
				sectors = left;
			fio_drive.file    = c->r[4];
			fio_drive.sectors = sectors;
			fio_drive.to      = c->r[6];
			fio_drive.busy    = 1;
			fio_drive.asked++;
			c->r[0] = sectors;
			c->pc   = c->pr;
			continue;
		}
		if (hi == 0x8 && (k == 9 || k == 0xB || k == 0xD || k == 0xF))
		{
			const int taken = (k == 9 || k == 0xD) ? c->t : !c->t;

			geo_ran++;
			delayed = k == 0xD || k == 0xF;
			to = taken ? pc + 4 + (u32)((s32)(s8)(op & 0xFF) * 2) : pc + (delayed ? 4u : 2u);
		}
		else if (hi == 0xA || hi == 0xB)
		{
			s32 d = op & 0xFFF;

			if (d & 0x800)
				d -= 0x1000;
			geo_ran++;
			to = pc + 4 + (u32)(d * 2);
			if (hi == 0xB)
				c->pr = pc + 4;
		}
		else if (op == 0x000B)
		{
			geo_ran++;
			to = c->pr;
		}
		else if (hi == 0x4 && ((op & 0xFF) == 0x0B || (op & 0xFF) == 0x2B))
		{
			geo_ran++;
			to = c->r[k];
			if ((op & 0xFF) == 0x0B)
				c->pr = pc + 4;
		}
		else
		{
			if (!fio_op(c, pc, op))
			{
				printf("FAIL: the test's SH4 does not know %04X at %08X\n", op, pc);
				fails++;
				return 0;
			}
			c->pc = pc + 2;
			continue;
		}
		if (delayed && !fio_op(c, pc + 2, _vmem_ReadMem16(pc + 2)))
		{
			printf("FAIL: the test's SH4 does not know the slot %04X at %08X\n", _vmem_ReadMem16(pc + 2), pc + 2);
			fails++;
			return 0;
		}
		c->pc = to;
	}
	return c->pc == GEO_BACK;
}

/* a call of the game's: r4 to r7, up to four words on the stack; r0 */
static u32 fio_call(u32 pc, u32 r4, u32 r5, u32 r6, u32 r7, const u32 *stack, unsigned words)
{
	geo_cpu_t c;
	unsigned i;

	memset(&c, 0, sizeof(c));
	c.r[4] = r4; c.r[5] = r5; c.r[6] = r6; c.r[7] = r7;
	c.r[15] = GEO_STACK - 64;
	for (i = 0; i < words; i++)
		put(c.r[15] + i * 4, stack[i]);
	c.pr = GEO_BACK;
	c.pc = pc;
	CHECK(fio_sh4(&c));
	return c.r[0];
}

/* the drive's read ends: the sectors are there, the file's place is past
 * them, and the file system calls the game */
static void fio_drive_end(void)
{
	u32 s, i;

	for (s = 0; s < fio_drive.sectors; s++)
		for (i = 0; i < 2048; i++)
			*at(fio_drive.to + s * 2048u + i) = fio_byte(get(fio_drive.file + 8) + get(fio_drive.file + 20) + s, i);
	put(fio_drive.file + 20, get(fio_drive.file + 20) + fio_drive.sectors);
	fio_drive.busy = 0;
	fio_call(FIO_ENDED, 0, 0, 0, 0, NULL, 0);
}

/* the music's stream, one turn of it: a piece of its own queued (flag 2,
 * its own counter), a waiting piece moved on, and the drive until it
 * has nothing to do */
static void fio_stream(unsigned turn)
{
	u32 stack[4];

	stack[0] = FIO_COUNT + 8; stack[1] = FIO_COUNT + 8; stack[2] = 2; stack[3] = 0;
	fio_call(FIO_PIECE, FIO_MUSIC, (turn % 8u) * 0x1000u, FIO_TUNE, 0x1000, stack, 4);
	fio_call(FIO_MOVE, 0, 0, 0, 0, NULL, 0);
	while (fio_drive.busy)
		fio_drive_end();
}

/* the machine before a read: the game's code, the queues as the game
 * empties them, the buffer, two files open, the memory read to and the
 * buffer's with something in them already; music: its stream playing */
static void fio_machine(int music, u32 seed)
{
	u32 i;

	memset(mem, 0, MEM_SIZE);
	for (i = 0; i < FIO_WORDS; i++)
		_vmem_WriteMem16(FIO_CODE + i * 2, fio_code[i]);
	put(0x8C039EE0u, 0x2FD62FE6u);
	put(0x8C039EE4u, 0x2FB62FC6u);
	put(FIO_BASE + 108, FIO_QA);
	put(FIO_BASE + 112, FIO_QB);
	fio_call(FIO_START, 0, 0, 0, 0, NULL, 0);
	put(FIO_BUF_AT, FIO_BUF);
	for (i = 0; i < 0x3000u; i++)
		*at(FIO_BUF - 0x800u + i) = (u8)(seed + i * 13u);
	for (i = 0; i < 0x30000u; i += 4)
		put(FIO_TO - 0x1000u + i, 0xA5000000u + i + seed);
	put(FIO_FILE + 8, FIO_DATA);
	put(FIO_FILE + 12, FIO_DATA_BYTES);
	put(FIO_FILE + 16, (FIO_DATA_BYTES + 2047u) / 2048u);
	_vmem_WriteMem16(FIO_FILE + 76, 1);
	put(FIO_MUSIC + 8, FIO_SONG);
	put(FIO_MUSIC + 12, FIO_SONG_BYTES);
	put(FIO_MUSIC + 16, FIO_SONG_BYTES / 2048u);
	_vmem_WriteMem16(FIO_MUSIC + 76, 1);
	fio_drive.busy = 0;
	if (music)
		put(FIO_BASE + 104, 0x4000);
}

/* the game's read, to its end: r0; in turns, the turns of the music's
 * stream it took */
static u32 fio_game(u32 file, u32 at_, u32 to, u32 bytes, u32 counter, u32 flags, unsigned *turns)
{
	u32 stack[2], r0;
	unsigned t = 0;

	stack[0] = counter; stack[1] = flags;
	r0 = fio_call(FIO_READ, file, at_, to, bytes, stack, 2);
	while (fio_drive.busy)
		fio_drive_end();
	while (get(FIO_BASE + 104) != 0xFFFFFFFFu && (get(FIO_QA + 8) || get(FIO_QB + 8)) && t < 4096)
		fio_stream(t++);
	CHECK(get(FIO_QA + 8) == 0 && get(FIO_QB + 8) == 0 && !fio_drive.busy);
	if (turns)
		*turns = t;
	return r0;
}

/* the hook, at the read's first instruction: 1 it did the read (and the
 * SH4 is back at the caller), 0 it left it to the game (the instruction
 * done, the routine to go on), -1 neither. r0 the read's. */
static int fio_hook(u32 file, u32 at_, u32 to, u32 bytes, u32 counter, u32 flags, u32 *r0)
{
	Sh4Context x;
	u32 sp = GEO_STACK - 64;
	unsigned i;

	memset(&x, 0, sizeof(x));
	x.r[4] = file; x.r[5] = at_; x.r[6] = to; x.r[7] = bytes;
	for (i = 8; i < 15; i++)
		x.r[i] = 0xBEEF0000u + i;
	x.r[15] = sp;
	put(sp, counter);
	put(sp + 4, flags);
	x.pr = GEO_BACK;
	x.pc = FIO_READ;
	if (!sc->trap(0, FIO_READ, &x))
		return -1;
	for (i = 8; i < 15; i++)
		if (x.r[i] != 0xBEEF0000u + i)
			return -1;
	if (r0)
		*r0 = x.r[0];
	if (x.pc == GEO_BACK && x.r[15] == sp && x.pr == GEO_BACK)
		return 1;
	if (x.pc == FIO_READ + 2 && x.r[15] == sp - 4 && get(sp - 4) == 0xBEEF000Eu && x.pr == GEO_BACK
			&& x.r[4] == file && x.r[5] == at_ && x.r[6] == to && x.r[7] == bytes)
		return 0;
	return -1;
}

/* Whether memory is what the game's read left (kept): every word, but a
 * queue's places for its pieces and where it is in them (its first
 * 0xA14 bytes but its count of pieces, which is 0), the trap's word, and
 * the stack the calls ran on. */
static int fio_same(const u8 *kept)
{
	u32 o;

	for (o = 0; o < MEM_SIZE; o += 4)
	{
		const u32 a = 0x8C000000u + o;

		if (!memcmp(mem + o, kept + o, 4))
			continue;
		if ((a >= FIO_QA && a < FIO_QA + 0xA14u && a != FIO_QA + 8)
				|| (a >= FIO_QB && a < FIO_QB + 0xA14u && a != FIO_QB + 8))
			continue;
		if (a == (FIO_READ & ~3u) || (a >= GEO_STACK - 0x1000u && a < GEO_STACK))
			continue;
		return 0;
	}
	return 1;
}

static void fio_on(int on)
{
	memcpy(ip_meta.product_number, "T1401N", 6);
	memcpy(ip_meta.product_version, "V1.000", 6);
	pdc_patch_manager_set_fast_io(on ? 1u : 0u);
	pdc_patch_manager_start(0, 0);
}

static void fio_tests(void)
{
	/* where in the file and how many bytes: whole sectors, a sector
	 * begun, a last one not whole, both, less than a sector within one
	 * and across two (what the buffer's memory has after the sector goes
	 * with it, as the game's does), a byte, the file's last bytes */
	static const u32 reads[][2] =
	{
		{ 0, 0x800 }, { 0x800, 0x2000 }, { 0, 0x50000 / 8 }, { 0x1000, 0x10 }, { 0x1000, 0x1234 },
		{ 0x60, 0x7A0 }, { 0x60, 0x7A0 + 0x1000 }, { 0x60, 0x1234 }, { 0x7A0, 0x60 }, { 0x7A0, 0x40 },
		{ 0x700, 0x200 }, { 0x700, 0x800 }, { 0x700, 0x801 }, { 0x7FF, 1 }, { 0x7FF, 2 }, { 0x800, 1 },
		{ 0x2C0, 0x9D20 }, { FIO_DATA_BYTES - 777u, 777 }, { FIO_DATA_BYTES - 0x2345u, 0x2345 },
		{ 0x12345, 0x54 }, { 0, FIO_DATA_BYTES }
	};
	const pdc_patch_write_t *on, *off;
	size_t on_n = 0, off_n = 0, i;
	unsigned long taken = 0, left = 0, moved = 0;
	const unsigned long ran = geo_ran;
	unsigned music, k;
	u8 *kept = other_mem;
	u32 r0 = 0, g0;

	/* the table: a trap at the read's first instruction and at the
	 * screen's before a fight, the game's own words there with the
	 * option off (the words the test's copy of the code has) */
	CHECK(sc->option_fast_io && !strcmp(sc->option_fast_io, "patch_sc_fast_io") && sc->fast_io);
	on  = sc->fast_io(1, &on_n);
	off = sc->fast_io(0, &off_n);
	CHECK(on && off && on_n == off_n && on_n == 2);
	/* (no other value of the option is this title's) */
	CHECK(!sc->fast_io(2, &i) && i == 0);
	for (i = 0; on && off && i < on_n; i++)
		CHECK(on[i].address == off[i].address && on[i].bits == 16 && off[i].bits == 16
				&& on[i].value == PDC_PATCH_TRAP);
	CHECK(find(off, off_n, FIO_READ) && find(off, off_n, FIO_READ)->value == fio_code[0]);
	CHECK(find(off, off_n, 0x8C039EE0u) && find(off, off_n, 0x8C039EE0u)->value == 0x2FE6);

	pdc_patch_disc_read = fio_disc_read;
	pdc_patch_disc_opened(fio_disc_sector, NULL, FIO_VOLUME, FIO_VOLUME + 400, 0);
	CHECK(pdc_patch_disc_files() == 2 && pdc_patch_disc_find("data.dat")
			&& pdc_patch_disc_find("data.dat")->fad == FIO_DATA);
	fio_on(1);
	CHECK(pdc_patch_manager_fast_io() == 1 && pdc_patch_fast_io());

	for (music = 0; music < 2; music++)
		for (i = 0; i < sizeof(reads) / sizeof(reads[0]); i++)
			for (k = 0; k < 3; k++)
			{
				/* a counter at 0, one that has counted, and none */
				const u32 counter = k == 2 ? 0 : FIO_COUNT;
				const u32 to = FIO_TO + ((u32)i & 3u) * 4u;
				unsigned turns = 0, t;
				int did;

				fio_machine((int)music, (u32)(i * 16 + k));
				put(FIO_COUNT, k == 1 ? 5 : 0);
				g0 = fio_game(FIO_FILE, reads[i][0], to, reads[i][1], counter, 0, &turns);
				moved += turns;
				/* (counted once; with the music once for each lot of the
				 * last piece's sectors moved on) */
				CHECK(!counter || (music ? get(FIO_COUNT) > (k == 1 ? 5u : 0u) : get(FIO_COUNT) == (k == 1 ? 6u : 1u)));
				memcpy(kept, mem, MEM_SIZE);

				fio_machine((int)music, (u32)(i * 16 + k));
				put(FIO_COUNT, k == 1 ? 5 : 0);
				fio_drive.asked = 0;
				did = fio_hook(FIO_FILE, reads[i][0], to, reads[i][1], counter, 0, &r0);
				/* (nothing of it is the drive's, or left to do) */
				CHECK(did == 1 && !fio_drive.busy && !fio_drive.asked && get(FIO_QA + 8) == 0 && get(FIO_QB + 8) == 0);
				CHECK(did != 1 || r0 == g0);
				/* (the music goes on as it did, by the game's own routine) */
				for (t = 0; t < turns; t++)
					fio_stream(t);
				if (!fio_same(kept))
				{
					printf("FAIL: the read of %u bytes at %u%s, counter %u: memory is not the game's\n",
							(unsigned)reads[i][1], (unsigned)reads[i][0], music ? " with the music" : "", k);
					fails++;
				}
				else
					taken++;
				/* (the comparison finds a byte read wrong, a counter not
				 * counted, a seek not asked of the next read) */
				if (did == 1 && i == 7)
				{
					*at(to + reads[i][1] - 1) ^= 1;
					CHECK(!fio_same(kept));
					*at(to + reads[i][1] - 1) ^= 1;
					*at(to + reads[i][1]) ^= 1;
					CHECK(!fio_same(kept));
					*at(to + reads[i][1]) ^= 1;
					*at(FIO_BUF + 5) ^= 1;
					CHECK(!fio_same(kept));
					*at(FIO_BUF + 5) ^= 1;
					if (counter)
					{
						put(FIO_COUNT, get(FIO_COUNT) - 1);
						CHECK(!fio_same(kept));
						put(FIO_COUNT, get(FIO_COUNT) + 1);
					}
					put(get(FIO_BASE + 108) + 0xA14u, get(get(FIO_BASE + 108) + 0xA14u) ^ 1u);
					CHECK(!fio_same(kept));
					put(get(FIO_BASE + 108) + 0xA14u, get(get(FIO_BASE + 108) + 0xA14u) ^ 1u);
					put(FIO_FILE + 20, get(FIO_FILE + 20) + 1);
					CHECK(!fio_same(kept));
					put(FIO_FILE + 20, get(FIO_FILE + 20) - 1);
					CHECK(fio_same(kept));
				}
			}

	/* What the hook leaves to the game: the instruction the trap stands
	 * for done, the routine to go on, and not a word of memory written
	 * but the one pushed. */
	{
		static const struct { u32 file, at_, to, bytes, counter, flags; const char *what; } not_taken[] =
		{
			{ FIO_FILE, 0, FIO_TO, 0x800, FIO_COUNT, 2, "the music's flag" },
			{ FIO_FILE, 0, FIO_TO, 0x800, FIO_COUNT, 1, "a flag" },
			{ FIO_FILE, 0, FIO_TO, 0, FIO_COUNT, 0, "no bytes" },
			{ FIO_FILE, 0, FIO_TO, 0x80000000u, FIO_COUNT, 0, "a negative size" },
			{ FIO_FILE, 0xFFFFF800u, FIO_TO, 0x800, FIO_COUNT, 0, "a negative place" },
			{ FIO_FILE, FIO_DATA_BYTES, FIO_TO, 0x800, FIO_COUNT, 0, "past the file's end" },
			{ FIO_FILE, 40u * 2048u, FIO_TO, 0x801, FIO_COUNT, 0, "over the file's last sector" },
			{ FIO_FILE, 0, 0x8CFFF000u, 0x1001, FIO_COUNT, 0, "past the end of memory" },
			{ FIO_FILE, 0, 0xA05F8000u, 0x800, FIO_COUNT, 0, "not main memory" },
			{ FIO_FILE, 0, 0x7C500000u, 0x800, FIO_COUNT, 0, "memory by another name" },
			{ FIO_FILE, 0, FIO_TO, 0x800, 0x00000004u, 0, "a counter that is not in memory" },
			{ FIO_MUSIC, 0, FIO_TO, 0x800, FIO_COUNT, 0, "a file of the music's" },
			{ FIO_FILE + 0x200u, 0, FIO_TO, 0x800, FIO_COUNT, 0, "a file that is not open" },
			{ 0x00000010u, 0, FIO_TO, 0x800, FIO_COUNT, 0, "no file" }
		};

		for (i = 0; i < sizeof(not_taken) / sizeof(not_taken[0]); i++)
		{
			fio_machine(0, 77);
			memcpy(kept, mem, MEM_SIZE);
			put(GEO_STACK - 64, not_taken[i].counter);
			put(GEO_STACK - 60, not_taken[i].flags);
			memcpy(kept + (GEO_STACK - 64 - 0x8C000000u), mem + (GEO_STACK - 64 - 0x8C000000u), 8);
			if (fio_hook(not_taken[i].file, not_taken[i].at_, not_taken[i].to, not_taken[i].bytes,
						not_taken[i].counter, not_taken[i].flags, NULL) != 0)
			{
				printf("FAIL: %s: not left to the game\n", not_taken[i].what);
				fails++;
			}
			put(GEO_STACK - 68, 0);
			CHECK(!memcmp(mem, kept, MEM_SIZE));
			left++;
		}
		/* a counter asking for a seek alone */
		fio_machine(0, 78);
		put(FIO_COUNT, 0xFFFFFFFFu);
		CHECK(fio_hook(FIO_FILE, 0, FIO_TO, 0x800, FIO_COUNT, 0, NULL) == 0 && get(FIO_COUNT) == 0xFFFFFFFFu);
		/* a file whose words are not the disc's: another first sector,
		 * another size */
		fio_machine(0, 79);
		put(FIO_FILE + 8, FIO_DATA + 1);
		CHECK(fio_hook(FIO_FILE, 0, FIO_TO, 0x800, FIO_COUNT, 0, NULL) == 0);
		put(FIO_FILE + 8, FIO_VOLUME + 300);
		CHECK(fio_hook(FIO_FILE, 0, FIO_TO, 0x800, FIO_COUNT, 0, NULL) == 0);
		put(FIO_FILE + 8, FIO_DATA);
		put(FIO_FILE + 16, 40);
		CHECK(fio_hook(FIO_FILE, 0, FIO_TO, 0x800, FIO_COUNT, 0, NULL) == 0);
		/* no buffer where the word says, with a sector not whole (whole
		 * sectors need none) */
		fio_machine(0, 80);
		put(FIO_BUF_AT, 0);
		CHECK(fio_hook(FIO_FILE, 0x10, FIO_TO, 0x800, FIO_COUNT, 0, NULL) == 0);
		CHECK(fio_hook(FIO_FILE, 0, FIO_TO, 0x800, FIO_COUNT, 0, NULL) == 1);
		/* queues that are not where the game has them */
		fio_machine(0, 81);
		put(FIO_BASE + 112, 0);
		CHECK(fio_hook(FIO_FILE, 0, FIO_TO, 0x800, FIO_COUNT, 0, NULL) == 0);
		left += 6;
	}

	/* A read of the game's own still on its way (a state saved in the
	 * middle of a load with the option off): the next is the game's too,
	 * behind it, and when the queue is empty again the hook's. With the
	 * music's pieces alone in the queue the read is the hook's. */
	for (music = 0; music < 2; music++)
	{
		u32 stack[2];

		fio_machine((int)music, 90);
		stack[0] = FIO_COUNT; stack[1] = 0;
		fio_call(FIO_READ, FIO_FILE, 0x60, FIO_TO, 0x3000, stack, 2);
		CHECK(get(FIO_QA + 8) + get(FIO_QB + 8) > 0);
		CHECK(fio_hook(FIO_FILE, 0x4000, FIO_TO + 0x8000u, 0x1000, FIO_COUNT + 4, 0, NULL) == 0);
		while (fio_drive.busy)
			fio_drive_end();
		for (k = 0; music && (get(FIO_QA + 8) || get(FIO_QB + 8)) && k < 64; k++)
			fio_stream(k);
		CHECK(get(FIO_COUNT) == 1 && get(FIO_QA + 8) == 0 && get(FIO_QB + 8) == 0);
		CHECK(fio_hook(FIO_FILE, 0x4000, FIO_TO + 0x8000u, 0x1000, FIO_COUNT + 4, 0, NULL) == 1 && get(FIO_COUNT + 4) == 1);
	}
	fio_machine(1, 91);
	{
		u32 stack[4];

		stack[0] = FIO_COUNT + 8; stack[1] = FIO_COUNT + 8; stack[2] = 2; stack[3] = 0;
		fio_call(FIO_PIECE, FIO_MUSIC, 0, FIO_TUNE, 0x1000, stack, 4);
		CHECK(fio_drive.busy && get(FIO_QA + 20) == FIO_MUSIC);
		CHECK(fio_hook(FIO_FILE, 0x60, FIO_TO, 0x1234, FIO_COUNT, 0, NULL) == 1 && get(FIO_COUNT) == 1);
		CHECK(*at(FIO_TO) == fio_byte(FIO_DATA, 0x60) && *at(FIO_TO + 0x1233u) == fio_byte(FIO_DATA + 2, 0x293));
		/* (the music's read ends as it would have, into its own memory) */
		while (fio_drive.busy)
			fio_drive_end();
		CHECK(get(FIO_COUNT + 8) == 1 && *at(FIO_TUNE + 0x7FFu) == fio_byte(FIO_SONG, 0x7FF));
	}

	/* A sector the image cannot give, in the middle of a read: the hook
	 * leaves the read to the game, whose own then makes the memory what
	 * it makes it without the hook. */
	fio_machine(0, 92);
	put(FIO_COUNT, 0);
	g0 = fio_game(FIO_FILE, 0x60, FIO_TO, 0x2345, FIO_COUNT, 0, NULL);
	memcpy(kept, mem, MEM_SIZE);
	fio_machine(0, 92);
	put(FIO_COUNT, 0);
	fio_no_sector = FIO_DATA + 2;
	CHECK(fio_hook(FIO_FILE, 0x60, FIO_TO, 0x2345, FIO_COUNT, 0, NULL) == 0 && get(FIO_COUNT) == 0);
	fio_no_sector = 0;
	put(GEO_STACK - 68, 0);
	CHECK(fio_game(FIO_FILE, 0x60, FIO_TO, 0x2345, FIO_COUNT, 0, NULL) == g0 && fio_same(kept));
	left++;

	/* The screen before a fight: its wait gone by, and nothing else of
	 * its count touched; the instruction the trap stands for done. */
	{
		static const u32 turns[][2] =
		{
			{ 0xFFFFFFFFu, 0xFFFFFFFFu }, { 0, 0 }, { 1, 1 }, { 2, 42 }, { 3, 41 }, { 20, 42 }, { 39, 41 }, { 40, 42 }, { 41, 41 },
			{ 42, 42 }, { 43, 43 }, { 44, 44 }, { 52, 52 }, { 53, 53 }, { 1000, 1000 }
		};
		unsigned on_;

		for (on_ = 0; on_ < 2; on_++)
		{
			fio_on((int)on_);
			for (i = 0; i < sizeof(turns) / sizeof(turns[0]); i++)
			{
				Sh4Context x;

				fio_machine(0, 93);
				put(0x8C24A588u, turns[i][0]);
				memcpy(kept, mem, MEM_SIZE);
				memset(&x, 0, sizeof(x));
				x.r[14] = 0x12345678u;
				x.r[15] = GEO_STACK - 64;
				x.pr = GEO_BACK;
				CHECK(sc->trap(0, 0x8C039EE0u, &x) == 1 && x.pc == 0x8C039EE2u && x.r[15] == GEO_STACK - 68
						&& get(GEO_STACK - 68) == 0x12345678u && x.pr == GEO_BACK);
				CHECK(get(0x8C24A588u) == (on_ ? turns[i][1] : turns[i][0]));
				put(0x8C24A588u, turns[i][0]);
				put(GEO_STACK - 68, 0);
				CHECK(!memcmp(mem, kept, MEM_SIZE));
			}
		}
	}

	/* The option off, a real disc in a drive, a disc with no directory:
	 * the game's own words are the table, and a trap still met (a state
	 * saved with the option on) is the game's routine. */
	fio_on(0);
	fio_machine(0, 94);
	CHECK(!pdc_patch_fast_io() && fio_hook(FIO_FILE, 0, FIO_TO, 0x800, FIO_COUNT, 0, NULL) == 0);
	pdc_patch_manager_vblank();
	CHECK(_vmem_ReadMem16(FIO_READ) == fio_code[0] && _vmem_ReadMem16(0x8C039EE0u) == 0x2FE6);
	pdc_patch_disc_opened(fio_disc_sector, NULL, FIO_VOLUME, FIO_VOLUME + 400, 1);
	fio_on(1);
	fio_machine(0, 95);
	CHECK(pdc_patch_disc_files() == 0 && !pdc_patch_manager_fast_io() && !pdc_patch_fast_io());
	CHECK(fio_hook(FIO_FILE, 0, FIO_TO, 0x800, FIO_COUNT, 0, NULL) == 0);
	/* (a disc put in while the game runs with the option on, that is a
	 * real one: the hook asks at every call) */
	pdc_patch_disc_opened(fio_disc_sector, NULL, FIO_VOLUME, FIO_VOLUME + 400, 0);
	fio_on(1);
	fio_machine(0, 96);
	CHECK(fio_hook(FIO_FILE, 0, FIO_TO, 0x800, FIO_COUNT, 0, NULL) == 1);
	pdc_patch_disc_opened(fio_disc_sector, NULL, FIO_VOLUME, FIO_VOLUME + 400, 1);
	fio_machine(0, 96);
	CHECK(fio_hook(FIO_FILE, 0, FIO_TO, 0x800, FIO_COUNT, 0, NULL) == 0);
	pdc_patch_disc_closed();
	pdc_patch_disc_read = NULL;
	fio_on(0);
	left += 3;
	printf("sc_test: fast i/o: %lu reads the game's memory word for word (%lu instructions of the game's, %lu turns of the music's stream, %lu reads of the image), %lu left to the game\n",
			taken, geo_ran - ran, moved, fio_reads, left);
}

int main(int argc, char **argv)
{
	host_default_nan();
	mem = (u8 *)malloc(MEM_SIZE);
	other_mem = (u8 *)malloc(MEM_SIZE);
	kept_mem = (u8 *)malloc(MEM_SIZE);
	lz_after = (u8 *)malloc(MEM_SIZE);
	if (!mem || !other_mem || !kept_mem || !lz_after)
		return 1;
	memset(&ip_meta, ' ', sizeof(ip_meta));
	/* (the disc's streams alone: sc_disc.sh) */
	if (argc == 4 && !strcmp(argv[1], "lz"))
		return lz_disc(argv[2], argv[3]) | geo_disc(argv[2], argv[3]);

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
	bones(90, 0);
	bones(90, 1);
	bones(120, 0);
	bones(120, 1);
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
	geo_tests();
	fio_tests();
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
