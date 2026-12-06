/* T1401N's FPS Unlock (core/patch/patch_sc.c), by itself and with no
 * disc: its tables, how many of a rate's turns step the fight, what a
 * picture between two steps is drawn from and that the step's own state
 * is back after it, what a picture writes of the game's own variables
 * (kept once a step), the lists' ends for a picture without a step, a
 * view that jumps; that a state saved at any moment of a turn holds the
 * step's own memory, that nothing kept is used after a state is loaded,
 * that a turn goes by nothing but the state's own words (a frontend that
 * runs ahead), what is and is not put between two steps of memory taken
 * from the disc's own fight, and what happens past each bound
 * (sh tools/patch/sc_run.sh). */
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
#define ENDS    0x8C010194u
#define BLANKS  0x8C24A904u
#define WARM    16          /* steps after a load whose pictures are the steps' own */
#define CAVE    0x8C010118u
#define CAVE_END 0x8C010188u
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
 * its calls and at the vertical blank only.) And the turns after it are
 * drawn as if no state had been saved. */
static void settled(unsigned fps)
{
	unsigned at, saves = 0, standing = 0;

	for (at = 0; at < 4; at++)
	{
		unsigned step = 0, n, mixed = 0;

		fresh();
		putf(OWN, place(0));
		for (n = 0; n < fps; n++)
		{
			int stepped;

			if (at == 0)
			{
				sc->settle();
				CHECK(getf(OWN) == place(step));
				saves++;
			}
			stepped = turn(fps);
			if (stepped)
				putf(OWN, place(++step));
			if (at == 1)
			{
				sc->settle();
				CHECK(getf(OWN) == place(step));
				saves++;
			}
			sc->call(fps, 2);
			if (getf(OWN) != place(step))
			{
				mixed++;
				CHECK(near(getf(OWN), place(step - 1) + 0.5f * part_of(fps)));
			}
			if (at == 2)
			{
				if (getf(OWN) != place(step))
					standing++;
				sc->settle();
				CHECK(getf(OWN) == place(step));
				saves++;
				/* (and once more: nothing is put back twice) */
				sc->settle();
				CHECK(getf(OWN) == place(step));
			}
			sc->call(fps, 3);
			CHECK(getf(OWN) == place(step));
			if (at == 3)
			{
				sc->settle();
				CHECK(getf(OWN) == place(step));
				saves++;
			}
		}
		/* (a save changes nothing of what the next pictures are drawn from) */
		CHECK(mixed >= (fps - 60) * (60 - WARM - 2) / 60);
	}
	CHECK(saves == 4 * fps && standing > 10);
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
static u8 *other_mem, *kept_mem;

static void one_turn(unsigned fps, unsigned *step, float push)
{
	unsigned i;

	/* the vertical blank before the turn, and the game's handler */
	sc->vblank(fps);
	put(BLANKS, get(BLANKS) + 1);
	put(BLANKS + 4, get(BLANKS + 4) + 1);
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
		/* the game's two counts go up sixty times a second */
		CHECK(get(BLANKS) >= 240 - 1 && get(BLANKS) <= 240 + 1);
		CHECK(get(BLANKS + 4) == get(BLANKS));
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

/* Past a bound the picture is the step's own, and nothing is written
 * past anything */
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

		for (i = 0; i < 4; i++)
			put(DESC + 4 + i * 4, 0xACD00020u + i * 0x100000);
		if (stepped)
		{
			step++;
			put(DESC + 4, 0xACD00020u + words * 4);
			for (i = 0; i < 64; i++)
				putf(0x8CD00020u + i * 4, (float)step + (float)i);
			putf(OWN, place(step));
		}
		sc->call(120, 2);
		if (stepped && step > WARM + 1)
		{
			const int list_mixed = getf(0x8CD00020u) != (float)step;
			const int own_mixed = getf(OWN) != place(step);

			if (step <= WARM + 3)
				CHECK(list_mixed && own_mixed);
			else if (step <= WARM + 5)
				CHECK(!list_mixed && own_mixed);
			else
				CHECK(!list_mixed && !own_mixed);
		}
		sc->call(120, 3);
		CHECK(getf(0x8CD00020u) == (float)step);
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

int main(void)
{
	mem = (u8 *)malloc(MEM_SIZE);
	other_mem = (u8 *)malloc(MEM_SIZE);
	kept_mem = (u8 *)malloc(MEM_SIZE);
	if (!mem || !other_mem || !kept_mem)
		return 1;
	memset(&ip_meta, ' ', sizeof(ip_meta));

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
	load(90, 1);
	load(120, 1);
	load(120, 0);
	ahead(90);
	ahead(120);
	cut();
	lists();
	chooser();
	colour();
	bounds();
	undo();
	/* at 60 and off the patch's side does nothing */
	fresh();
	sc->call(60, 1);
	sc->vblank(60);
	CHECK(get(FLAG) == 0 && get(ACC) == 0);

	free(mem);
	free(other_mem);
	free(kept_mem);
	if (fails)
	{
		printf("sc_test: %d FAILED\n", fails);
		return 1;
	}
	printf("sc_test: ok\n");
	return 0;
}
