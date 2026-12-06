#include <string.h>

#include "patch_manager.h"
#include "hw/sh4/sh4_if.h"

/* T38706M V1.002. FPS Unlock and Code Optimizations: docs/patch-ika.md
 *
 * The game steps everything it has once a vertical blank, with no time
 * step, and its patterns, its score and its replays depend on each step
 * being the one the game makes at its own rate. So it is stepped sixty
 * times a second at every rate, each step with the draw the game makes
 * after it, and the pictures a faster display shows are drawn by the
 * game's own draw functions a second time, from the state at the
 * picture's time, with everything that draw changes put back after it.
 *
 * The main loop (0x8C056B9A) calls, once a vertical blank: the pads'
 * read (0x8C041EC8), the frame (0x8C066B84), the wait for the next
 * vertical blank (0x8C011272) and the disc drive's state (0x8C04196A).
 * The frame is, for every screen the game has (0x8C066644): the tasks
 * of lists 0 to 5 stepped (0x8C066DDC), the scene begun (0x8C011344),
 * the tasks of the lists drawn (0x8C066E38), the scene ended
 * (0x8C011484). A task is a block of the game's heap: its step, draw
 * and end functions at 4, 8 and 12, the task after it at 20, its own
 * state from 24 on. The draws take random numbers from the generator
 * the steps use, write variables the steps read, and take and give
 * back blocks of the heap.
 *
 * Calls of the loop and the frame are sent to trap opcodes put in the
 * padding after the function at 0x8C037020, by their words in the
 * literal pools (trap(), below):
 *
 * - the pads' read, the frame and the drive's state are called on the
 *   vertical blanks that complete a sixtieth of a second (every second
 *   one at 120 Hz, two of three at 90 Hz);
 * - when the frame comes to end its scene, the step's own draw is
 *   done, as at the game's own rate. If the picture's time is before
 *   the step's (one of two steps' at 120 Hz, two of three at 90 Hz
 *   are a half, two thirds and one third of a step before), the heap's
 *   blocks, the tasks and the game's variables are set aside, each
 *   number in a task's state that moved the same way in the last two
 *   steps is put where it was at the picture's time, and the frame is
 *   entered again where it begins its scene and draws: the scene begun
 *   again leaves out what the first draw put in it. When that draw
 *   comes to end the scene, what was set aside is put back;
 * - on a vertical blank without a step the frame is entered where it
 *   draws, the same way, with nothing moved: the picture of the state
 *   as it is;
 * - the wait the game's other loops call (loading, the changes of
 *   screen) returns on a vertical blank that completes a sixtieth.
 *
 * At 60 nothing of the game is changed: the display is at 60 Hz. */

#define TRAP_PADS    0x8C037042u
#define TRAP_FRAME   0x8C037044u
#define TRAP_DRAWN   0x8C037046u
#define TRAP_END     0x8C037048u
#define TRAP_WAIT    0x8C03704Au
#define TRAP_WAITED  0x8C03704Cu
#define TRAP_SERVICE 0x8C03704Eu

#define GAME_PADS        0x8C041EC8u
#define GAME_SERVICE     0x8C04196Au  /* the loop's last call: the disc drive's state */
#define GAME_FRAME       0x8C066B84u
#define GAME_FRAME_BACK  0x8C056BA6u  /* the loop, after its call of the frame */
#define GAME_DRAW_PAUSED 0x8C0666F4u  /* the frame of the paused game, past its step */
#define GAME_DRAW        0x8C066764u  /* the frame, past its step */
#define GAME_SCENE_END   0x8C011484u
#define GAME_WAIT        0x8C037080u
#define GAME_WAIT_THUNK  0x8C011272u

#define VAR_VBLANKS  0x8C10BFC8u  /* the library's count of vertical blanks */
#define VAR_FRAMES   0x8C15C524u  /* the frames the game has run */
#define VAR_SCREEN   0x8C15C564u  /* 0: the tasks run; else a change of screen is due */
#define VAR_PAUSE    0x8C15C578u  /* 1: the game is paused, list 6 is stepped and drawn */
#define VAR_PAUSED   0x8C15C574u  /* who paused the game: the three counts stand still */
#define VAR_STEPS    0x8C15C528u  /* the frames not paused */
/* The game's own variables, to the end of what its start clears: its
 * draws write some that its steps read. (Below them are those of the
 * disc's file streams, which a thread of their own writes.) */
#define VARS_BEGIN   0x8C15C4F0u
#define VARS_END     0x8C1EA4F8u
#define VAR_COUNT_A  0x8C15C51Cu
#define VAR_COUNT_B  0x8C15C510u
#define VAR_COUNT_C  0x8C15C514u
#define VAR_LISTS    0x8C15C594u  /* seven lists of tasks: first, last */

#define RAM_BASE 0x8C000000u
#define RAM_MASK 0x00FFFFFFu

/* The game's own words, and the traps: they stay with the option off,
 * where each does what the call it took did, so that a state saved with
 * the option on, which may hold a return to one, goes on. */
#define TRAPS \
	{TRAP_PADS,   PDC_PATCH_TRAP, 16}, {TRAP_FRAME, PDC_PATCH_TRAP, 16}, \
	{TRAP_DRAWN,  PDC_PATCH_TRAP, 16}, {TRAP_END,   PDC_PATCH_TRAP, 16}, \
	{TRAP_WAIT,   PDC_PATCH_TRAP, 16}, {TRAP_WAITED, PDC_PATCH_TRAP, 16}, \
	{TRAP_SERVICE, PDC_PATCH_TRAP, 16}

static const pdc_patch_write_t writes_off[] =
{
	TRAPS,
	{0x8C056CC4u, GAME_PADS,        32},
	{0x8C056CC8u, GAME_FRAME,       32},
	{0x8C056CCCu, GAME_WAIT_THUNK,  32},
	{0x8C056CD0u, GAME_SERVICE,     32},
	{0x8C0668F8u, GAME_SCENE_END,   32},
	{0x8C011324u, GAME_WAIT,        32}
};

static const pdc_patch_write_t writes_on[] =
{
	TRAPS,
	{0x8C056CC4u, TRAP_PADS,  32},
	{0x8C056CC8u, TRAP_FRAME, 32},
	{0x8C056CCCu, GAME_WAIT,  32},
	{0x8C056CD0u, TRAP_SERVICE, 32},
	{0x8C0668F8u, TRAP_END,   32},
	{0x8C011324u, TRAP_WAIT,  32}
};

static const pdc_patch_write_t *fps_unlock(unsigned fps, size_t *count)
{
	switch (fps)
	{
		case 0:
		case 60:
			/* (60: the display at 60 Hz, the game as it is) */
			*count = sizeof(writes_off) / sizeof(writes_off[0]);
			return writes_off;
		case 90:
		case 120:
			*count = sizeof(writes_on) / sizeof(writes_on[0]);
			return writes_on;
		default:
			break;
	}
	*count = 0;
	return NULL;
}

/* The library's wait for the vertical blank (0x8C037080) spins: until
 * the interrupt has counted one more, it calls two of its callbacks,
 * which the game leaves empty, and counts a time-out down. The first
 * call becomes SLEEP: the SH4 stands still until an interrupt, and the
 * loop looks at the count again after each. */
static const pdc_patch_write_t idle_on[] =
{
	{0x8C0370BAu, 0x001B, 16},  /* jsr @r14   -> sleep */
	{0x8C0370BCu, 0x0009, 16}   /* mov #7,r4  -> nop */
};

static const pdc_patch_write_t idle_off[] =
{
	{0x8C0370BAu, 0x4E0B, 16},
	{0x8C0370BCu, 0xE407, 16}
};

static const pdc_patch_write_t *idle_loops(int on, size_t *count)
{
	*count = sizeof(idle_on) / sizeof(idle_on[0]);
	return on ? idle_on : idle_off;
}

/* A vertical blank with a step has the step, its own draw and the
 * picture's in 1/fps s: twice the draw in two thirds (90) or half (120)
 * of the time. The game's frame takes a fifth of a sixtieth in the
 * first stage, up to a third (docs/patch-ika.md); this leaves it the
 * room it has at its own rate. With the idle loop asleep the SH4's
 * speed costs nothing while the game waits. */
static unsigned cpu_percent(unsigned fps)
{
	return fps == 120 ? 300 : fps == 90 ? 250 : 100;
}

/* ---- main memory ---- */

static u8 *ram;

static u32 rd32(u32 a)
{
	const u8 *p = ram + (a & RAM_MASK);
	return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static void wr32(u32 a, u32 v)
{
	u8 *p = ram + (a & RAM_MASK);
	p[0] = (u8)v;
	p[1] = (u8)(v >> 8);
	p[2] = (u8)(v >> 16);
	p[3] = (u8)(v >> 24);
}

static int in_ram(u32 a)
{
	return (a & ~RAM_MASK) == RAM_BASE && (a & 3) == 0 && (a & RAM_MASK) >= 0x10000u;
}

/* ---- the time of a vertical blank ----
 *
 * Vertical blank p shows the game 60 * p / fps steps in: a step is made
 * on those a sixtieth is completed in, and what is left of the time is
 * how far the picture is from the step before to this one. */

static unsigned sixtieths(unsigned fps, u32 p)
{
	return fps > 60 ? (unsigned)((60u * (p % fps)) % fps) : 0;
}

static int steps(unsigned fps, u32 p)
{
	return fps <= 60 || sixtieths(fps, p) != 0;
}

/* ---- the tasks' states ---- */

#define KEPT_TASKS  2048
#define KEPT_BYTES  0x80000
#define KEPT_HASH   4096
#define TASK_BYTES  0x1000

typedef struct kept_task
{
	u32 at, step, draw, bytes, data;
} kept_task_t;

typedef struct kept
{
	u32 frame;      /* VAR_FRAMES when it was made */
	u32 vblank;     /* VAR_VBLANKS when it was made */
	int made;
	unsigned count, used;
	kept_task_t task[KEPT_TASKS];
	u16 hash[KEPT_HASH];
	u8 data[KEPT_BYTES];
} kept_t;

/* As the last two steps found them, and as the draw being made for a
 * picture alone found them */
static kept_t kept[2], aside;
static u8 aside_vars[VARS_END - VARS_BEGIN];
static unsigned kept_now;       /* which of the two is the newer */
/* 0: the frame as the game runs it; 1: a picture's own draw is running;
 * 2: it is over */
static int pass;
/* what draw_again() has taken off the frame's counts: 1 the three, 2
 * the count of frames not paused */
static int counts;
static u32 drawn_frame;         /* VAR_FRAMES of the last frame drawn after its step */
static int drawn_made;

/* The bytes of a task, links and functions and its own state: its
 * block's, less the heap's 32 */
static u32 task_bytes(u32 task)
{
	const u32 units = rd32(task - 32 + 4);

	if (units < 2 || units > TASK_BYTES / 32)
		return 0;
	return units * 32 - 32;
}

static unsigned hash_of(u32 at)
{
	return (unsigned)(((at >> 5) * 2654435761u) >> 20) & (KEPT_HASH - 1);
}

static const kept_task_t *kept_find(const kept_t *k, u32 at)
{
	unsigned h = hash_of(at);

	while (k->hash[h])
	{
		const kept_task_t *t = &k->task[k->hash[h] - 1];

		if (t->at == at)
			return t;
		h = (h + 1) & (KEPT_HASH - 1);
	}
	return NULL;
}

static void keep(kept_t *k)
{
	unsigned list;

	k->frame     = rd32(VAR_FRAMES);
	k->vblank    = rd32(VAR_VBLANKS);
	k->made      = 1;
	k->count     = 0;
	k->used      = 0;
	memset(k->hash, 0, sizeof(k->hash));
	for (list = 0; list < 7; list++)
	{
		u32 task = rd32(VAR_LISTS + 8 * list);

		while (in_ram(task) && k->count < KEPT_TASKS)
		{
			const u32 bytes = task_bytes(task);
			kept_task_t *t = &k->task[k->count];
			unsigned h = hash_of(task);

			if (bytes && k->used + bytes <= KEPT_BYTES && (task & RAM_MASK) + bytes <= RAM_MASK + 1)
			{
				t->at    = task;
				t->step  = rd32(task + 4);
				t->draw  = rd32(task + 8);
				t->bytes = bytes;
				t->data  = k->used;
				memcpy(k->data + k->used, ram + (task & RAM_MASK), bytes);
				k->used += bytes;
				while (k->hash[h])
					h = (h + 1) & (KEPT_HASH - 1);
				k->hash[h] = (u16)(++k->count);
			}
			task = rd32(task + 20);
		}
	}
}

/* The heap (0x8C043FB2): its blocks one after the other from
 * HEAP_BASE, each with the block after it on the free list and its size
 * in 32 bytes in its first two words. A draw that takes or gives back
 * a block changes those and nothing else of the heap's. */
#define HEAP_LIST   0x8C1106F8u  /* the free list's first block, a size of 0 */
#define HEAP_ROVER  0x8C110718u
#define HEAP_BASE   0x8C11071Cu
#define HEAP_SIZE   0x8C110720u
#define HEAP_BLOCKS 8192

static struct { u32 at, next, units; } aside_heap[HEAP_BLOCKS];
static unsigned aside_heap_count;
static u32 aside_heap_words[3];

static int heap_aside(void)
{
	const u32 base = rd32(HEAP_BASE), size = rd32(HEAP_SIZE);
	u32 at = base;

	aside_heap_count = 0;
	if (!in_ram(base) || size > RAM_MASK + 1 - (base & RAM_MASK))
		return 0;
	while (at - base < size)
	{
		const u32 units = rd32(at + 4);

		if (!units || units > (size - (at - base)) / 32 || aside_heap_count == HEAP_BLOCKS)
			return 0;
		aside_heap[aside_heap_count].at    = at;
		aside_heap[aside_heap_count].next  = rd32(at);
		aside_heap[aside_heap_count].units = units;
		aside_heap_count++;
		at += units * 32;
	}
	aside_heap_words[0] = rd32(HEAP_LIST);
	aside_heap_words[1] = rd32(HEAP_LIST + 4);
	aside_heap_words[2] = rd32(HEAP_ROVER);
	return 1;
}

/* What a picture's own draw has changed, as it was */
static void put_back(void)
{
	unsigned i;

	if (pass != 1 || !ram)
		return;
	for (i = 0; i < aside_heap_count; i++)
	{
		wr32(aside_heap[i].at, aside_heap[i].next);
		wr32(aside_heap[i].at + 4, aside_heap[i].units);
	}
	wr32(HEAP_LIST, aside_heap_words[0]);
	wr32(HEAP_LIST + 4, aside_heap_words[1]);
	wr32(HEAP_ROVER, aside_heap_words[2]);
	for (i = 0; i < aside.count; i++)
	{
		const kept_task_t *t = &aside.task[i];

		memcpy(ram + (t->at & RAM_MASK), aside.data + t->data, t->bytes);
	}
	memcpy(ram + (VARS_BEGIN & RAM_MASK), aside_vars, sizeof(aside_vars));
}

/* The state a picture's own draw finds, kept for put_back(): the heap's
 * blocks, the tasks, the game's variables. 0 when the heap is not as it
 * is known: no such draw is made then. */
static int set_aside(void)
{
	if (!heap_aside())
		return 0;
	keep(&aside);
	memcpy(aside_vars, ram + (VARS_BEGIN & RAM_MASK), sizeof(aside_vars));
	pass   = 1;
	counts = 0;
	return 1;
}

static u32 word_at(const u8 *p)
{
	return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

/* A word that holds a number: nothing, or a float no smaller than
 * 2^-25 and no larger than 2^23 */
static int is_number(u32 w)
{
	const u32 e = (w >> 23) & 0xFF;

	return (w << 1) == 0 || (e >= 0x66 && e <= 0x96);
}

static float as_float(u32 w)
{
	float f;

	memcpy(&f, &w, sizeof(f));
	return f;
}

/* The tasks' numbers put @part of @of of the way from the step before
 * to the one just made: those that went the same way in the step
 * before that, and no more than four times as far. Returns how many. */
static unsigned between(unsigned part, unsigned of)
{
	const kept_t *was = &kept[kept_now];
	const kept_t *before = &kept[kept_now ^ 1];
	const float t = (float)part / (float)of;
	unsigned list, tasks = 0, words = 0;

	if (!was->made || !before->made || was->vblank != rd32(VAR_VBLANKS)
			|| before->frame + 1 != was->frame)
		return 0;
	for (list = 0; list < 7; list++)
	{
		u32 task = rd32(VAR_LISTS + 8 * list);

		for (; in_ram(task) && tasks < KEPT_TASKS; task = rd32(task + 20), tasks++)
		{
			const kept_task_t *a = kept_find(was, task);
			const kept_task_t *b = kept_find(before, task);
			const u32 step = rd32(task + 4), draw = rd32(task + 8);
			u8 *now;
			u32 i;

			if (!a || !b || a->step != step || b->step != step || a->draw != draw
					|| b->draw != draw || a->bytes != b->bytes
					|| a->bytes != task_bytes(task))
				continue;
			now = ram + (task & RAM_MASK);
			for (i = 24; i + 4 <= a->bytes; i += 4)
			{
				const u32 w2 = word_at(now + i);
				const u32 w1 = word_at(was->data + a->data + i);
				u32 w0, w, x, mask;
				float f0, f1, f2, d, d0;

				if (w2 == w1 || !is_number(w2) || !is_number(w1))
					continue;
				w0 = word_at(before->data + b->data + i);
				if (w0 == w1 || !is_number(w0))
					continue;
				f0 = as_float(w0);
				f1 = as_float(w1);
				f2 = as_float(w2);
				d  = f2 - f1;
				d0 = f1 - f0;
				/* the same way as in the step before, between a quarter of
				 * as far and four times as far */
				if (d > 0 ? !(d0 > 0 && d <= 4 * d0 && d0 <= 4 * d)
						: !(d0 < 0 && d >= 4 * d0 && d0 >= 4 * d))
					continue;
				/* The bytes below the lowest one that changed stay: a word
				 * of smaller numbers that passes for a float keeps those
				 * of them that stood still, and the one that moved is
				 * between where it was and where it is. */
				x    = w1 ^ w2;
				mask = (x & 0xFF) ? 0 : (x & 0xFF00) ? 0xFF : (x & 0xFF0000) ? 0xFFFF : 0xFFFFFF;
				if (mask == 0xFFFFFF)
					continue;
				f1 += d * t;
				memcpy(&w, &f1, sizeof(w));
				w = (w & ~mask) | (w2 & mask);
				if (w == w2)
					continue;
				wr32(task + i, w);
				words++;
			}
		}
	}
	return words;
}

/* What the end of the frame counts, taken off before it runs again */
static void uncount(void)
{
	if (counts & 1)
	{
		wr32(VAR_COUNT_A, rd32(VAR_COUNT_A) - 1);
		wr32(VAR_COUNT_B, rd32(VAR_COUNT_B) - 1);
		wr32(VAR_COUNT_C, rd32(VAR_COUNT_C) - 1);
	}
	if (counts & 2)
		wr32(VAR_STEPS, rd32(VAR_STEPS) - 1);
}

/* The frame entered where it draws, as the game is: paused, or not */
static void draw_again(Sh4Context *cpu)
{
	const int paused = ram[VAR_PAUSE & RAM_MASK] == 1;

	counts  = (ram[VAR_PAUSED & RAM_MASK] == 0 ? 1 : 0) | (paused ? 0 : 2);
	cpu->pc = paused ? GAME_DRAW_PAUSED : GAME_DRAW;
	uncount();
}

/* ---- the traps ---- */

static int trap(unsigned fps, u32 pc, Sh4Context *cpu)
{
	u32 p;

	if (pc < TRAP_PADS || pc > TRAP_SERVICE)
		return 0;
	ram = pdc_patch_ram(RAM_BASE);
	p   = rd32(VAR_VBLANKS);
	switch (pc)
	{
		case TRAP_PADS:
			cpu->pc = steps(fps, p) ? GAME_PADS : cpu->pr;
			break;
		case TRAP_FRAME:
			put_back();
			pass = 0;
			if (steps(fps, p))
			{
				if (fps > 60)
				{
					/* (the same step again, from a state loaded, takes the
					 * place of its first time: the step before stays) */
					if (!kept[kept_now].made || kept[kept_now].frame != rd32(VAR_FRAMES))
						kept_now ^= 1;
					keep(&kept[kept_now]);
				}
				cpu->pc = GAME_FRAME;
			}
			else if (ram[VAR_SCREEN & RAM_MASK] == 0 && drawn_made
					&& drawn_frame + 1 == rd32(VAR_FRAMES) && set_aside())
			{
				/* the picture of the state as it is */
				cpu->r[15] -= 4;
				wr32(cpu->r[15], TRAP_DRAWN);
				draw_again(cpu);
			}
			else
			{
				cpu->r[0] = 0;
				cpu->pc   = cpu->pr;
			}
			break;
		case TRAP_DRAWN:
			cpu->r[0] = 0;
			cpu->pr   = GAME_FRAME_BACK;
			cpu->pc   = GAME_FRAME_BACK;
			break;
		case TRAP_END:
			cpu->pc = GAME_SCENE_END;
			if (pass == 1)
			{
				put_back();
				pass = 2;
			}
			else if (pass == 0 && fps > 60)
			{
				/* The step's own draw is done, as the game makes it. With
				 * the picture's time before the step's, the scene is begun
				 * again and drawn from the state at that time. */
				drawn_frame = rd32(VAR_FRAMES);
				drawn_made  = 1;
				pass        = 2;
				if (steps(fps, p) && sixtieths(fps, p) && set_aside())
				{
					if (between(sixtieths(fps, p), fps))
						draw_again(cpu);
					else
						pass = 2;
				}
			}
			break;
		case TRAP_SERVICE:
			/* (after the wait: the vertical blank the next turn is for) */
			if (steps(fps, p))
				cpu->pc = GAME_SERVICE;
			else
			{
				cpu->r[0] = 0;
				cpu->pc   = cpu->pr;
			}
			break;
		case TRAP_WAIT:
			if (fps > 60)
			{
				cpu->r[15] -= 4;
				wr32(cpu->r[15], cpu->pr);
				cpu->pr = TRAP_WAITED;
			}
			cpu->pc = GAME_WAIT;
			break;
		case TRAP_WAITED:
			if (steps(fps, p))
			{
				cpu->pr     = rd32(cpu->r[15]);
				cpu->r[15] += 4;
				cpu->pc     = cpu->pr;
			}
			else
				cpu->pc = GAME_WAIT;
			break;
		default:
			return 0;
	}
	return 1;
}

/* A state saved while a picture's own draw runs (a frame that took
 * longer than its vertical blank) has the state as it is, with the
 * counts the rest of that frame will add taken off; here the draw goes
 * on to its end, where all of it is put back. */
static void settle(void)
{
	if (pass != 1)
		return;
	put_back();
	uncount();
}

const pdc_patch_title_t pdc_patch_title_ika =
{
	"T38706M", "V1.002", "patch_ika_fps_unlock",
	fps_unlock, cpu_percent, idle_loops, "patch_ika_code_opt", NULL, NULL, trap, settle
};
