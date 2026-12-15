#include <string.h>
#include <math.h>

#include "patch_manager.h"
#include "hw/sh4/sh4_if.h"
#include "hw/sh4/sh4_sched.h"
#include "hw/sh4/sh4_mem.h"
#include "hw/sh4/sh4_fmac.h"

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
 *   number a task's draw function is known to draw from (the table of
 *   fields, below) that moved the same way in the last two steps is put
 *   where it was at the picture's time, and the frame is
 *   entered again where it begins its scene and draws: the scene begun
 *   again leaves out what the first draw put in it. When that draw
 *   comes to end the scene, what was set aside is put back;
 * - on a vertical blank without a step the frame is entered where it
 *   draws, the same way, with nothing moved: the picture of the state
 *   as it is;
 * - the wait the game's other loops call (loading, the changes of
 *   screen) returns on a vertical blank that completes a sixtieth.
 *
 * - the rings of explosions are drawn from points in a block of the
 *   heap beside their task: those are put between two steps and put
 *   back as the task's fields are (side_types, below);
 * - where the stock game slows down - a turn that takes it more than a
 *   vertical blank - the steps can be held back by the sixtieths it
 *   loses (the ledger, below; off as the title ships).
 *
 * At 60 nothing of the game is changed: the display is at 60 Hz. */

#define TRAP_PADS    0x8C037042u
#define TRAP_FRAME   0x8C037044u
#define TRAP_DRAWN   0x8C037046u
#define TRAP_END     0x8C037048u
#define TRAP_WAIT    0x8C03704Au
#define TRAP_WAITED  0x8C03704Cu
#define TRAP_SERVICE 0x8C03704Eu
#define TRAP_LOOP    0x8C037050u
/* (three more, in the padding before that function's constants) */
#define TRAP_READ    0x8C036FFCu
#define TRAP_READ_END 0x8C036FFEu
#define TRAP_READ2   0x8C036FFAu

#define GAME_PADS        0x8C041EC8u
#define GAME_SERVICE     0x8C04196Au  /* the loop's last call: the disc drive's state */
#define GAME_FRAME       0x8C066B84u
#define GAME_FRAME_BACK  0x8C056BA6u  /* the loop, after its call of the frame */
#define GAME_DRAW_PAUSED 0x8C0666F4u  /* the frame of the paused game, past its step */
#define GAME_DRAW        0x8C066764u  /* the frame, past its step */
#define GAME_SCENE_END   0x8C011484u
#define GAME_WAIT        0x8C037080u
#define GAME_WAIT_THUNK  0x8C011272u
#define GAME_READ        0x8C04101Au  /* the library's read of a file, done when it returns */
#define GAME_READ2       0x8C041180u  /* ... its other read */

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

/* Four words of padding before the wait (zeros the game never reads),
 * in the game's memory so that a state carries them. MARK is MARK_IS
 * with MARK_FLIGHT while a picture's own draw runs - a state saved in
 * the middle of one (a frame that outlasts its vertical blank) says so
 * to whoever loads it - and with MARK_PICTURED when the last turn of
 * the loop made a picture and no step; the three words after it are the
 * heap's as that draw found them. */
#define MARK          0x8C037070u
#define MARK_IS       0x494B4100u
#define MARK_FLIGHT   1u
#define MARK_PICTURED 2u
#define MARK_TIMED    4u
#define MARK_HELD     8u
#define MARK_READS    16u
#define MARK_FLAGS    31u

/* The ledger of the stock game's slowdown (below): three words of the
 * same padding, after the traps. */
#define LEDGER_HOLD   0x8C037054u  /* MARK_HELD: no step before this sixtieth */
#define LEDGER_SPENT  0x8C037058u  /* the time the stock game's turn has taken so far, in the SH4's cycles */
#define LEDGER_FROM   0x8C03705Cu  /* MARK_TIMED: since when it is being counted (MARK_READS: in a read of the disc) */

#define RAM_BASE 0x8C000000u
#define RAM_MASK 0x00FFFFFFu

/* The game's own words, and the traps: they stay with the option off,
 * where each does what the call it took did, so that a state saved with
 * the option on, which may hold a return to one, goes on. */
#define TRAPS \
	{TRAP_PADS,   PDC_PATCH_TRAP, 16}, {TRAP_FRAME, PDC_PATCH_TRAP, 16}, \
	{TRAP_DRAWN,  PDC_PATCH_TRAP, 16}, {TRAP_END,   PDC_PATCH_TRAP, 16}, \
	{TRAP_WAIT,   PDC_PATCH_TRAP, 16}, {TRAP_WAITED, PDC_PATCH_TRAP, 16}, \
	{TRAP_SERVICE, PDC_PATCH_TRAP, 16}, {TRAP_LOOP, PDC_PATCH_TRAP, 16}, \
	{TRAP_READ,   PDC_PATCH_TRAP, 16}, {TRAP_READ_END, PDC_PATCH_TRAP, 16}, \
	{TRAP_READ2,  PDC_PATCH_TRAP, 16}

/* (Not const: with the option off, a state loaded in the middle of a
 * picture's own draw keeps the trap at that draw's end until it has
 * come to it: scene_end_off().) */
static pdc_patch_write_t writes_off[] =
{
	TRAPS,
	{0x8C056CC4u, GAME_PADS,        32},
	{0x8C056CC8u, GAME_FRAME,       32},
	{0x8C056CCCu, GAME_WAIT_THUNK,  32},
	{0x8C056CD0u, GAME_SERVICE,     32},
	{0x8C0668F8u, GAME_SCENE_END,   32},
	{0x8C011324u, GAME_WAIT,        32},
	{0x8C064BA4u, GAME_READ,        32},
	{0x8C065E50u, GAME_READ,        32},
	{0x8C06717Cu, GAME_READ,        32},
	{0x8C06574Cu, GAME_READ2,       32},
	{0x8C067010u, GAME_READ2,       32}
};

/* Whether the steps are held back where the stock game slows down (the
 * ledger, below). Off as the title ships: the count is an estimate, and
 * what holding by it changes besides the slowdown (a file the game
 * reads while it plays is found a step apart more often) is in
 * docs/patch-ika.md with what was measured with it on. With it off
 * nothing is counted, the game's reads are not sent through the traps
 * and no step is held: the game is paced without it. (Not static: the
 * title's test turns it on.) */
extern int pdc_patch_ika_slowdown;
int pdc_patch_ika_slowdown = 0;

/* (Not const: its last five, the game's calls of the library's reads,
 * are the game's own words while the slowdown is off.) */
#define READ_WRITES 5
static pdc_patch_write_t writes_on[] =
{
	TRAPS,
	{0x8C056CC4u, TRAP_PADS,  32},
	{0x8C056CC8u, TRAP_FRAME, 32},
	{0x8C056CCCu, TRAP_LOOP,  32},
	{0x8C056CD0u, TRAP_SERVICE, 32},
	{0x8C0668F8u, TRAP_END,   32},
	{0x8C011324u, TRAP_WAIT,  32},
	{0x8C064BA4u, TRAP_READ,  32},
	{0x8C065E50u, TRAP_READ,  32},
	{0x8C06717Cu, TRAP_READ,  32},
	{0x8C06574Cu, TRAP_READ2, 32},
	{0x8C067010u, TRAP_READ2, 32}
};

/* What the option off writes at the frame's call of the scene's end */
static void scene_end_off(u32 value)
{
	size_t i;

	for (i = 0; i < sizeof(writes_off) / sizeof(writes_off[0]); i++)
		if (writes_off[i].address == 0x8C0668F8u)
			writes_off[i].value = value;
}

static const pdc_patch_write_t *fps_unlock(unsigned fps, size_t *count)
{
	size_t i;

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
			for (i = 0; i < READ_WRITES; i++)
			{
				pdc_patch_write_t *w = &writes_on[*count - READ_WRITES + i];

				if (i < 3)
					w->value = pdc_patch_ika_slowdown ? TRAP_READ : GAME_READ;
				else
					w->value = pdc_patch_ika_slowdown ? TRAP_READ2 : GAME_READ2;
			}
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

static unsigned mark(void)
{
	const u32 w = rd32(MARK);

	return (w & ~MARK_FLAGS) == MARK_IS ? (unsigned)(w & MARK_FLAGS) : 0;
}

static void mark_set(unsigned flags, unsigned on)
{
	const unsigned now = mark();
	const unsigned next = on ? (now | flags) : (now & ~flags);

	if (next != now || (!next && rd32(MARK)))
		wr32(MARK, next ? (MARK_IS | next) : 0);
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

/* ---- the stock game's slowdown ----
 *
 * The game skips no frame: a turn of its loop (a step and its draw)
 * that is not done when the next vertical blank comes waits for the one
 * after, and the game is a sixtieth slower for it. With the SH4 at 250%
 * or 300% such a turn is done in time, and the game would run ahead of
 * the stock game from there on. So the time each turn takes is counted
 * as the stock game would take it: the scheduler's time times the SH4's
 * speed for what the SH4 computes, the scheduler's time as it is while
 * the game reads a file (the disc is no faster; the game's five calls
 * of the library's two reads are sent through traps for this), and a
 * picture's own draw not at all. When the stock game's turn would have
 * passed its vertical blank, the steps after it are held back by the
 * sixtieths the stock game loses. The count is in the game's memory: a
 * state carries it, and nothing of it is kept on the host.
 *
 * The SH4's time is an estimate: the recompilers charge each block its
 * cycles divided by the speed and rounded, so a turn's count is a few
 * percent off (docs/patch-ika.md has the numbers). */

#define STOCK_BLANK  3336666u  /* the SH4's cycles in the stock game's vertical blank (59.94 Hz) */
#define STOCK_LEAD   6700u     /* ... from the vertical blank to where a turn's count begins */
/* (the recompilers' rounding of each block's cycles at 250% and 300%
 * makes this game's turns take 2% more of the scheduler's time than a
 * turn of the stock SH4's divided by the speed: measured, the mean over
 * the turns of a fifth to a half of a vertical blank) */
#define STOCK_ROUND  102u
#define HOLD_MOST    300u      /* the sixtieths a turn can cost: five seconds */

/* The sixtieths completed by vertical blank p: a step is made on those
 * that complete one */
static u32 sixtieth_of(unsigned fps, u32 p)
{
	const u32 q = p % fps;

	return (p / fps) * 60u + (60u * q + fps - 1) / fps;
}

/* Whether the steps are held back at vertical blank p */
static int held(unsigned fps, u32 p)
{
	u32 d;

	if (fps <= 60 || !pdc_patch_ika_slowdown || !(mark() & MARK_HELD))
		return 0;
	d = rd32(LEDGER_HOLD) - sixtieth_of(fps, p);
	return d != 0 && d <= HOLD_MOST + 1;
}

/* The turn's time: what was being counted is added up, as the SH4's
 * own work or as a read of the disc, and from now on it is counted as
 * @on says: TIME_NOT, TIME_SH4 or TIME_DISC. */
#define TIME_NOT  0
#define TIME_SH4  1
#define TIME_DISC 2

static void timed(unsigned fps, int on)
{
	const u32 now = (u32)sh4_sched_now64();
	const unsigned was = mark();

	if (fps <= 60 || !pdc_patch_ika_slowdown)
		return;
	if (was & MARK_TIMED)
	{
		u64 spent = (u32)(now - rd32(LEDGER_FROM));

		if (!(was & MARK_READS))
			spent = spent * cpu_percent(fps) / STOCK_ROUND;
		spent += rd32(LEDGER_SPENT);
		wr32(LEDGER_SPENT, spent > 0xFFFFFFFFu ? 0xFFFFFFFFu : (u32)spent);
	}
	if (on != TIME_NOT)
		wr32(LEDGER_FROM, now);
	mark_set(MARK_TIMED, on != TIME_NOT);
	mark_set(MARK_READS, on == TIME_DISC);
}

/* A turn begins at vertical blank p: the next is not before the
 * sixtieth after it */
static void turn_begun(unsigned fps, u32 p)
{
	if (fps <= 60 || !pdc_patch_ika_slowdown)
		return;
	wr32(LEDGER_HOLD, sixtieth_of(fps, p) + 1);
	mark_set(MARK_HELD, 1);
}

/* A turn has come to its wait: the sixtieths the stock game's would
 * have lost by now are held back. */
static void turn_done(unsigned fps)
{
	u32 lost;

	timed(fps, TIME_NOT);
	if (fps <= 60 || !pdc_patch_ika_slowdown || !(mark() & MARK_HELD))
		return;
	lost = (u32)(((u64)rd32(LEDGER_SPENT) + STOCK_LEAD) / STOCK_BLANK);
	if (lost > HOLD_MOST)
		lost = HOLD_MOST;
	wr32(LEDGER_SPENT, 0);
	if (lost)
		wr32(LEDGER_HOLD, rd32(LEDGER_HOLD) + lost);
}

/* Whether the loop's turn at vertical blank p makes a step. One that
 * follows a turn with a picture and no step does, whatever its vertical
 * blank: a picture that outlasts its vertical blank is followed by one
 * without a step again, and the game would stand still. None does while
 * the stock game's slowdown holds the steps back. */
static int turn_steps(unsigned fps, u32 p)
{
	return (steps(fps, p) || (mark() & MARK_PICTURED)) && !held(fps, p);
}

/* ---- the fields the draws draw from ----
 *
 * A task's draw function, at 8 in the task, says what kind of thing it
 * is. For each, the offsets in the task of the words its draw reads as
 * floats, and of those it turns by as Ninja angles (the words that
 * reach FSCA): found by running the game on the interpreter with every
 * load in a draw followed to where it is used (docs/patch-ika.md), and
 * kept only if they moved. A task whose draw function is not here is
 * drawn as its step left it: nothing is guessed from a word's value. */

#define FIELD_FLOAT   0
#define FIELD_ANGLE   1
#define FIELD_ANGLE16 2
#define FIELD_COLOUR  3

typedef struct field_type
{
	u32 draw;       /* the draw function */
	u16 first;      /* in field_offsets: floats, 32-bit angles, 16-bit angles */
	u8 floats, angles, angles16;
} field_type_t;

/* FIELDS BEGIN */
static const u16 field_offsets[] =
{
	0x01C, 0x038, 0x050, 0x024, 0x04C, 0x058, 0x078, 0x07C, 0x100, 0x048, 0x0A4, 0x01C,
	0x020, 0x024, 0x028, 0x02C, 0x024, 0x028, 0x02C, 0x050, 0x054, 0x058, 0x05C, 0x01C,
	0x020, 0x028, 0x01C, 0x020, 0x028, 0x038, 0x03C, 0x040, 0x048, 0x04C, 0x050, 0x058,
	0x05C, 0x060, 0x068, 0x06C, 0x070, 0x078, 0x07C, 0x080, 0x02C, 0x01C, 0x020, 0x024,
	0x038, 0x040, 0x044, 0x048, 0x04C, 0x050, 0x018, 0x01C, 0x020, 0x024, 0x078, 0x018,
	0x01C, 0x020, 0x024, 0x07C, 0x018, 0x01C, 0x020, 0x024, 0x020, 0x024, 0x02C, 0x030,
	0x024, 0x028, 0x030, 0x034, 0x020, 0x024, 0x02C, 0x030, 0x034, 0x038, 0x018, 0x01C,
	0x020, 0x024, 0x04C, 0x050, 0x054, 0x058, 0x064, 0x068, 0x06C, 0x070, 0x090, 0x094,
	0x0A0, 0x0A4, 0x0A8, 0x0AC, 0x0B0, 0x07C, 0x01C, 0x020, 0x024, 0x028, 0x034, 0x038,
	0x048, 0x01C, 0x020, 0x084, 0x038, 0x03C, 0x01C, 0x020, 0x024, 0x084, 0x038, 0x03C,
	0x09C, 0x01C, 0x020, 0x024, 0x084, 0x034, 0x038, 0x03C, 0x098, 0x0AC, 0x020, 0x024,
	0x028, 0x02C, 0x040, 0x044, 0x048, 0x050, 0x020, 0x024, 0x028, 0x040, 0x044, 0x020,
	0x024, 0x028, 0x038, 0x03C, 0x024, 0x028, 0x038, 0x03C, 0x040, 0x050, 0x024, 0x028,
	0x038, 0x03C, 0x040, 0x050, 0x024, 0x028, 0x038, 0x03C, 0x040, 0x02C, 0x030, 0x034,
	0x044, 0x048, 0x034, 0x044, 0x04C, 0x054, 0x05C, 0x064, 0x020, 0x024, 0x02C, 0x030,
	0x02C, 0x030, 0x034, 0x038, 0x03C, 0x044, 0x050, 0x054, 0x060, 0x064, 0x070, 0x074,
	0x080, 0x040, 0x044, 0x048, 0x04C, 0x050, 0x02C, 0x030, 0x044, 0x04C, 0x028, 0x02C,
	0x03C, 0x040, 0x044, 0x048, 0x018, 0x024, 0x01C, 0x01C, 0x020, 0x024, 0x084, 0x038,
	0x03C, 0x024, 0x028, 0x02C, 0x034, 0x030, 0x024, 0x028, 0x01C, 0x020, 0x024, 0x0DC,
	0x038, 0x090, 0x024, 0x028, 0x02C, 0x048, 0x040, 0x030, 0x038, 0x03C, 0x040, 0x120,
	0x124, 0x138, 0x144, 0x18C, 0x190, 0x058, 0x0D0, 0x020, 0x024, 0x03C, 0x040, 0x044,
	0x030, 0x034, 0x038, 0x064, 0x01C, 0x020, 0x024, 0x098, 0x0A0, 0x0A4, 0x0A8, 0x02C,
	0x030, 0x020, 0x024, 0x028, 0x02C, 0x030, 0x020, 0x024, 0x02C, 0x030, 0x034, 0x038,
	0x040, 0x054, 0x018, 0x024, 0x034, 0x038, 0x044, 0x054, 0x058, 0x064, 0x068, 0x074,
	0x078, 0x084, 0x088, 0x094, 0x09C, 0x024, 0x028, 0x020, 0x024, 0x028, 0x030, 0x034,
	0x038, 0x03C, 0x01C, 0x020, 0x024, 0x028, 0x034, 0x038, 0x03C, 0x024, 0x01C, 0x01C,
	0x020, 0x024, 0x084, 0x088, 0x104, 0x020, 0x024, 0x028, 0x038, 0x03C, 0x040, 0x098,
	0x0A0, 0x03C, 0x040, 0x01C, 0x020, 0x084, 0x038, 0x01C, 0x024, 0x09C, 0x0A0, 0x020,
	0x018, 0x01C, 0x020, 0x084, 0x020, 0x138, 0x13C, 0x140, 0x15C, 0x160, 0x164, 0x168,
	0x16C, 0x17C, 0x180, 0x14C, 0x194, 0x198, 0x1A8, 0x030, 0x02C, 0x030, 0x01C, 0x01C,
	0x090, 0x094, 0x0B0, 0x058, 0x05C, 0x074, 0x040, 0x088, 0x01C, 0x020, 0x020, 0x024,
	0x03C, 0x040, 0x048, 0x04C, 0x054, 0x058, 0x060, 0x064, 0x0C4, 0x0C8, 0x020, 0x020,
	0x024, 0x088, 0x024, 0x028, 0x01C, 0x020, 0x088, 0x06C, 0x034, 0x038, 0x03C, 0x040,
	0x044, 0x048, 0x024, 0x018, 0x01C, 0x020, 0x024, 0x020, 0x024, 0x028, 0x038, 0x040,
	0x0A4, 0x01C, 0x024, 0x088, 0x0C4, 0x0C8, 0x03C, 0x018, 0x01C, 0x020, 0x04C, 0x05C,
	0x060, 0x390, 0x028, 0x038, 0x06C, 0x1A4, 0x1A8, 0x1AC, 0x1B0, 0x1B4, 0x030, 0x038,
	0x03C, 0x024, 0x01C, 0x020, 0x090, 0x038, 0x038, 0x08C, 0x038, 0x0A4, 0x0A8, 0x1D4,
	0x018, 0x01C, 0x020, 0x024, 0x090, 0x094, 0x018, 0x01C, 0x020, 0x024, 0x018, 0x01C,
	0x020, 0x024, 0x020, 0x024, 0x028, 0x038, 0x040, 0x058, 0x018, 0x01C, 0x024, 0x028,
	0x01C, 0x020, 0x024, 0x084, 0x0B0, 0x01C, 0x020, 0x024, 0x088, 0x0C4, 0x0C8, 0x03C,
	0x01C, 0x020, 0x024, 0x088, 0x03C, 0x098, 0x02C, 0x030, 0x034, 0x1B8, 0x1C4, 0x180,
	0x184, 0x188, 0x01C, 0x030, 0x034, 0x038, 0x108, 0x10C, 0x114, 0x118, 0x120, 0x124,
	0x12C, 0x130, 0x138, 0x13C, 0x144, 0x148, 0x150, 0x154, 0x15C, 0x160, 0x168, 0x16C,
	0x174, 0x178, 0x180, 0x184, 0x18C, 0x190, 0x198, 0x19C, 0x1A4, 0x1A8, 0x1B0, 0x1B4,
	0x1BC, 0x1C0, 0x1C8, 0x1CC, 0x1D4, 0x1D8, 0x1E0, 0x1E4, 0x1EC, 0x1F0, 0x1F8, 0x1FC,
	0x204, 0x208, 0x210, 0x214, 0x21C, 0x220, 0x228, 0x22C, 0x234, 0x238, 0x240, 0x244,
	0x24C, 0x250, 0x258, 0x25C, 0x264, 0x268, 0x270, 0x274, 0x27C, 0x280, 0x288, 0x28C,
	0x030, 0x030, 0x034, 0x038, 0x03C, 0x044, 0x048, 0x02C, 0x030, 0x070, 0x074, 0x078,
	0x018, 0x01C, 0x020, 0x024, 0x04C, 0x050, 0x054, 0x058, 0x064, 0x068, 0x06C, 0x070,
	0x028, 0x038, 0x080, 0x084, 0x088, 0x104, 0x108, 0x10C, 0x08C, 0x090, 0x0A0, 0x0A4,
	0x018, 0x01C, 0x020, 0x024, 0x090, 0x020, 0x024, 0x028, 0x038, 0x03C, 0x040, 0x02C,
	0x030, 0x034, 0x0C8, 0x0CC, 0x0D0, 0x0D4, 0x0D8, 0x0DC, 0x0E0, 0x0E4, 0x0E8, 0x0EC,
	0x0F0, 0x0F4, 0x0F8, 0x0FC, 0x100, 0x104, 0x108, 0x10C, 0x110, 0x114, 0x118, 0x11C,
	0x120, 0x124, 0x128, 0x12C, 0x130, 0x134, 0x138, 0x13C, 0x140, 0x144, 0x148, 0x14C,
	0x150, 0x154, 0x158, 0x15C, 0x160, 0x164, 0x168, 0x16C, 0x170, 0x174, 0x178, 0x17C,
	0x180, 0x184, 0x188, 0x18C, 0x190, 0x194, 0x198, 0x19C, 0x1A0, 0x1A4, 0x1A8, 0x1AC,
	0x1B0, 0x1B4, 0x1B8, 0x1BC, 0x1C0, 0x1C4, 0x1C8, 0x1CC, 0x1D0, 0x1D4, 0x1D8, 0x1DC,
	0x1E0, 0x1E4, 0x1E8, 0x1EC, 0x1F0, 0x1F4, 0x1F8, 0x1FC, 0x200, 0x204, 0x208, 0x20C,
	0x210, 0x214, 0x218, 0x21C, 0x220, 0x224, 0x228, 0x22C, 0x230, 0x234, 0x238, 0x23C,
	0x240, 0x244, 0x248, 0x24C, 0x250, 0x254, 0x258, 0x25C, 0x260, 0x264, 0x268, 0x26C,
	0x270, 0x274, 0x278, 0x27C, 0x280, 0x284, 0x288, 0x28C, 0x290, 0x294, 0x298, 0x29C,
	0x2A0, 0x2A4, 0x2A8, 0x2AC, 0x2B0, 0x2B4, 0x2B8, 0x2BC, 0x2C0, 0x2C4, 0x2C8, 0x2CC,
	0x2D0, 0x2D4, 0x2D8, 0x2DC, 0x2E0, 0x2E4, 0x2E8, 0x2EC, 0x2F0, 0x2F4, 0x2F8, 0x2FC,
	0x300, 0x304, 0x308, 0x30C, 0x310, 0x314, 0x318, 0x31C, 0x320, 0x324, 0x328, 0x32C,
	0x330, 0x334, 0x338, 0x33C, 0x340, 0x344, 0x348, 0x34C, 0x350, 0x354, 0x358, 0x35C,
	0x360, 0x364, 0x368, 0x36C, 0x370, 0x374, 0x378, 0x37C, 0x380, 0x384, 0x388, 0x38C,
	0x390, 0x394, 0x398, 0x39C, 0x3A0, 0x3A4, 0x3A8, 0x3AC, 0x3B0, 0x3B4, 0x3B8, 0x3BC,
	0x3C0, 0x3C4, 0x020, 0x024, 0x028, 0x170, 0x17C, 0x040, 0x048, 0x024, 0x028, 0x02C,
	0x030, 0x034, 0x038, 0x03C, 0x040, 0x01C, 0x020, 0x220, 0x01C, 0x020, 0x018, 0x01C
};
static const field_type_t field_types[] =
{
	{0x8C06FB28u, 0, 3, 0, 0},
	{0x8C0740D4u, 3, 1, 0, 0},
	{0x8C075B24u, 4, 5, 2, 0},
	{0x8C076BD8u, 11, 4, 0, 0},
	{0x8C077088u, 15, 1, 0, 0},
	{0x8C07722Cu, 16, 7, 0, 0},
	{0x8C078534u, 23, 2, 1, 0},
	{0x8C078778u, 26, 2, 1, 0},
	{0x8C078A68u, 29, 15, 0, 0},
	{0x8C07B26Cu, 44, 1, 0, 0},
	{0x8C07C41Cu, 45, 9, 0, 0},
	{0x8C07C7B0u, 54, 4, 1, 0},
	{0x8C07CA98u, 59, 4, 1, 0},
	{0x8C07CEA4u, 64, 4, 0, 0},
	{0x8C07D20Cu, 68, 4, 0, 0},
	{0x8C07D354u, 72, 4, 0, 0},
	{0x8C07D494u, 76, 6, 0, 0},
	{0x8C07DB84u, 82, 19, 1, 0},
	{0x8C07E404u, 102, 3, 0, 0},
	{0x8C07E8CCu, 105, 4, 0, 0},
	{0x8C07F71Cu, 109, 3, 2, 0},
	{0x8C07F9F4u, 114, 4, 3, 0},
	{0x8C07FC8Cu, 121, 4, 5, 0},
	{0x8C080238u, 130, 6, 2, 0},
	{0x8C0806F0u, 138, 5, 0, 0},
	{0x8C080F3Cu, 143, 5, 0, 0},
	{0x8C0811A4u, 148, 6, 0, 0},
	{0x8C08121Cu, 154, 6, 0, 0},
	{0x8C081294u, 160, 5, 0, 0},
	{0x8C08163Cu, 165, 5, 0, 0},
	{0x8C081DC0u, 170, 6, 0, 0},
	{0x8C082018u, 176, 4, 0, 0},
	{0x8C0821D8u, 180, 13, 0, 0},
	{0x8C082648u, 193, 5, 0, 0},
	{0x8C082950u, 198, 4, 0, 0},
	{0x8C08359Cu, 202, 6, 0, 0},
	{0x8C0888B4u, 208, 2, 0, 0},
	{0x8C089798u, 210, 1, 0, 0},
	{0x8C08A198u, 211, 4, 2, 0},
	{0x8C08A7D0u, 217, 4, 1, 0},
	{0x8C08B2F4u, 222, 2, 0, 0},
	{0x8C08B590u, 224, 4, 2, 0},
	{0x8C08D60Cu, 230, 4, 1, 0},
	{0x8C08EC88u, 235, 10, 2, 0},
	{0x8C0914E4u, 247, 5, 4, 0},
	{0x8C091968u, 256, 7, 0, 0},
	{0x8C091F44u, 263, 2, 0, 0},
	{0x8C09208Cu, 265, 5, 0, 0},
	{0x8C0921B4u, 270, 6, 2, 0},
	{0x8C092834u, 278, 15, 0, 0},
	{0x8C092C24u, 293, 1, 1, 0},
	{0x8C093034u, 295, 6, 1, 0},
	{0x8C09371Cu, 302, 7, 0, 0},
	{0x8C093B48u, 309, 1, 1, 0},
	{0x8C094128u, 311, 3, 0, 0},
	{0x8C0950E8u, 314, 3, 0, 0},
	{0x8C0954FCu, 317, 3, 5, 0},
	{0x8C096E2Cu, 325, 2, 0, 0},
	{0x8C0970E8u, 327, 3, 1, 0},
	{0x8C099990u, 331, 4, 0, 0},
	{0x8C09A7B0u, 335, 1, 0, 0},
	{0x8C09ACC4u, 336, 2, 0, 0},
	{0x8C09B3D4u, 338, 2, 0, 0},
	{0x8C09B660u, 340, 1, 0, 0},
	{0x8C09C624u, 341, 10, 3, 1},
	{0x8C09F550u, 355, 1, 0, 0},
	{0x8C09F904u, 356, 2, 0, 0},
	{0x8C09FDC4u, 358, 1, 0, 0},
	{0x8C0A0014u, 359, 1, 0, 0},
	{0x8C0A03B0u, 360, 2, 1, 0},
	{0x8C0A2758u, 363, 3, 2, 0},
	{0x8C0A2BA4u, 368, 2, 0, 0},
	{0x8C0A38E0u, 370, 1, 0, 0},
	{0x8C0A3CC0u, 371, 1, 0, 0},
	{0x8C0A4B28u, 372, 10, 0, 0},
	{0x8C0A5388u, 382, 1, 0, 0},
	{0x8C0A56F0u, 383, 3, 0, 0},
	{0x8C0A5BB8u, 386, 2, 0, 0},
	{0x8C0A7948u, 388, 3, 0, 0},
	{0x8C0A94CCu, 391, 1, 6, 0},
	{0x8C0AAF04u, 398, 1, 0, 0},
	{0x8C0AB094u, 399, 4, 0, 0},
	{0x8C0AB5E8u, 403, 3, 3, 0},
	{0x8C0AD560u, 409, 5, 1, 0},
	{0x8C0AEFA4u, 415, 7, 3, 0},
	{0x8C0B003Cu, 425, 5, 3, 0},
	{0x8C0B0C98u, 433, 1, 0, 0},
	{0x8C0B226Cu, 434, 2, 0, 0},
	{0x8C0B2E28u, 436, 1, 1, 0},
	{0x8C0B33ECu, 438, 0, 1, 0},
	{0x8C0B383Cu, 439, 1, 1, 0},
	{0x8C0B40C0u, 441, 2, 1, 0},
	{0x8C0B5244u, 444, 6, 0, 0},
	{0x8C0B5578u, 450, 4, 0, 0},
	{0x8C0B58E4u, 454, 4, 0, 0},
	{0x8C0B5D7Cu, 458, 3, 2, 0},
	{0x8C0B73ACu, 463, 0, 1, 0},
	{0x8C0B7ACCu, 464, 4, 0, 0},
	{0x8C0B81A0u, 468, 4, 1, 0},
	{0x8C0B8BA8u, 473, 6, 1, 0},
	{0x8C0B9734u, 480, 4, 2, 0},
	{0x8C0BA7ACu, 486, 5, 3, 0},
	{0x8C0BD6E0u, 494, 1, 0, 0},
	{0x8C0BDD7Cu, 495, 69, 0, 0},
	{0x8C0BE60Cu, 564, 1, 0, 0},
	{0x8C0BE8A8u, 565, 4, 2, 0},
	{0x8C0BECACu, 571, 5, 0, 0},
	{0x8C0BF31Cu, 576, 12, 0, 0},
	{0x8C0C0448u, 588, 8, 4, 0},
	{0x8C0C15D8u, 600, 5, 0, 0},
	{0x8C0C20F0u, 605, 3, 3, 0},
	{0x8C0C32C4u, 611, 3, 0, 0},
	{0x8C0C34E8u, 614, 192, 0, 0},
	{0x8C0C4238u, 806, 5, 1, 0},
	{0x8C0C5304u, 812, 1, 8, 0},
	{0x8C0C58D8u, 821, 0, 2, 0},
	{0x8C0C74F0u, 823, 1, 0, 0},
	{0x8C0C9738u, 824, 1, 0, 0},
	{0x8C0C9C10u, 825, 1, 0, 0},
	{0x8C0CA138u, 826, 2, 0, 0}
};
#define VAR_FIELDS_MAX 6
static const u32 var_fields[] =
{
	0x8C1D1510u, 0x8C1D1528u, 0x8C1D152Cu, 0x8C1D1530u, 0x8C1D1534u, 0x8C1EA4E4u
};
/* FIELDS END */
#define FIELD_TYPES (sizeof(field_types) / sizeof(field_types[0]))

/* A thing drawn from a block of the heap beside its task: the task has
 * the address of the block's contents and how many points it holds, and
 * its draw function hands them to the library as they are (0x8C08163C:
 * the ring an explosion spreads, 64 or 128 points of x, y, z, u, v and
 * a colour, remade by every step; 0x8C030E24 draws them). The points'
 * floats and their colours are put between two steps as a task's fields
 * are; what the words are is the library's vertex, not a guess. */
typedef struct side_type
{
	u32 draw;       /* the draw function */
	u16 pointer;    /* in the task: the address of the points */
	u16 count;      /* in the task: how many, a byte */
	u8 stride;      /* a point's bytes */
	u8 floats;      /* how many of a point's words are floats, from its first */
	u8 colour;      /* where in a point its colour is (A, R, G, B: a byte each) */
} side_type_t;

static const side_type_t side_types[] =
{
	{0x8C08163Cu, 0x7C, 0x1A, 24, 5, 20}
};
#define SIDE_TYPES (sizeof(side_types) / sizeof(side_types[0]))

static const side_type_t *side_of(u32 draw)
{
	size_t i;

	for (i = 0; i < SIDE_TYPES; i++)
		if (side_types[i].draw == draw)
			return &side_types[i];
	return NULL;
}
#define VAR_FIELDS  ((unsigned)(sizeof(var_fields) / sizeof(var_fields[0])))

/* ---- the tasks' states ---- */

#define KEPT_TASKS  2048
#define KEPT_BYTES  0x80000
#define KEPT_HASH   4096
#define TASK_BYTES  0x1000

typedef struct kept_task
{
	u32 at, step, draw, bytes, data;
	/* (the block beside it: where, how many bytes, and where they are kept) */
	u32 side_at, side_bytes, side_data;
} kept_task_t;

typedef struct kept
{
	u32 frame;      /* VAR_FRAMES when it was made */
	u32 vblank;     /* VAR_VBLANKS when it was made */
	int made;
	unsigned count, used;
	u32 vars[VAR_FIELDS_MAX];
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

/* The points a task of @bytes drawn by @draw has in a block beside it:
 * how many bytes, and where in *at; 0 for none, or when the block is
 * not one of the heap's that holds them all. */
static u32 side_bytes(u32 task, u32 draw, u32 bytes, u32 *at)
{
	const side_type_t *side = side_of(draw);
	u32 points, units, n;

	*at = 0;
	if (!side || side->pointer + 4u > bytes || side->count >= bytes)
		return 0;
	points = rd32(task + side->pointer);
	n      = (u32)ram[(task + side->count) & RAM_MASK] * side->stride;
	if (!n || !in_ram(points) || (points & RAM_MASK) < 0x10020u
			|| (points & RAM_MASK) + n > RAM_MASK + 1)
		return 0;
	units = rd32(points - 32 + 4);
	if (units < 2 || units > 0x8000u || n > units * 32 - 32)
		return 0;
	*at = points;
	return n;
}

static void keep(kept_t *k)
{
	unsigned list;

	k->frame     = rd32(VAR_FRAMES);
	k->vblank    = rd32(VAR_VBLANKS);
	k->made      = 1;
	k->count     = 0;
	k->used      = 0;
	for (list = 0; list < VAR_FIELDS; list++)
		k->vars[list] = rd32(var_fields[list]);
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
				t->side_bytes = side_bytes(task, t->draw, bytes, &t->side_at);
				t->side_data  = k->used;
				if (t->side_bytes && k->used + t->side_bytes <= KEPT_BYTES)
				{
					memcpy(k->data + k->used, ram + (t->side_at & RAM_MASK), t->side_bytes);
					k->used += t->side_bytes;
				}
				else
					t->side_bytes = 0;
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

/* The tasks and the game's variables as a picture's own draw found
 * them */
static void put_back_state(void)
{
	unsigned i;

	for (i = 0; i < aside.count; i++)
	{
		const kept_task_t *t = &aside.task[i];

		memcpy(ram + (t->at & RAM_MASK), aside.data + t->data, t->bytes);
		if (t->side_bytes)
			memcpy(ram + (t->side_at & RAM_MASK), aside.data + t->side_data, t->side_bytes);
	}
	memcpy(ram + (VARS_BEGIN & RAM_MASK), aside_vars, sizeof(aside_vars));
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
	put_back_state();
	mark_set(MARK_FLIGHT, 0);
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
	wr32(MARK + 4, aside_heap_words[0]);
	wr32(MARK + 8, aside_heap_words[1]);
	wr32(MARK + 12, aside_heap_words[2]);
	mark_set(MARK_FLIGHT, 1);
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

/* Whether a step of d after one of d0 is the same motion going on: the
 * same way, between a third of as far and three times as far. (A count
 * in a float's exponent makes it four times as far, or more.) */
static int goes_on(float d0, float d)
{
	return d > 0 ? (d0 > 0 && d <= 3 * d0 && d0 <= 3 * d)
			: (d < 0 && d0 < 0 && d >= 3 * d0 && d0 >= 3 * d);
}

/* A field of a task's that its draw function draws from, as the step
 * before the last found it (w0), as the last step found it (w1) and as
 * it is (w2): where it was @part of @of of the way from w1 to w2, in
 * *out, and nonzero; 0 when it is to be drawn as it is. Nothing here
 * depends on anything but the three words.
 *
 * - FIELD_FLOAT: three numbers, and the motion goes on.
 * - FIELD_ANGLE (32 bits) and FIELD_ANGLE16: Ninja's angles, 0x10000 a
 *   turn. The motion goes on and is less than a quarter of a turn a
 *   step; the short way round, so 0xFFF0 to 0x0010 passes 0. A 32-bit
 *   angle that wraps is turned within its low 16 bits only if all three
 *   are within one turn. */
int pdc_patch_ika_between(int kind, u32 w0, u32 w1, u32 w2,
		unsigned part, unsigned of, u32 *out);
int pdc_patch_ika_between(int kind, u32 w0, u32 w1, u32 w2,
		unsigned part, unsigned of, u32 *out)
{
	if (!of || part >= of || w2 == w1 || w1 == w0)
		return 0;
	if (kind == FIELD_COLOUR)
	{
		/* (each of the four bytes by itself: one that goes on as in the
		 * step before is put between, the others are as they are) */
		u32 w = w2;
		unsigned shift;

		for (shift = 0; shift < 32; shift += 8)
		{
			const int c0 = (int)((w0 >> shift) & 0xFF), c1 = (int)((w1 >> shift) & 0xFF);
			const int c2 = (int)((w2 >> shift) & 0xFF);

			if (goes_on((float)(c1 - c0), (float)(c2 - c1)))
			{
				const int c = c1 + ((c2 - c1) * (int)part) / (int)of;

				w = (w & ~((u32)0xFF << shift)) | ((u32)c << shift);
			}
		}
		if (w == w2)
			return 0;
		*out = w;
		return 1;
	}
	if (kind == FIELD_FLOAT)
	{
		float f0, f1, f2;
		u32 w;

		if (!is_number(w0) || !is_number(w1) || !is_number(w2))
			return 0;
		f0 = as_float(w0);
		f1 = as_float(w1);
		f2 = as_float(w2);
		if (!goes_on(f1 - f0, f2 - f1))
			return 0;
		f1 += (f2 - f1) * ((float)part / (float)of);
		memcpy(&w, &f1, sizeof(w));
		if (w == w2 || !is_number(w))
			return 0;
		*out = w;
		return 1;
	}
	else
	{
		s32 d, d0, m;
		u32 w;
		int wraps = 0;

		if (kind == FIELD_ANGLE16)
		{
			if ((w0 | w1 | w2) > 0xFFFFu)
				return 0;
			wraps = 1;
		}
		else if (kind != FIELD_ANGLE)
			return 0;
		d  = (s32)(w2 - w1);
		d0 = (s32)(w1 - w0);
		if (wraps || d >= 0x4000 || d <= -0x4000 || d0 >= 0x4000 || d0 <= -0x4000)
		{
			/* (a wrap: all three within a turn, or not an angle's motion) */
			if ((w0 | w1 | w2) > 0xFFFFu)
				return 0;
			wraps = 1;
			d  = (s32)(s16)(u16)(w2 - w1);
			d0 = (s32)(s16)(u16)(w1 - w0);
		}
		if (d >= 0x4000 || d <= -0x4000 || !goes_on((float)d0, (float)d))
			return 0;
		m = d < 0 ? -(s32)(((u32)-d * part) / of) : (s32)(((u32)d * part) / of);
		w = w1 + (u32)m;
		if (wraps)
			w &= 0xFFFFu;
		if (w == w2)
			return 0;
		*out = w;
		return 1;
	}
}

/* The fields of the tasks drawn by @draw: floats, 32-bit angles, 16-bit
 * angles, one after the other in what is returned; NULL for a draw
 * function that is not in the table, whose tasks are drawn as they are. */
const u16 *pdc_patch_ika_fields(u32 draw, unsigned *floats, unsigned *angles,
		unsigned *angles16);
const u16 *pdc_patch_ika_fields(u32 draw, unsigned *floats, unsigned *angles,
		unsigned *angles16)
{
	unsigned lo = 0, hi = FIELD_TYPES;

	while (lo < hi)
	{
		const unsigned mid = (lo + hi) / 2;

		if (field_types[mid].draw == draw)
		{
			*floats   = field_types[mid].floats;
			*angles   = field_types[mid].angles;
			*angles16 = field_types[mid].angles16;
			return field_offsets + field_types[mid].first;
		}
		if (field_types[mid].draw < draw)
			lo = mid + 1;
		else
			hi = mid;
	}
	return NULL;
}

/* The points of the things drawn from a block beside their task, put
 * between the last two steps as between() does a task's fields: where
 * the task, the block and the count of points are the same in both
 * steps and now. Returns how many words were moved. */
static unsigned between_sides(const kept_t *was, const kept_t *before,
		unsigned part, unsigned of)
{
	unsigned i, words = 0;

	for (i = 0; i < was->count; i++)
	{
		const kept_task_t *a = &was->task[i];
		const kept_task_t *b;
		const side_type_t *side;
		u32 at, point;

		if (!a->side_bytes)
			continue;
		side = side_of(a->draw);
		b    = kept_find(before, a->at);
		if (!side || !b || b->draw != a->draw || b->step != a->step
				|| b->side_at != a->side_at || b->side_bytes != a->side_bytes
				|| rd32(a->at + 4) != a->step || rd32(a->at + 8) != a->draw
				|| a->bytes != task_bytes(a->at)
				|| side_bytes(a->at, a->draw, a->bytes, &at) != a->side_bytes
				|| at != a->side_at)
			continue;
		for (point = 0; point + side->stride <= a->side_bytes; point += side->stride)
		{
			unsigned f;
			u32 w;

			for (f = 0; f < side->floats; f++)
			{
				const u32 o = point + 4 * f;

				if (pdc_patch_ika_between(FIELD_FLOAT, word_at(before->data + b->side_data + o),
						word_at(was->data + a->side_data + o), rd32(at + o), part, of, &w))
				{
					wr32(at + o, w);
					words++;
				}
			}
			if (pdc_patch_ika_between(FIELD_COLOUR,
					word_at(before->data + b->side_data + point + side->colour),
					word_at(was->data + a->side_data + point + side->colour),
					rd32(at + point + side->colour), part, of, &w))
			{
				wr32(at + point + side->colour, w);
				words++;
			}
		}
	}
	return words;
}

/* The fields the tasks' draw functions draw from put @part of @of of
 * the way from the step before to the one just made. Returns how many. */
static unsigned between(unsigned part, unsigned of)
{
	const kept_t *was = &kept[kept_now];
	const kept_t *before = &kept[kept_now ^ 1];
	unsigned list, tasks = 0, words = 0;

	if (!was->made || !before->made || was->vblank != rd32(VAR_VBLANKS)
			|| before->frame + 1 != was->frame)
		return 0;
	for (list = 0; list < 7; list++)
	{
		u32 task = rd32(VAR_LISTS + 8 * list);

		for (; in_ram(task) && tasks < KEPT_TASKS; task = rd32(task + 20), tasks++)
		{
			const u32 step = rd32(task + 4), draw = rd32(task + 8);
			unsigned floats, angles, angles16, n, i;
			const u16 *fields = pdc_patch_ika_fields(draw, &floats, &angles, &angles16);
			const kept_task_t *a, *b;
			u8 *now;

			if (!fields)
				continue;
			a = kept_find(was, task);
			b = kept_find(before, task);
			if (!a || !b || a->step != step || b->step != step || a->draw != draw
					|| b->draw != draw || a->bytes != b->bytes
					|| a->bytes != task_bytes(task))
				continue;
			now = ram + (task & RAM_MASK);
			n   = floats + angles + angles16;
			for (i = 0; i < n; i++)
			{
				const u32 at = fields[i];
				const int kind = i < floats ? FIELD_FLOAT
					: i < floats + angles ? FIELD_ANGLE : FIELD_ANGLE16;
				u32 w;

				if (kind == FIELD_ANGLE16)
				{
					if (at + 2 > a->bytes)
						continue;
					if (!pdc_patch_ika_between(kind,
							(u32)before->data[b->data + at] | ((u32)before->data[b->data + at + 1] << 8),
							(u32)was->data[a->data + at] | ((u32)was->data[a->data + at + 1] << 8),
							(u32)now[at] | ((u32)now[at + 1] << 8), part, of, &w))
						continue;
					now[at]     = (u8)w;
					now[at + 1] = (u8)(w >> 8);
				}
				else
				{
					if (at + 4 > a->bytes)
						continue;
					if (!pdc_patch_ika_between(kind, word_at(before->data + b->data + at),
							word_at(was->data + a->data + at), word_at(now + at), part, of, &w))
						continue;
					wr32(task + at, w);
				}
				words++;
			}
		}
	}
	words += between_sides(was, before, part, of);
	/* (the game's own variables that are angles a draw turns by) */
	for (list = 0; list < VAR_FIELDS; list++)
	{
		u32 w;

		if (pdc_patch_ika_between(FIELD_ANGLE, before->vars[list], was->vars[list],
				rd32(var_fields[list]), part, of, &w))
		{
			wr32(var_fields[list], w);
			words++;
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

/* ---- Code Optimizations: the models' geometry ----
 *
 * The game's models are drawn on the SH4 by Ninja's chunk model library
 * (docs/patch-ika.md, "The models' geometry"): a chunk's vertices are
 * transformed into a table of 16 bytes a vertex (x and y on the screen,
 * 1/z, an intensity or a word kept), and its strips are sent through the
 * store queues to the graphics library's buffer, 32 bytes a vertex.
 *
 * - 0x8C019890, a chunk's plain vertices: (x, y, z) by XMTRX, 1/-z, x
 *   and y by the view's scale (0x8C10AF34) about its middle; 16 bytes in.
 * - 0x8C019B60, a chunk's vertices with normals: the same, and the light
 *   (taken into the model by XMTRX's columns, by FIPR) dotted with the
 *   normal, no less than the ambient; 24 bytes in.
 * - 0x8C0196FC, a chunk's strips (Jet Grind Radio's 0x8C23214C to the
 *   word): for each vertex an index, u and v as halfwords.
 * - 0x8C01B500, the strips of a chunk with packed colours: 32-byte
 *   vertices, each sent as two blocks of 32 (the vertex and its two
 *   colours).
 * - 0x8C018F1C, a chunk's strips near the eye: each triangle with a
 *   vertex not between the eye and z = -1 ends the strip there, and one
 *   that is partly in front is cut by the game's 0x8C019140. Its call is
 *   left to the SH4: the hook stops where the routine calls it, with
 *   every register and the stack as the routine has them, and a second
 *   trap where the cut returns (0x8C01910C) goes on with the routine.
 *
 * With Code Optimizations the first instruction of each is a trap, and the
 * hook does all of it at once in C: the same reads and writes in the same
 * order, the same store queue words sent at the same places, every
 * register (the FPU's too), T, FPUL and the words its pushes leave below
 * r15 as the routine leaves them, and returns to pr. The arithmetic is the
 * core's own: FTRV's and FIPR's sums in doubles, FMAC rounded once, a NaN
 * made the one NaN the core gives. For anything else - memory that is not
 * main memory in P1 or P2, the MMU emulated in full, a count of 0
 * or too many, a strip of fewer than three vertices, the FPU not in single
 * precision with single moves - it does the instruction the trap stands
 * for and the routine goes on, run by the SH4. Nothing is kept on the
 * host. */
#define IKA_V          0x8C019890u
#define IKA_VN         0x8C019B60u
#define IKA_STRIP      0x8C0196FCu
#define IKA_STRIP2     0x8C01B500u
#define IKA_NEAR       0x8C018F1Cu
#define IKA_NEAR_BACK  0x8C01910Cu  /* where the cut returns to */
#define IKA_VL         0x8C01BE98u

/* the instructions the traps stand for */
#define IKA_ADD20_R4   0x7414u  /* add #20,r4 (IKA_V) */
#define IKA_PUSH_FR15  0xFFFBu  /* fmov fr15,@-r15 (IKA_VN, IKA_VL) */
#define IKA_PUSH_R10   0x2FA6u  /* mov.l r10,@-r15 (IKA_STRIP) */
#define IKA_PUSH_R8    0x2F86u  /* mov.l r8,@-r15 (IKA_STRIP2) */
#define IKA_LOAD_R1    0xD181u  /* mov.l @(0x8C019124),r1 (IKA_NEAR) */
#define IKA_POP_FR9    0xF9F9u  /* fmov @r15+,fr9 (IKA_NEAR_BACK) */

/* the most vertices a call may have; past them it is the game's */
#define IKA_GEO_MAX    65536u

typedef struct ika_mem
{
	u8 *ram;                     /* main memory */
	u32 mask;
	u8 *sq;                      /* the store queues' 64 bytes */
	void (*send)(u32 address);   /* a pref of a store queue's address */
} ika_mem_t;

#define IKA_IS_SQ(a) (((a) >> 26) == 0x38u)

static u32 ig_r16(const ika_mem_t *m, u32 a)
{
	const u8 *p = &m->ram[a & m->mask];
	return (u32)p[0] | (u32)p[1] << 8;
}
static u32 ig_r32(const ika_mem_t *m, u32 a)
{
	const u8 *p = &m->ram[a & m->mask];
	return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
}
static u8 *ig_wp(const ika_mem_t *m, u32 a)
{
	return IKA_IS_SQ(a) ? &m->sq[a & 63u] : &m->ram[a & m->mask];
}
static void ig_w32(const ika_mem_t *m, u32 a, u32 v)
{
	u8 *p = ig_wp(m, a);
	p[0] = (u8)v;
	p[1] = (u8)(v >> 8);
	p[2] = (u8)(v >> 16);
	p[3] = (u8)(v >> 24);
}
/* pref: a store queue's address sends it; anything else nothing here */
static void ig_pref(const ika_mem_t *m, u32 a)
{
	if (IKA_IS_SQ(a))
		m->send(a);
}
static float ig_f(u32 v)  { float f; memcpy(&f, &v, 4); return f; }
static u32 ig_u(float f)  { u32 v; memcpy(&v, &f, 4); return v; }
static float ig_rf(const ika_mem_t *m, u32 a) { return ig_f(ig_r32(m, a)); }
static void ig_wf(const ika_mem_t *m, u32 a, float f) { ig_w32(m, a, ig_u(f)); }
/* fmov DRn,@-Rn with pairs moved: the even register at the lower word */
static u32 ig_wd(const ika_mem_t *m, u32 a, float lo, float hi)
{
	a -= 8;
	ig_wf(m, a, lo);
	ig_wf(m, a + 4, hi);
	return a;
}

#define IKA_SX16(h) ((u32)(int)(short)(h))

/* A NaN as the core leaves one (fixNaN(), hw/sh4/sh4_core.h) */
static float ig_nan(float f)
{
#ifdef STRICT_MODE
	if (f != f)
		f = ig_f(0x7FBFFFFFu);
#elif HOST_CPU != CPU_ARM && HOST_CPU != CPU_ARM64
	if (f != f)
		f = ig_f(0x7FC00000u);
#endif
	return f;
}

/* fneg: the sign's bit, a NaN's too */
static float ig_neg(float f)
{
	return ig_f(ig_u(f) ^ 0x80000000u);
}

/* ftrv xmtrx,fv: the core's (shil_canonical.h), the sums in doubles */
static void ig_ftrv(const float *xf, float *v)
{
	const double v1 = (double)xf[0] * v[0] + (double)xf[4] * v[1]
		+ (double)xf[8] * v[2] + (double)xf[12] * v[3];
	const double v2 = (double)xf[1] * v[0] + (double)xf[5] * v[1]
		+ (double)xf[9] * v[2] + (double)xf[13] * v[3];
	const double v3 = (double)xf[2] * v[0] + (double)xf[6] * v[1]
		+ (double)xf[10] * v[2] + (double)xf[14] * v[3];
	const double v4 = (double)xf[3] * v[0] + (double)xf[7] * v[1]
		+ (double)xf[11] * v[2] + (double)xf[15] * v[3];

	v[0] = ig_nan((float)v1);
	v[1] = ig_nan((float)v2);
	v[2] = ig_nan((float)v3);
	v[3] = ig_nan((float)v4);
}

/* fipr fvm,fvn: its sum in doubles, into the fourth of n */
static float ig_fipr(const float *n, const float *m)
{
	double s = (double)n[0] * m[0];

	s += (double)n[1] * m[1];
	s += (double)n[2] * m[2];
	s += (double)n[3] * m[3];
	return ig_nan((float)s);
}

/* fmac fr0,frm,frn: rounded once (sh4_fmac.h), as FPSCR.RM rounds */
static float ig_fmac(float f0, float fm, float fn, int rz)
{
	return ig_nan(sh4_fmac(f0, fm, fn, rz != 0));
}

/* [a, a + len) in main memory in P1 or P2, short of its area's last 16 MB
 * (it mirrors through the rest) */
static int ig_main(u32 a, u32 len)
{
	return (a & 0xDC000000u) == 0x8C000000u && len <= 0x01000000u
		&& (a & 0x03FFFFFFu) + len <= 0x03000000u;
}

/* [a, a + len) in the store queues' area */
static int ig_sq(const ika_mem_t *m, u32 a, u32 len)
{
	return m->sq && IKA_IS_SQ(a) && len <= 0x01000000u && (a & 0x03FFFFFFu) + len <= 0x04000000u;
}

/* A table written: main memory, or the store queues */
static int ig_out(const ika_mem_t *m, u32 a, u32 len)
{
	return ig_main(a, len) || ig_sq(m, a, len);
}

/* A stream's vertices, count of them from p (an index, u and v as
 * halfwords, and extra bytes after each): all in main memory; their
 * indices' least and most noted. Returns the end, 0 for anything else. */
static u32 ig_verts(const ika_mem_t *m, u32 p, u32 count, u32 extra, s32 *lo, s32 *hi)
{
	u32 j;

	if (count > IKA_GEO_MAX || !ig_main(p, count * (6u + extra)))
		return 0;
	for (j = 0; j < count; j++, p += 6u + extra)
	{
		const s32 k = (s32)IKA_SX16(ig_r16(m, p));

		if (k < *lo)
			*lo = k;
		if (k > *hi)
			*hi = k;
	}
	return p;
}

/* strips of the stream from p, each a count (its sign the winding) and
 * its vertices, the first two without the extra bytes: all of three
 * vertices or more and in main memory. Returns the end, 0 for anything
 * else; *n the vertices. */
static u32 ig_strips(const ika_mem_t *m, u32 p, u32 strips, u32 extra, u32 *n, s32 *lo, s32 *hi)
{
	for (; strips; strips--)
	{
		u32 k;

		if (!ig_main(p, 2))
			return 0;
		k = IKA_SX16(ig_r16(m, p));
		if ((s32)k < 0)
			k = 0u - k;
		if (k < 3)
			return 0;
		*n += k;
		if (*n > IKA_GEO_MAX)
			return 0;
		p = ig_verts(m, p + 2, 2, 0, lo, hi);
		if (p)
			p = ig_verts(m, p, k - 2, extra, lo, hi);
		if (!p)
			return 0;
	}
	return p;
}

/* the table's entries the indices from lo to hi reach, of size bytes each
 * (an index times shift's power of two), in main memory */
static int ig_table(u32 base, s32 lo, s32 hi, unsigned shift, u32 size)
{
	return lo <= hi && ig_main(base + ((u32)lo << shift), ((u32)(hi - lo) << shift) + size);
}

/* 0x8C019890 (lit 0) and 0x8C019B60 (lit 1): r4 their parameters (the
 * light, its scale and the ambient, then the count, the vertices, the
 * line to ocbi and the table); the view's scale and middle at 0x8C10AF34 */
static int ika_v(Sh4Context *c, const ika_mem_t *m, int lit)
{
	float *const fr = &c->xffr[16];
	const float *const xf = c->xffr;
	const int rz = c->fpscr.RM == 1;
	u32 r0 = 0, r1, r2, r3, r4 = c->r[4], r5, r6 = 0, r7, sp = c->r[15], view;
	const u32 step = lit ? 24u : 16u;
	int t;

	if (!ig_main(r4, 36) || (lit && !ig_main(sp - 16, 16)))
		return 0;
	r1   = ig_r32(m, r4 + 20);
	r3   = ig_r32(m, r4 + 24);
	r2   = ig_r32(m, r4 + 32);
	view = ig_r32(m, lit ? 0x8C019C20u : 0x8C019904u);
	if (!r1 || r1 > IKA_GEO_MAX || !ig_main(r3, r1 * step) || !ig_out(m, r2, r1 * 16u)
			|| !ig_main(view, 16))
		return 0;
	if (lit)
	{
		/* (its pushes; the light taken into the model: XMTRX's columns,
		 * by the pairs XD0 to XD10) */
		ig_wf(m, sp - 4, fr[15]);
		ig_wf(m, sp - 8, fr[14]);
		ig_wf(m, sp - 12, fr[13]);
		ig_wf(m, sp - 16, fr[12]);
		fr[12] = ig_rf(m, r4);
		fr[13] = ig_rf(m, r4 + 4);
		fr[14] = ig_rf(m, r4 + 8);
		r4 += 12;
		fr[15] = 0.0f;
		fr[0] = xf[0]; fr[1] = xf[1]; fr[2] = xf[2]; fr[3] = xf[3];
		fr[3] = ig_fipr(&fr[0], &fr[12]);
		fr[4] = xf[4]; fr[5] = xf[5]; fr[6] = xf[6]; fr[7] = xf[7];
		fr[7] = ig_fipr(&fr[4], &fr[12]);
		fr[8] = xf[8]; fr[9] = xf[9]; fr[10] = xf[10]; fr[11] = xf[11];
		fr[11] = ig_fipr(&fr[8], &fr[12]);
		fr[12] = fr[3];
		fr[13] = fr[7];
		fr[14] = fr[11];
		fr[0]  = ig_rf(m, r4);
		fr[15] = ig_rf(m, r4 + 4);
		r4 += 8;
		fr[12] = ig_nan(fr[12] * fr[0]);
		fr[13] = ig_nan(fr[13] * fr[0]);
		fr[14] = ig_nan(fr[14] * fr[0]);
	}
	else
		r4 += 20;
	r1 = ig_r32(m, r4);
	r3 = ig_r32(m, r4 + 4);
	r7 = ig_r32(m, r4 + 8);
	r2 = ig_r32(m, r4 + 12);
	r5 = r3 + step;
	r4 = view;
	fr[8]  = ig_rf(m, r4);
	fr[9]  = ig_rf(m, r4 + 4);
	fr[10] = ig_rf(m, r4 + 8);
	fr[11] = ig_rf(m, r4 + 12);
	r4 += 16;
	do
	{
		fr[4] = ig_rf(m, r3);
		fr[5] = ig_rf(m, r3 + 4);
		fr[6] = ig_rf(m, r3 + 8);
		r3 += 12;
		fr[7] = 1.0f;
		ig_ftrv(xf, &fr[4]);
		if (lit)
		{
			fr[0] = ig_rf(m, r3);
			fr[1] = ig_rf(m, r3 + 4);
			fr[2] = ig_rf(m, r3 + 8);
			r3 += 12;
			fr[3] = 1.0f;
			fr[3] = ig_fipr(&fr[0], &fr[12]);
		}
		fr[0] = 1.0f;
		fr[6] = ig_neg(fr[6]);
		r5 += step;
		fr[0] = ig_nan(fr[0] / fr[6]);
		fr[1] = 1.0f;
		if (lit)
		{
			t = fr[3] > fr[15];
			r2 += 16;
			if (!t)
				fr[3] = fr[15];
			t = fr[6] > fr[1];
			fr[1] = fr[3];
		}
		else
		{
			r2 += 16;
			t = fr[6] > fr[1];
			fr[1] = ig_rf(m, r3);
			r3 += 4;
		}
		if (!t)
			r6++;
		fr[2] = fr[10];
		fr[4] = ig_nan(fr[4] * fr[8]);
		fr[3] = fr[11];
		fr[5] = ig_nan(fr[5] * fr[9]);
		fr[2] = ig_fmac(fr[0], fr[4], fr[2], rz);
		r0++;
		fr[3] = ig_fmac(fr[0], fr[5], fr[3], rz);
		r2 = ig_wd(m, r2, fr[0], fr[1]);
		r2 = ig_wd(m, r2, fr[2], fr[3]);
		if (!(r0 & 1))
		{
			r7 += 32;     /* (ocbi @r7) */
			ig_pref(m, r2);
		}
		r2 += 16;
	} while (--r1);
	if (r0 & 1)
		ig_pref(m, r2);
	if (lit)
	{
		fr[12] = ig_rf(m, sp - 16);
		fr[13] = ig_rf(m, sp - 12);
		fr[14] = ig_rf(m, sp - 8);
		fr[15] = ig_rf(m, sp - 4);
	}
	c->r[0] = r6;
	c->r[1] = 0;
	c->r[2] = r2;
	c->r[3] = r3;
	c->r[4] = r4;
	c->r[5] = r5;
	c->r[6] = r6;
	c->r[7] = r7;
	c->sr.T = (r0 & 1) == 0;
	return 1;
}

/* 0x8C0196FC: r4 the strips (a count a strip, its sign the winding; for
 * each vertex an index and u and v as halfwords, and after each past the
 * second the halfwords bits 14 and 15 of r6 say), r5 the table of 16
 * bytes a vertex, r6 how many strips, r7 the store queue, fr4 u's and
 * v's scale; 32 bytes a vertex sent. Its words after it: the mask of r6,
 * the two control words, the two counts it adds to. */
static int ika_strip(Sh4Context *c, const ika_mem_t *m)
{
	float *const fr = &c->xffr[16];
	u32 r0 = 0, r1 = 0, r2, r3, r4 = c->r[4], r6 = c->r[6], r7 = c->r[7], r8, r9, r10;
	const u32 r5 = c->r[5], sp = c->r[15];
	const u32 count_a = ig_r32(m, IKA_STRIP + 0x10Cu), count_b = ig_r32(m, IKA_STRIP + 0x110u);
	u32 fpul = c->fpul, n = 0;
	s32 lo = 0x7FFFFFFF, hi = -0x7FFFFFFF;

	r3 = r6 & ig_r32(m, IKA_STRIP + 0x100u);
	r6 = ((r6 >> 14) & 3u) << 1;
	if (!r3 || r3 > IKA_GEO_MAX || !ig_main(sp - 12, 12) || !ig_main(count_a, 4) || !ig_main(count_b, 4)
			|| !ig_strips(m, r4, r3, r6, &n, &lo, &hi) || !ig_table(r5, lo, hi, 4, 16)
			|| !ig_sq(m, r7, n * 32u))
		return 0;
	/* (its pushes) */
	ig_w32(m, sp - 4, c->r[10]);
	ig_w32(m, sp - 8, c->r[9]);
	ig_w32(m, sp - 12, c->r[8]);
	fr[5]  = ig_rf(m, IKA_STRIP + 0x104u);
	fr[10] = ig_rf(m, IKA_STRIP + 0x108u);
	fr[11] = 1.0f;
	do
	{
		r2 = IKA_SX16(ig_r16(m, r4));
		r8 = (IKA_SX16(ig_r16(m, r4 + 2)) << 4) + r5;
		fpul = IKA_SX16(ig_r16(m, r4 + 4));
		fr[6] = ig_nan((float)(s32)fpul * fr[4]);
		if ((s32)r2 < 0)
			r2 = 0u - r2;
		fpul = IKA_SX16(ig_r16(m, r4 + 6));
		r4 += 8;
		r0 += r2;
		fr[1] = ig_rf(m, r8);
		fr[7] = (float)(s32)fpul;
		fr[2] = ig_rf(m, r8 + 4);
		fr[7] = ig_nan(fr[7] * fr[4]);
		r1 += r2;
		fr[3] = ig_rf(m, r8 + 8);
		r2 -= 2;
		fr[8] = ig_rf(m, r8 + 12);
		r8 = (IKA_SX16(ig_r16(m, r4)) << 4) + r5;
		fr[0] = fr[5];
		fr[9] = fr[8];
		fr[9] = ig_nan(fr[9] - fr[11]);
		r7 += 32;
		r7 = ig_wd(m, r7, fr[8], fr[9]);
		r9 = IKA_SX16(ig_r16(m, r4 + 2));
		r7 = ig_wd(m, r7, fr[6], fr[7]);
		fpul = r9;
		r7 = ig_wd(m, r7, fr[2], fr[3]);
		fr[6] = (float)(s32)fpul;
		r7 = ig_wd(m, r7, fr[0], fr[1]);
		fr[6] = ig_nan(fr[6] * fr[4]);
		ig_pref(m, r7);
		r7 += 32;
		r9 = IKA_SX16(ig_r16(m, r4 + 4));
		r4 += 6;
		fr[1] = ig_rf(m, r8);
		fpul = r9;
		fr[2] = ig_rf(m, r8 + 4);
		fr[7] = (float)(s32)fpul;
		fr[3] = ig_rf(m, r8 + 8);
		fr[7] = ig_nan(fr[7] * fr[4]);
		fr[8] = ig_rf(m, r8 + 12);
		r8 += 16;
		fr[9] = fr[8];
		do
		{
			r8  = (IKA_SX16(ig_r16(m, r4)) << 4) + r5;
			r9  = IKA_SX16(ig_r16(m, r4 + 2));
			r10 = IKA_SX16(ig_r16(m, r4 + 4));
			r4 += 6;
			fr[9] = ig_nan(fr[9] - fr[11]);
			r7 += 32;
			r7 = ig_wd(m, r7, fr[8], fr[9]);
			fpul = r9;
			r7 = ig_wd(m, r7, fr[6], fr[7]);
			fr[6] = (float)(s32)fpul;
			r7 = ig_wd(m, r7, fr[2], fr[3]);
			fr[6] = ig_nan(fr[6] * fr[4]);
			r7 = ig_wd(m, r7, fr[0], fr[1]);
			fpul = r10;
			fr[7] = (float)(s32)fpul;
			ig_pref(m, r7);
			r4 += r6;
			fr[1] = ig_rf(m, r8);
			r7 += 32;
			fr[2] = ig_rf(m, r8 + 4);
			fr[7] = ig_nan(fr[7] * fr[4]);
			fr[3] = ig_rf(m, r8 + 8);
			fr[8] = ig_rf(m, r8 + 12);
			r8 += 16;
			fr[9] = fr[8];
		} while (--r2);
		r7 += 32;
		fr[0] = fr[10];
		fr[9] = ig_nan(fr[9] - fr[11]);
		r7 = ig_wd(m, r7, fr[8], fr[9]);
		r7 = ig_wd(m, r7, fr[6], fr[7]);
		r7 = ig_wd(m, r7, fr[2], fr[3]);
		r7 = ig_wd(m, r7, fr[0], fr[1]);
		ig_pref(m, r7);
		r7 += 32;
	} while (--r3);
	r2 = count_a;
	r3 = count_b;
	r4 = ig_r32(m, r2) + r0;
	c->r[5] = ig_r32(m, r3) + r1;
	ig_w32(m, r2, r4);
	ig_w32(m, r3, c->r[5]);
	c->r[0] = r7;
	c->r[1] = r1;
	c->r[2] = r2;
	c->r[3] = r3;
	c->r[4] = r4;
	c->r[6] = r6;
	c->r[7] = r7;
	c->fpul = fpul;
	c->sr.T = 1;
	return 1;
}

/* 0x8C01B500's vertex, two blocks of 32 bytes: the vertex (the control
 * word, x, y, 1/z, u, v) and its colours (the first's four floats, its
 * alpha by fr4 and the others raised by fr5 to fr7 less one, then the
 * second's, each one more) */
static u32 ig_strip2_a(const ika_mem_t *m, u32 r7, u32 control, const float *fr)
{
	r7 += 24;
	r7 = ig_wd(m, r7, fr[10], fr[11]);
	r7 = ig_wd(m, r7, fr[2], fr[3]);
	r7 = ig_wd(m, r7, fr[0], fr[1]);
	ig_w32(m, r7, control);
	ig_pref(m, r7);
	return r7 + 32;
}
static u32 ig_strip2_b(const ika_mem_t *m, u32 r7, float *fr, u32 *r1)
{
	r7 = ig_wd(m, r7, fr[2], fr[3]);
	fr[3] = ig_nan(fr[3] + fr[9]);
	r7 = ig_wd(m, r7, fr[0], fr[1]);
	fr[2] = ig_nan(fr[2] + fr[9]);
	if (r1)
		--*r1;
	r7 = ig_wd(m, r7, fr[2], fr[3]);
	fr[1] = ig_nan(fr[1] + fr[9]);
	r7 = ig_wd(m, r7, fr[0], fr[1]);
	ig_pref(m, r7);
	return r7 + 32;
}
/* (a vertex's second half: its colours read and raised) */
static u32 ig_strip2_c(const ika_mem_t *m, u32 r9, float *fr)
{
	fr[0] = ig_rf(m, r9);
	fr[1] = ig_rf(m, r9 + 4);
	fr[2] = ig_rf(m, r9 + 8);
	fr[3] = ig_rf(m, r9 + 12);
	return r9 + 16;
}

/* 0x8C01B500: r4 the strips (as 0x8C0196FC's), r5 the table of 32 bytes
 * a vertex, r6 how many strips, r7 the store queue, fr4 the alpha's
 * scale, fr5 to fr7 the colours' raise and one, fr8 u's and v's scale;
 * 64 bytes a vertex sent. Its words after it: the mask of r6, the two
 * control words, the two counts it adds to. */
static int ika_strip2(Sh4Context *c, const ika_mem_t *m)
{
	float *const fr = &c->xffr[16];
	u32 r0, r1, r2 = 0, r3 = 0, r4 = c->r[4], r6 = c->r[6], r7 = c->r[7], r8, r9, r10;
	const u32 r5 = c->r[5], sp = c->r[15];
	const u32 count_a = ig_r32(m, IKA_STRIP2 + 0x174u), count_b = ig_r32(m, IKA_STRIP2 + 0x178u);
	const u32 r11 = ig_r32(m, IKA_STRIP2 + 0x16Cu), r12 = ig_r32(m, IKA_STRIP2 + 0x170u);
	u32 fpul = c->fpul, n = 0;
	s32 lo = 0x7FFFFFFF, hi = -0x7FFFFFFF;

	r1 = r6 & ig_r32(m, IKA_STRIP2 + 0x168u);
	r6 = ((r6 >> 14) & 3u) << 1;
	if (!r1 || r1 > IKA_GEO_MAX || !ig_main(sp - 20, 20) || !ig_main(count_a, 4) || !ig_main(count_b, 4)
			|| !ig_strips(m, r4, r1, r6, &n, &lo, &hi) || !ig_table(r5, lo, hi, 5, 32)
			|| !ig_sq(m, r7, n * 64u))
		return 0;
	/* (its pushes) */
	ig_w32(m, sp - 4, c->r[8]);
	ig_w32(m, sp - 8, c->r[9]);
	ig_w32(m, sp - 12, c->r[10]);
	ig_w32(m, sp - 16, c->r[11]);
	ig_w32(m, sp - 20, c->r[12]);
	fr[9] = 1.0f;
	fr[5] = ig_nan(fr[5] - fr[9]);
	fr[6] = ig_nan(fr[6] - fr[9]);
	fr[7] = ig_nan(fr[7] - fr[9]);
	do
	{
		r8 = IKA_SX16(ig_r16(m, r4));
		r9 = (IKA_SX16(ig_r16(m, r4 + 2)) << 5) + r5;
		r4 += 4;
		if ((s32)r8 < 0)
			r8 = 0u - r8;
		r0  = IKA_SX16(ig_r16(m, r4));
		r10 = IKA_SX16(ig_r16(m, r4 + 2));
		r4 += 4;
		fr[10] = (float)(s32)r0;
		fr[11] = (float)(s32)r10;
		fpul = r10;
		r3 += r8;
		fr[10] = ig_nan(fr[10] * fr[8]);
		r2 += r8;
		fr[11] = ig_nan(fr[11] * fr[8]);
		r9 = ig_strip2_c(m, r9, fr);
		r8 -= 2;
		r7 = ig_strip2_a(m, r7, r11, fr);
		r9 = ig_strip2_c(m, r9, fr);
		r9 = (IKA_SX16(ig_r16(m, r4)) << 5) + r5;
		r4 += 2;
		fr[1] = ig_nan(fr[1] + fr[5]);
		fr[2] = ig_nan(fr[2] + fr[6]);
		fr[3] = ig_nan(fr[3] + fr[7]);
		r7 += 32;
		fr[0] = ig_nan(fr[0] * fr[4]);
		r7 = ig_strip2_b(m, r7, fr, NULL);
		r0  = IKA_SX16(ig_r16(m, r4));
		r10 = IKA_SX16(ig_r16(m, r4 + 2));
		r4 += 4;
		r9 = ig_strip2_c(m, r9, fr);
		fr[10] = (float)(s32)r0;
		fr[11] = (float)(s32)r10;
		fpul = r10;
		fr[10] = ig_nan(fr[10] * fr[8]);
		fr[11] = ig_nan(fr[11] * fr[8]);
		do
		{
			r7 = ig_strip2_a(m, r7, r11, fr);
			r9 = ig_strip2_c(m, r9, fr);
			r9 = (IKA_SX16(ig_r16(m, r4)) << 5) + r5;
			r4 += 2;
			fr[1] = ig_nan(fr[1] + fr[5]);
			fr[2] = ig_nan(fr[2] + fr[6]);
			fr[3] = ig_nan(fr[3] + fr[7]);
			fr[0] = ig_nan(fr[0] * fr[4]);
			r7 += 32;
			r7 = ig_strip2_b(m, r7, fr, NULL);
			r0  = IKA_SX16(ig_r16(m, r4));
			r10 = IKA_SX16(ig_r16(m, r4 + 2));
			r4 += 4 + r6;
			fr[10] = (float)(s32)r0;
			fr[11] = (float)(s32)r10;
			fpul = r10;
			fr[10] = ig_nan(fr[10] * fr[8]);
			fr[11] = ig_nan(fr[11] * fr[8]);
			r9 = ig_strip2_c(m, r9, fr);
		} while (--r8);
		r7 = ig_strip2_a(m, r7, r12, fr);
		r9 = ig_strip2_c(m, r9, fr);
		fr[1] = ig_nan(fr[1] + fr[5]);
		fr[2] = ig_nan(fr[2] + fr[6]);
		fr[3] = ig_nan(fr[3] + fr[7]);
		fr[0] = ig_nan(fr[0] * fr[4]);
		r7 += 32;
		r7 = ig_strip2_b(m, r7, fr, &r1);
	} while (r1);
	c->r[0] = r7;
	r6 = ig_r32(m, count_a) + r2;
	r7 = ig_r32(m, count_b) + r3;
	ig_w32(m, count_a, r6);
	ig_w32(m, count_b, r7);
	c->r[1] = r1;
	c->r[2] = r2;
	c->r[3] = r3;
	c->r[4] = count_a;
	c->r[5] = count_b;
	c->r[6] = r6;
	c->r[7] = r7;
	c->fpul = fpul;
	c->sr.T = 1;
	return 1;
}

/* 0x8C018F1C, the strips near the eye: r4 the strips (as 0x8C0196FC's),
 * r5 the table of 16 bytes a vertex, r6 how many strips, r7 the store
 * queue, fr4 u's and v's scale. A triangle whose three vertices have
 * 1/z over 0 and not over 1 goes on the strip being sent (begun with its
 * first two), and one that has not ends it there; of those, one with a
 * vertex between is cut (0x8C019140, the SH4's: r4 to r6 the three
 * vertices, fr4 to fr9 their u and v, r7 the store queue; it returns
 * where the store queue is). back: the hook is at the cut's return
 * (0x8C01910C), with the routine's registers and stack as it left them.
 * Its words after it: the mask of r6, the two control words, the two
 * counts it adds to, the cut. */
typedef struct ika_regs
{
	u32 r[16];
	float f[16];
	u32 fpul, pr;
	int t;
} ika_regs_t;

static int ika_near(Sh4Context *c, const ika_mem_t *m, int back)
{
	ika_regs_t x;
	u32 *const r = x.r;
	float *const fr = x.f;
	const u32 count_a = ig_r32(m, IKA_NEAR + 0x214u), count_b = ig_r32(m, IKA_NEAR + 0x218u);
	u32 n = 0;
	s32 lo = 0x7FFFFFFF, hi = -0x7FFFFFFF;

	memcpy(r, c->r, sizeof(x.r));
	memcpy(fr, &c->xffr[16], sizeof(x.f));
	x.fpul = c->fpul;
	x.pr   = c->pr;
	x.t    = c->sr.T;
	if (!ig_main(count_a, 4) || !ig_main(count_b, 4))
		return 0;
	if (!back)
	{
		const u32 strips = r[6] & ig_r32(m, IKA_NEAR + 0x208u), extra = ((r[6] >> 14) & 3u) << 1;

		if (!strips || !ig_main(r[15] - 48, 48)
				|| !ig_strips(m, r[4], strips, extra, &n, &lo, &hi) || !ig_table(r[5], lo, hi, 4, 16)
				|| !ig_sq(m, r[7], n * 64u + 64u))
			return 0;
	}
	else
	{
		/* (what is left: the strip's triangles after this one, and its
		 * strips after it) */
		const u32 sp = r[15];
		u32 p, extra, left, strips;

		if (!ig_main(sp, 36 + 48))
			return 0;
		extra  = ig_r32(m, sp + 32);
		p      = ig_r32(m, sp + 24);
		strips = ig_r32(m, sp + 20);
		left   = r[10];
		if (extra > 6 || !left || left > IKA_GEO_MAX || !strips || strips > IKA_GEO_MAX
				|| !ig_main(p, extra) || !ig_main(r[12], 16) || !ig_main(r[13], 16))
			return 0;
		p = ig_verts(m, p + extra, left - 1, extra, &lo, &hi);
		if (!p || !ig_strips(m, p, strips - 1, extra, &n, &lo, &hi)
				|| (lo <= hi && !ig_table(ig_r32(m, sp + 28), lo, hi, 4, 16))
				|| !ig_sq(m, r[0], (n + left + 2) * 64u + 64u))
			return 0;
		/* fmov @r15+,fr9; fr7; fr3; the six; fldi1 fr2; bra; mov r0,r7 */
		fr[9]  = ig_rf(m, sp);
		fr[7]  = ig_rf(m, sp + 4);
		fr[3]  = ig_rf(m, sp + 8);
		r[1]   = ig_r32(m, sp + 12);
		r[2]   = ig_r32(m, sp + 16);
		r[3]   = ig_r32(m, sp + 20);
		r[4]   = ig_r32(m, sp + 24);
		r[5]   = ig_r32(m, sp + 28);
		r[6]   = ig_r32(m, sp + 32);
		r[15]  = sp + 36;
		fr[2]  = 1.0f;
		r[7]   = r[0];
		goto rot;
	}
	/* (its pushes) */
	r[1] = ig_r32(m, IKA_NEAR + 0x208u);
	ig_wf(m, r[15] - 4, fr[15]);
	ig_wf(m, r[15] - 8, fr[14]);
	ig_wf(m, r[15] - 12, fr[13]);
	ig_wf(m, r[15] - 16, fr[12]);
	ig_w32(m, r[15] - 20, r[14]);
	ig_w32(m, r[15] - 24, r[13]);
	ig_w32(m, r[15] - 28, r[12]);
	ig_w32(m, r[15] - 32, r[11]);
	ig_w32(m, r[15] - 36, r[10]);
	ig_w32(m, r[15] - 40, r[9]);
	ig_w32(m, r[15] - 44, r[8]);
	ig_w32(m, r[15] - 48, x.pr);
	r[15] -= 48;
	r[3] = r[6] & r[1];
	r[6] = ((r[6] >> 14) & 3u) << 1;
	x.t  = 0;
	r[1] = 0;
	r[2] = 0;
	r[8] = ig_r32(m, IKA_NEAR + 0x20Cu);
	r[9] = ig_r32(m, IKA_NEAR + 0x210u);
	fr[3] = fr[4];
	fr[2] = 1.0f;
strip:
	r[10] = IKA_SX16(ig_r16(m, r[4]));
	r[11] = (IKA_SX16(ig_r16(m, r[4] + 2)) << 4) + r[5];
	x.fpul = IKA_SX16(ig_r16(m, r[4] + 4));
	r[0]  = IKA_SX16(ig_r16(m, r[4] + 6));
	r[4] += 8;
	x.t = (s32)r[10] >= 0;
	if (!x.t)
		r[10] = 0u - r[10];
	r[2]  += r[10];
	r[10] -= 2;
	r[14]  = 0;
	fr[10] = ig_nan((float)(s32)x.fpul * fr[3]);
	x.fpul = r[0];
	fr[11] = ig_nan((float)(s32)x.fpul * fr[3]);
	r[0]   = 8;
	fr[5]  = ig_rf(m, r[11] + 8);
	r[12]  = (IKA_SX16(ig_r16(m, r[4])) << 4) + r[5];
	x.fpul = IKA_SX16(ig_r16(m, r[4] + 2));
	r[0]   = IKA_SX16(ig_r16(m, r[4] + 4));
	r[4]  += 6;
	fr[12] = ig_nan((float)(s32)x.fpul * fr[3]);
	x.fpul = r[0];
	fr[13] = ig_nan((float)(s32)x.fpul * fr[3]);
	r[0]   = 8;
	fr[7]  = ig_rf(m, r[12] + 8);
tri:
	r[13]  = (IKA_SX16(ig_r16(m, r[4])) << 4) + r[5];
	x.fpul = IKA_SX16(ig_r16(m, r[4] + 2));
	r[0]   = IKA_SX16(ig_r16(m, r[4] + 4));
	r[4]  += 6;
	fr[14] = ig_nan((float)(s32)x.fpul * fr[3]);
	fr[0]  = 0.0f;
	x.fpul = r[0];
	x.t    = fr[5] > fr[0];
	fr[15] = ig_nan((float)(s32)x.fpul * fr[3]);
	r[0]   = 8;
	fr[9]  = ig_rf(m, r[13] + 8);
	if (!x.t)
		goto out;
	if (!(x.t = fr[7] > fr[0]) || !(x.t = fr[9] > fr[0]) || (x.t = fr[5] > fr[2])
			|| (x.t = fr[7] > fr[2]) || (x.t = fr[9] > fr[2]))
		goto out;
	/* (in front: on the strip being sent, begun with its first two) */
	x.t   = r[14] == 0;
	r[7] += 32;
	if (x.t)
	{
		fr[6] = ig_rf(m, r[11]);
		fr[4] = ig_rf(m, r[11] + 4);
		fr[0] = ig_rf(m, r[11] + 12);
		r[0]  = r[11] + 16;
		fr[1] = ig_nan(fr[0] - fr[2]);
		r[7]  = ig_wd(m, r[7], fr[0], fr[1]);
		r[7]  = ig_wd(m, r[7], fr[10], fr[11]);
		r[14]++;
		r[7]  = ig_wd(m, r[7], fr[4], fr[5]);
		r[7] -= 4;
		ig_wf(m, r[7], fr[6]);
		r[7] -= 4;
		ig_w32(m, r[7], r[8]);
		ig_pref(m, r[7]);
		r[7] += 64;
	}
	fr[4] = ig_rf(m, r[12]);
	fr[6] = ig_rf(m, r[12] + 4);
	fr[0] = ig_rf(m, r[12] + 12);
	r[0]  = r[12] + 16;
	fr[1] = ig_nan(fr[0] - fr[2]);
	r[7]  = ig_wd(m, r[7], fr[0], fr[1]);
	r[7]  = ig_wd(m, r[7], fr[12], fr[13]);
	r[14]++;
	r[7]  = ig_wd(m, r[7], fr[6], fr[7]);
	r[7] -= 4;
	ig_wf(m, r[7], fr[4]);
	r[7] -= 4;
	ig_w32(m, r[7], r[8]);
	ig_pref(m, r[7]);
	r[7] += 32;
	goto rot;
out:
	/* (the strip being sent ends with this triangle's second vertex) */
	x.t = r[14] == 0;
	if (!x.t)
	{
		fr[4] = ig_rf(m, r[12]);
		fr[6] = ig_rf(m, r[12] + 4);
		fr[0] = ig_rf(m, r[12] + 12);
		r[0]  = r[12] + 16;
		r[7] += 32;
		fr[1] = ig_nan(fr[0] - fr[2]);
		r[7]  = ig_wd(m, r[7], fr[0], fr[1]);
		r[7]  = ig_wd(m, r[7], fr[12], fr[13]);
		r[1] += r[14];
		r[7]  = ig_wd(m, r[7], fr[6], fr[7]);
		r[14] = 0;
		r[1]++;
		r[7] -= 4;
		ig_wf(m, r[7], fr[4]);
		r[7] -= 4;
		ig_w32(m, r[7], r[9]);
		ig_pref(m, r[7]);
		r[7] += 32;
	}
	/* (a vertex between: the triangle is cut) */
	fr[0] = 0.0f;
	if (((x.t = fr[5] > fr[0]) && (x.t = fr[2] > fr[5]))
			|| ((x.t = fr[7] > fr[0]) && (x.t = fr[2] > fr[7]))
			|| ((x.t = fr[9] > fr[0]) && (x.t = fr[2] > fr[9])))
	{
		ig_w32(m, r[15] - 4, r[6]);
		ig_w32(m, r[15] - 8, r[5]);
		ig_w32(m, r[15] - 12, r[4]);
		ig_w32(m, r[15] - 16, r[3]);
		ig_w32(m, r[15] - 20, r[2]);
		ig_w32(m, r[15] - 24, r[1]);
		ig_wf(m, r[15] - 28, fr[3]);
		ig_wf(m, r[15] - 32, fr[7]);
		ig_wf(m, r[15] - 36, fr[9]);
		r[15] -= 36;
		r[0]  = ig_r32(m, IKA_NEAR + 0x21Cu);
		fr[4] = fr[10];
		fr[5] = fr[11];
		fr[6] = fr[12];
		fr[7] = fr[13];
		fr[8] = fr[14];
		fr[9] = fr[15];
		r[4]  = r[11];
		r[5]  = r[12];
		r[6]  = r[13];
		x.pr  = IKA_NEAR_BACK;
		c->pc = r[0];
		goto leave;
	}
rot:
	r[11]  = r[12];
	r[12]  = r[13];
	r[4]  += r[6];
	fr[10] = fr[12];
	fr[11] = fr[13];
	fr[12] = fr[14];
	fr[13] = fr[15];
	x.t    = --r[10] == 0;
	fr[5]  = fr[7];
	fr[7]  = fr[9];
	if (!x.t)
		goto tri;
	/* (the strip's end: the strip being sent ends with its last vertex) */
	x.t = r[14] == 0;
	if (!x.t)
	{
		fr[4] = ig_rf(m, r[13]);
		fr[8] = ig_rf(m, r[13] + 4);
		fr[0] = ig_rf(m, r[13] + 12);
		r[0]  = r[13] + 16;
		r[7] += 32;
		fr[1] = ig_nan(fr[0] - fr[2]);
		r[7]  = ig_wd(m, r[7], fr[0], fr[1]);
		r[7]  = ig_wd(m, r[7], fr[14], fr[15]);
		r[1] += r[14];
		r[7]  = ig_wd(m, r[7], fr[8], fr[9]);
		r[7] -= 4;
		ig_wf(m, r[7], fr[4]);
		r[7] -= 4;
		ig_w32(m, r[7], r[9]);
		r[1]++;
		ig_pref(m, r[7]);
		r[7] += 32;
	}
	x.t = --r[3] == 0;
	if (!x.t)
		goto strip;
	r[3] = count_a;
	r[4] = count_b;
	r[5] = ig_r32(m, r[3]) + r[1];
	r[6] = ig_r32(m, r[4]) + r[2];
	ig_w32(m, r[3], r[5]);
	ig_w32(m, r[4], r[6]);
	r[0]   = r[7];
	x.pr   = ig_r32(m, r[15]);
	r[8]   = ig_r32(m, r[15] + 4);
	r[9]   = ig_r32(m, r[15] + 8);
	r[10]  = ig_r32(m, r[15] + 12);
	r[11]  = ig_r32(m, r[15] + 16);
	r[12]  = ig_r32(m, r[15] + 20);
	r[13]  = ig_r32(m, r[15] + 24);
	r[14]  = ig_r32(m, r[15] + 28);
	fr[12] = ig_rf(m, r[15] + 32);
	fr[13] = ig_rf(m, r[15] + 36);
	fr[14] = ig_rf(m, r[15] + 40);
	fr[15] = ig_rf(m, r[15] + 44);
	r[15] += 48;
	c->pc  = x.pr;
leave:
	memcpy(c->r, r, sizeof(x.r));
	memcpy(&c->xffr[16], fr, sizeof(x.f));
	c->fpul = x.fpul;
	c->pr   = x.pr;
	c->sr.T = x.t;
	return 1;
}

/* rotr: the word turned right by one, the bit out in T */
static int ig_rotr(u32 *w)
{
	const int t = (int)(*w & 1u);

	*w = (*w >> 1) | ((u32)t << 31);
	return t;
}

/* fsrra: 1/sqrt, as the recompilers do it (the root, then the division:
 * the root of a float in double, rounded to a float, is the float's
 * root rounded once) */
static float ig_fsrra(float f)
{
	return ig_nan(1.0f / (float)sqrt((double)f));
}

/* 0x8C01BE98, a chunk's lit vertices with the scene's lights: r4 its
 * parameters (the count, the vertices of 24 bytes, the line to ocbi, the
 * table of 32 bytes a vertex), r5 the view's scale and middle. The
 * lights (0x8C122710, its word after it): a word of three bits a light
 * (there, a point, the last) and from 16 bytes on 32 a light: a
 * direction, or a point with its reach and a fall, then the colour.
 * Each vertex: (x, y, z) and its normal by XMTRX, the colours of the
 * lights it faces summed (a direction's by the cosine, a point's in reach
 * by the cosine over the distance, past its fall less), and -z, x and y
 * on the screen, 1/-z, 1 and the three colours sent. */
static int ika_vl(Sh4Context *c, const ika_mem_t *m)
{
	float *const fr = &c->xffr[16];
	const float *const xf = c->xffr;
	const int rz = c->fpscr.RM == 1;
	const u32 sp = c->r[15], p = c->r[4], lights = ig_r32(m, IKA_VL + 0x4Cu);
	u32 r0, r1 = c->r[1], r2 = c->r[2], r3, r4, r5, r6, r7, r8, w;
	unsigned k;
	int t = c->sr.T;

	if (!ig_main(sp - 20, 20) || !ig_main(p, 16) || !ig_main(c->r[5], 16) || !ig_main(lights, 4))
		return 0;
	r3 = ig_r32(m, p);
	r5 = ig_r32(m, p + 4);
	r6 = ig_r32(m, p + 8);
	r7 = ig_r32(m, p + 12);
	if (!r3 || r3 > IKA_GEO_MAX || !ig_main(r5, r3 * 24u) || !ig_out(m, r7, r3 * 32u))
		return 0;
	/* (the lights, to the one marked the last: 32 at most) */
	w = ig_r32(m, lights);
	ig_rotr(&w);
	for (k = 1; k <= 32; k++)
	{
		ig_rotr(&w);
		if (ig_rotr(&w))
			break;
		ig_rotr(&w);
	}
	if (k > 32 || !ig_main(lights + 16, k * 32u))
		return 0;
	/* (its pushes) */
	ig_wf(m, sp - 4, fr[15]);
	ig_wf(m, sp - 8, fr[14]);
	ig_wf(m, sp - 12, fr[13]);
	ig_wf(m, sp - 16, fr[12]);
	ig_w32(m, sp - 20, c->r[8]);
	r4 = c->r[5];
	r8 = 0;
	r0 = 0;
vertex:
	fr[12] = ig_rf(m, r5);
	fr[13] = ig_rf(m, r5 + 4);
	fr[14] = ig_rf(m, r5 + 8);
	fr[15] = 1.0f;
	ig_ftrv(xf, &fr[12]);
	fr[8]  = ig_rf(m, r5 + 12);
	fr[9]  = ig_rf(m, r5 + 16);
	fr[10] = ig_rf(m, r5 + 20);
	r5 += 24;
	fr[11] = 0.0f;
	ig_ftrv(xf, &fr[8]);
	r1 = lights;
	fr[1] = 0.0f;
	r2 = ig_r32(m, r1);
	fr[2] = 0.0f;
	r1 += 16;
	fr[3] = 0.0f;
next:
	t = ig_rotr(&r2);
light:
	/* (pref @r1) */
	if (!t)
	{
		ig_rotr(&r2);
		t = ig_rotr(&r2);
		r1 += 32;
		if (t)
			goto end;
		t = ig_rotr(&r2);
		goto light;
	}
	t = ig_rotr(&r2);
	fr[4] = ig_rf(m, r1);
	fr[5] = ig_rf(m, r1 + 4);
	r1 += 8;
	if (!t)
	{
		/* a direction */
		fr[6] = ig_rf(m, r1);
		r1 += 4;
		fr[11] = 0.0f;
		fr[11] = ig_fipr(&fr[4], &fr[8]);
		fr[7] = 0.0f;
		t = fr[7] > fr[11];
		r1 += 20;
		if (t)
		{
			t = ig_rotr(&r2);
			r1 -= 12;
			fr[0] = ig_neg(fr[11]);
			fr[4] = ig_rf(m, r1);
			fr[5] = ig_rf(m, r1 + 4);
			fr[1] = ig_fmac(fr[0], fr[4], fr[1], rz);
			fr[6] = ig_rf(m, r1 + 8);
			r1 += 12;
			fr[2] = ig_fmac(fr[0], fr[5], fr[2], rz);
			fr[3] = ig_fmac(fr[0], fr[6], fr[3], rz);
			if (t)
				goto end;
			t = ig_rotr(&r2);
			goto light;
		}
		t = ig_rotr(&r2);
		if (t)
			goto end;
		t = ig_rotr(&r2);
		goto light;
	}
	/* a point */
	fr[4] = ig_nan(fr[4] - fr[12]);
	fr[6] = ig_rf(m, r1);
	r1 += 4;
	fr[5] = ig_nan(fr[5] - fr[13]);
	fr[7] = 0.0f;
	fr[6] = ig_nan(fr[6] - fr[14]);
	fr[11] = 0.0f;
	fr[0] = 0.0f;
	fr[11] = ig_fipr(&fr[4], &fr[8]);
	fr[15] = ig_rf(m, r1);
	r1 += 4;
	fr[7] = ig_fipr(&fr[4], &fr[4]);
	r0 = 0;
	t = fr[11] > fr[0];
	fr[4] = fr[7];
	r0 = (r0 << 1) | (u32)t;
	t = fr[15] > fr[7];
	fr[4] = ig_fsrra(fr[4]);
	r0 = (r0 << 1) | (u32)t;
	t = r0 == 3;
	fr[15] = ig_rf(m, r1);
	r1 += 4;
	if (!t)
	{
		t = ig_rotr(&r2);
		r1 += 12;
		if (t)
			goto end;
		t = ig_rotr(&r2);
		goto light;
	}
	fr[11] = ig_nan(fr[11] * fr[4]);
	t = fr[7] > fr[15];
	fr[4] = ig_nan(fr[4] * fr[4]);
	fr[5] = ig_rf(m, r1);
	r1 += 4;
	if (t)
	{
		fr[11] = ig_nan(fr[11] * fr[15]);
		fr[11] = ig_nan(fr[11] * fr[4]);
	}
	fr[0] = fr[11];
	t = ig_rotr(&r2);
	fr[4] = ig_rf(m, r1);
	fr[1] = ig_fmac(fr[0], fr[5], fr[1], rz);
	fr[6] = ig_rf(m, r1 + 4);
	r1 += 8;
	fr[2] = ig_fmac(fr[0], fr[4], fr[2], rz);
	fr[3] = ig_fmac(fr[0], fr[6], fr[3], rz);
	if (!t)
		goto next;
end:
	fr[0] = 1.0f;
	fr[14] = ig_neg(fr[14]);
	r7 += 32;
	t = fr[0] > fr[14];
	fr[0] = ig_nan(fr[0] / fr[14]);
	fr[8]  = ig_rf(m, r4);
	r0 = 0;
	fr[9]  = ig_rf(m, r4 + 4);
	fr[10] = ig_rf(m, r4 + 8);
	r8 += (u32)t;
	t = r8 < (u32)t;
	fr[11] = ig_rf(m, r4 + 12);
	fr[15] = 1.0f;
	r7 -= 4;
	ig_wf(m, r7, fr[3]);
	r7 -= 4;
	ig_wf(m, r7, fr[2]);
	fr[8] = ig_nan(fr[8] * fr[12]);
	r7 -= 4;
	ig_wf(m, r7, fr[1]);
	fr[9] = ig_nan(fr[9] * fr[13]);
	r7 -= 4;
	ig_wf(m, r7, fr[15]);
	fr[11] = ig_fmac(fr[0], fr[9], fr[11], rz);
	r7 -= 4;
	ig_wf(m, r7, fr[0]);
	fr[10] = ig_fmac(fr[0], fr[8], fr[10], rz);
	r7 -= 4;
	ig_wf(m, r7, fr[11]);
	r7 -= 4;
	ig_wf(m, r7, fr[10]);
	t = --r3 == 0;
	r7 -= 4;
	ig_wf(m, r7, fr[14]);
	r6 += 32;    /* (ocbi @r6) */
	ig_pref(m, r7);
	r7 += 32;
	if (!t)
		goto vertex;
	fr[12] = ig_rf(m, sp - 16);
	fr[13] = ig_rf(m, sp - 12);
	fr[14] = ig_rf(m, sp - 8);
	fr[15] = ig_rf(m, sp - 4);
	c->r[0] = r8;
	c->r[1] = r1;
	c->r[2] = r2;
	c->r[3] = r3;
	c->r[4] = r4;
	c->r[5] = r5;
	c->r[6] = r6;
	c->r[7] = r7;
	c->sr.T = t;
	return 1;
}

/* The code table */
static const pdc_patch_write_t code_off[] =
{
	{IKA_NEAR, IKA_LOAD_R1, 16}, {IKA_NEAR_BACK, IKA_POP_FR9, 16}, {IKA_STRIP, IKA_PUSH_R10, 16},
	{IKA_STRIP2, IKA_PUSH_R8, 16}, {IKA_V, IKA_ADD20_R4, 16}, {IKA_VN, IKA_PUSH_FR15, 16},
	{IKA_VL, IKA_PUSH_FR15, 16}
};
static const pdc_patch_write_t code_on[] =
{
	{IKA_NEAR, PDC_PATCH_TRAP, 16}, {IKA_NEAR_BACK, PDC_PATCH_TRAP, 16}, {IKA_STRIP, PDC_PATCH_TRAP, 16},
	{IKA_STRIP2, PDC_PATCH_TRAP, 16}, {IKA_V, PDC_PATCH_TRAP, 16}, {IKA_VN, PDC_PATCH_TRAP, 16},
	{IKA_VL, PDC_PATCH_TRAP, 16}
};

static const pdc_patch_write_t *code(int on, size_t *count)
{
	*count = sizeof(code_on) / sizeof(code_on[0]);
	return on ? code_on : code_off;
}

static int geo_pc(u32 pc)
{
	return pc == IKA_NEAR || pc == IKA_NEAR_BACK || pc == IKA_STRIP || pc == IKA_STRIP2
		|| pc == IKA_V || pc == IKA_VN || pc == IKA_VL;
}

/* An FPU register's word pushed, as fmov frn,@-r15 moves it: with pairs
 * moved, the pair XDn (n odd) or DRn */
static void geo_push_fr(Sh4Context *cpu, unsigned n)
{
	if (cpu->fpscr.SZ)
	{
		const float *p = (n & 1) ? &cpu->xffr[n & 14] : &cpu->xffr[16 + (n & 14)];
		u32 lo, hi;

		memcpy(&lo, &p[0], 4);
		memcpy(&hi, &p[1], 4);
		cpu->r[15] -= 8;
		WriteMem32_nommu(cpu->r[15], lo);
		WriteMem32_nommu(cpu->r[15] + 4, hi);
	}
	else
	{
		u32 v;

		memcpy(&v, &cpu->xffr[16 + n], 4);
		cpu->r[15] -= 4;
		WriteMem32_nommu(cpu->r[15], v);
	}
}

/* The instruction a trap stands for, and the routine on from it */
static void geo_own(u32 pc, Sh4Context *cpu)
{
	switch (pc)
	{
		case IKA_V:
			cpu->r[4] += 20;
			break;
		case IKA_VN:
		case IKA_VL:
			geo_push_fr(cpu, 15);
			break;
		case IKA_STRIP:
			cpu->r[15] -= 4;
			WriteMem32_nommu(cpu->r[15], cpu->r[10]);
			break;
		case IKA_STRIP2:
			cpu->r[15] -= 4;
			WriteMem32_nommu(cpu->r[15], cpu->r[8]);
			break;
		case IKA_NEAR:
			/* mov.l @(disp,pc),r1 */
			cpu->r[1] = ReadMem32_nommu(((pc + 4) & ~3u) + (IKA_LOAD_R1 & 0xFFu) * 4u);
			break;
		default:    /* fmov @r15+,fr9 (IKA_NEAR_BACK); with pairs moved, XD8 */
			if (cpu->fpscr.SZ)
			{
				u32 lo = ReadMem32_nommu(cpu->r[15]), hi = ReadMem32_nommu(cpu->r[15] + 4);

				memcpy(&cpu->xffr[8], &lo, 4);
				memcpy(&cpu->xffr[9], &hi, 4);
				cpu->r[15] += 8;
			}
			else
			{
				u32 v = ReadMem32_nommu(cpu->r[15]);

				memcpy(&cpu->xffr[16 + 9], &v, 4);
				cpu->r[15] += 4;
			}
			break;
	}
	cpu->pc = pc + 2;
}

static int geo_trap(u32 pc, Sh4Context *cpu)
{
	ika_mem_t m;
	int done = 0;

	if (pdc_patch_manager_code() && !cpu->fpscr.PR && !cpu->fpscr.SZ)
	{
		m.ram  = pdc_patch_ram(RAM_BASE);
		m.mask = RAM_SIZE - 1;
		m.sq   = pdc_patch_sq ? pdc_patch_sq() : NULL;
		m.send = pdc_patch_sq_send;
		switch (pc)
		{
			case IKA_NEAR:      if (ika_near(cpu, &m, 0)) return 1; break;
			case IKA_NEAR_BACK: if (ika_near(cpu, &m, 1)) return 1; break;
			case IKA_STRIP:     done = ika_strip(cpu, &m); break;
			case IKA_STRIP2:    done = ika_strip2(cpu, &m); break;
			case IKA_V:         done = ika_v(cpu, &m, 0); break;
			case IKA_VN:        done = ika_v(cpu, &m, 1); break;
			case IKA_VL:        done = ika_vl(cpu, &m); break;
		}
		if (done)
		{
			cpu->pc = cpu->pr;
			return 1;
		}
	}
	geo_own(pc, cpu);
	return 1;
}

/* ---- Fast I/O Enhancements: the disc's reads done at once ----
 *
 * Every file the game loads comes through the library's read of a file
 * (0x8C04101A: the handle in r4, the sectors in r5, where to in r6),
 * which asks the drive for the sectors and turns, with the SH4, until
 * the drive has sent them: the game stands still for the disc's time.
 * The trap at its start copies the sectors from the image to where the
 * game wants them and leaves the handle as the library does after a read
 * that went well (the place in the file moved on, the bytes read, the
 * read done, no request with the drive), and returns 0 as the routine
 * does. Nothing is in flight when it returns.
 *
 * The game's other read (0x8C041180), which returns at once and is
 * looked at once a step, is left to the drive: the background's pieces a
 * stage brings in while it plays are asked for and found by the steps,
 * and the steps that find them stay the stock game's. The game has no
 * music or film on the disc's tracks: its music is the sound chip's,
 * from banks read as files.
 *
 * Left to the game (the trap does the routine's first instruction and
 * the SH4 goes on): the option off or the disc not an image; a handle
 * that is not open, or not in main memory; a read in flight (the
 * library's own answer is to try again); no sector asked for, or the
 * file's end (the library says so in the handle); a place to read to
 * that is not 32 bytes aligned (the library's other way to the drive); a
 * function the game has asked to be called at a read's end; sectors that
 * are no file's of the disc's directory. */
#define IKA_READ          0x8C04101Au
#define IKA_READ_OWN      0x2FE6u  /* mov.l r14,@-r15 */
/* the library's handle of an open file */
#define FILE_WORK         0   /* the library's own variables */
#define FILE_FAD          8   /* the file's first sector */
#define FILE_SECTORS      16  /* its sectors */
#define FILE_AT           20  /* the sector the next read begins at, of the file's */
#define FILE_READ         24  /* the bytes the last read has brought */
#define FILE_ASKED        28  /* the sectors the last read asked for */
#define FILE_END_CALL     36  /* a function called at a read's end */
#define FILE_REQUEST      60  /* the drive's number of the request, 0 with none */
#define FILE_DRIVE        64  /* what the drive said last of a read on its way */
#define FILE_KIND         72  /* 16 bits: what is asked of the drive (1: a read) */
#define FILE_DONE         74  /* 16 bits: 1 a read on its way, 2 done */
#define FILE_OPEN         76  /* 16 bits */
#define FILE_STATE        80  /* 16 bits: 1 nothing on its way, 2 reading */
#define WORK_BUSY         28  /* the handle with a request on its way, 0 for none */
#define WORK_SERVING      32
#define FILE_BYTES        84

static int fast_main(u32 a, u32 len)
{
	return (a & 3u) == 0 && (a >> 24) == 0x8Cu && len <= RAM_SIZE
		&& (a & RAM_MASK) <= RAM_SIZE - len;
}

static u32 fast_r16(u32 a)
{
	return (u32)ram[a & RAM_MASK] | (u32)ram[(a & RAM_MASK) + 1] << 8;
}

static void fast_w16(u32 a, u32 v)
{
	ram[a & RAM_MASK]       = (u8)v;
	ram[(a & RAM_MASK) + 1] = (u8)(v >> 8);
}

/* The library's read, done: nonzero, with r0 its answer. 0 with nothing
 * changed where it is the game's to do. */
static int fast_read(Sh4Context *c)
{
	const u32 h = c->r[4], asked = c->r[5], to = c->r[6];
	const pdc_patch_file_t *f;
	u32 work, at, sectors, n;

	if (!pdc_patch_fast_io())
		return 0;
	ram = pdc_patch_ram(RAM_BASE);
	if (!ram || !fast_main(h, FILE_BYTES) || !fast_r16(h + FILE_OPEN))
		return 0;
	work = rd32(h + FILE_WORK);
	if (!fast_main(work, WORK_SERVING + 4) || rd32(work + WORK_BUSY) || rd32(work + WORK_SERVING))
		return 0;
	if (rd32(h + FILE_END_CALL) || rd32(h + FILE_REQUEST) || (to & 31u))
		return 0;
	at      = rd32(h + FILE_AT);
	sectors = rd32(h + FILE_SECTORS);
	/* (the library's own compares are signed) */
	if ((s32)asked <= 0 || (s32)at < 0 || (s32)sectors <= 0 || at >= sectors)
		return 0;
	n = asked < sectors - at ? asked : sectors - at;
	if (n > RAM_SIZE / 2048u || !fast_main(to, n * 2048u))
		return 0;
	/* the file these sectors are of, whole in it */
	at += rd32(h + FILE_FAD);
	f = pdc_patch_disc_at(at);
	if (!f || at - f->fad + n > (f->size + 2047u) / 2048u)
		return 0;
	/* (not over the handle or the library's variables, which are written
	 * after it) */
	if ((to < h + FILE_BYTES && h < to + n * 2048u)
			|| (to < work + WORK_SERVING + 4 && work < to + n * 2048u))
		return 0;
	if (!pdc_patch_fast_io_read(to, at, 0, n * 2048u))
		return 0;
	wr32(h + FILE_AT, rd32(h + FILE_AT) + n);
	wr32(h + FILE_READ, n * 2048u);
	wr32(h + FILE_ASKED, n);
	wr32(h + FILE_REQUEST, 0);
	wr32(h + FILE_DRIVE, 1);
	fast_w16(h + FILE_KIND, 0);
	fast_w16(h + FILE_DONE, 2);
	fast_w16(h + FILE_STATE, 1);
	c->r[0] = 0;
	return 1;
}

static const pdc_patch_write_t fast_off[] = { {IKA_READ, IKA_READ_OWN, 16} };
static const pdc_patch_write_t fast_on[]  = { {IKA_READ, PDC_PATCH_TRAP, 16} };

static const pdc_patch_write_t *fast_io(unsigned value, size_t *count)
{
	*count = sizeof(fast_on) / sizeof(fast_on[0]);
	return value ? fast_on : fast_off;
}

static int fast_trap(Sh4Context *cpu)
{
	if (fast_read(cpu))
	{
		cpu->pc = cpu->pr;
		return 1;
	}
	/* the routine's own first instruction, and on */
	cpu->r[15] -= 4;
	WriteMem32_nommu(cpu->r[15], cpu->r[14]);
	cpu->pc = IKA_READ + 2;
	return 1;
}

/* ---- the traps ---- */

static int trap(unsigned fps, u32 pc, Sh4Context *cpu)
{
	u32 p;

	/* (Code Optimizations' routines) */
	if (geo_pc(pc))
		return geo_trap(pc, cpu);
	/* (Fast I/O Enhancements' read) */
	if (pc == IKA_READ)
		return fast_trap(cpu);
	if ((pc < TRAP_PADS || pc > TRAP_LOOP) && (pc < TRAP_READ2 || pc > TRAP_READ_END))
		return 0;
	ram = pdc_patch_ram(RAM_BASE);
	p   = rd32(VAR_VBLANKS);
	switch (pc)
	{
		case TRAP_PADS:
			cpu->pc = turn_steps(fps, p) ? GAME_PADS : cpu->pr;
			break;
		case TRAP_FRAME:
			put_back();
			pass = 0;
			if (turn_steps(fps, p))
			{
				mark_set(MARK_PICTURED, 0);
				turn_begun(fps, p);
				if (fps > 60)
				{
					kept_now ^= 1;
					keep(&kept[kept_now]);
				}
				cpu->pc = GAME_FRAME;
			}
			else if (ram[VAR_SCREEN & RAM_MASK] == 0 && drawn_made
					&& drawn_frame + 1 == rd32(VAR_FRAMES) && set_aside())
			{
				/* the picture of the state as it is */
				mark_set(MARK_PICTURED, 1);
				cpu->r[15] -= 4;
				wr32(cpu->r[15], TRAP_DRAWN);
				draw_again(cpu);
			}
			else
			{
				mark_set(MARK_PICTURED, 1);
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
				scene_end_off(GAME_SCENE_END);
				/* (the rest of a turn with a step is the stock game's) */
				if (!(mark() & MARK_PICTURED))
					timed(fps, TIME_SH4);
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
					{
						timed(fps, TIME_NOT);
						draw_again(cpu);
					}
					else
					{
						/* (nothing moved: the step's own picture) */
						mark_set(MARK_FLIGHT, 0);
						pass = 2;
					}
				}
			}
			break;
		case TRAP_LOOP:
			/* (the loop's wait: one vertical blank) */
			if (mark() & MARK_PICTURED)
				timed(fps, TIME_NOT);
			else
				turn_done(fps);
			cpu->pc = GAME_WAIT;
			break;
		case TRAP_SERVICE:
			/* (after the wait: the vertical blank the next turn is for) */
			timed(fps, TIME_NOT);
			if (fps > 60 && pdc_patch_ika_slowdown)
				wr32(LEDGER_SPENT, 0);
			timed(fps, TIME_SH4);
			if (turn_steps(fps, p))
				cpu->pc = GAME_SERVICE;
			else
			{
				cpu->r[0] = 0;
				cpu->pc   = cpu->pr;
			}
			break;
		case TRAP_READ:
		case TRAP_READ2:
			/* (a file read to its end: the disc's time, not
			 * the SH4's. With the caller's return, whether the count was
			 * the SH4's until here is kept on the stack.) */
			if (fps > 60)
			{
				const unsigned was = mark();
				const int sh4 = (was & MARK_TIMED) && !(was & MARK_READS);

				if (sh4)
					timed(fps, TIME_DISC);
				cpu->r[15] -= 8;
				wr32(cpu->r[15] + 4, cpu->pr);
				wr32(cpu->r[15], sh4 ? TRAP_READ_END : 0);
				cpu->pr = TRAP_READ_END;
			}
			cpu->pc = pc == TRAP_READ ? GAME_READ : GAME_READ2;
			break;
		case TRAP_READ_END:
			if (rd32(cpu->r[15]) == TRAP_READ_END
					&& (mark() & (MARK_TIMED | MARK_READS)) == (MARK_TIMED | MARK_READS))
				timed(fps, TIME_SH4);
			cpu->pr     = rd32(cpu->r[15] + 4);
			cpu->r[15] += 8;
			cpu->pc     = cpu->pr;
			break;
		case TRAP_WAIT:
			turn_done(fps);
			if (fps > 60)
			{
				cpu->r[15] -= 4;
				wr32(cpu->r[15], cpu->pr);
				cpu->pr = TRAP_WAITED;
			}
			cpu->pc = GAME_WAIT;
			break;
		case TRAP_WAITED:
			if (steps(fps, p) && !held(fps, p))
			{
				turn_begun(fps, p);
				timed(fps, TIME_SH4);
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

/* What is kept on the host of the steps before is given up, and what a
 * picture's own draw on its way is to put back at its end is taken from
 * the game's memory as it is (the tasks and variables as the step left
 * them; the heap's three words from MARK: its blocks are as that draw
 * has them, and it gives back what it took). */
static void forget(void)
{
	kept[0].made     = 0;
	kept[1].made     = 0;
	kept_now         = 0;
	aside.made       = 0;
	aside.count      = 0;
	aside_heap_count = 0;
	drawn_made       = 0;
	counts           = 0;
	pass             = 0;
	ram = pdc_patch_ram(RAM_BASE);
	if (!ram || !(mark() & MARK_FLIGHT))
		return;
	keep(&aside);
	memcpy(aside_vars, ram + (VARS_BEGIN & RAM_MASK), sizeof(aside_vars));
	aside_heap_words[0] = rd32(MARK + 4);
	aside_heap_words[1] = rd32(MARK + 8);
	aside_heap_words[2] = rd32(MARK + 12);
	pass = 1;
}

/* A state is about to be saved. One saved while a picture's own draw
 * runs (a frame that took longer than its vertical blank) has the tasks
 * and the variables as the step left them, and MARK says the draw is on
 * its way: it goes on to its end, where all of it is put back. And the
 * core that saves goes on exactly as one that loads the state will:
 * with nothing kept of the steps before. */
static int ready(void);

static void settle(void)
{
	if (pass == 1 && ram)
		put_back_state();
	forget();
}

/* A state has been loaded: what was kept of the steps before is of
 * another time, and the pictures are the steps' own until two steps
 * have been seen again, at every setting of the option. Where the
 * stock game's slowdown is not counted (the game at its own rate, or
 * the slowdown off) what a state has of the count is dropped. */
static void loaded(unsigned fps)
{
	scene_end_off(GAME_SCENE_END);
	forget();
	if (!ram)
		return;
	/* (with the option off the game's own call of the scene's end is
	 * written back only once that draw has ended through the trap) */
	if (!fps && pass == 1)
		scene_end_off(TRAP_END);
	/* (nothing of the game's memory before its program is there) */
	if ((fps <= 60 || !pdc_patch_ika_slowdown) && ready())
		mark_set(MARK_TIMED | MARK_HELD | MARK_READS, 0);
}

/* The game's program is in memory, loaded over what the BIOS had there
 * while it started (until about 10.8 s from power on): a word of it no
 * table writes, next to each place one writes. Every table, the game's
 * own words and the traps too, waits for it. */
static int ready(void)
{
	static const struct { u32 address, word; } own[] =
	{
		{ 0x8C011270u, 0xD32C2242u }, { 0x8C037080u, 0x2FD62FE6u }, { 0x8C0370B0u, 0x61F28B13u },
		{ 0x8C056CC0u, 0x8C066160u }, { 0x8C066B84u, 0x4F22D058u }, { 0x8C064BA0u, 0x8C0645E8u },
		{ 0x8C06700Cu, 0x8C040EF0u },
		/* (Code Optimizations' routines) */
		{ 0x8C018F20u, 0xFFDBFFEBu }, { 0x8C019110u, 0x61F6F3F9u }, { 0x8C019700u, 0x63632F86u },
		{ 0x8C01B504u, 0x2FB62FA6u }, { 0x8C019894u, 0x67466346u }, { 0x8C019B64u, 0xFFCBFFDBu },
		{ 0x8C01BE9Cu, 0xFFCBFFDBu },
		/* (Fast I/O Enhancements' read) */
		{ 0x8C04101Cu, 0x2FD6E31Fu }
	};
	size_t i;

	for (i = 0; i < sizeof(own) / sizeof(own[0]); i++)
	{
		const u8 *b = pdc_patch_ram(own[i].address);

		if (((u32)b[0] | (u32)b[1] << 8 | (u32)b[2] << 16 | (u32)b[3] << 24) != own[i].word)
			return 0;
	}
	return 1;
}

const pdc_patch_title_t pdc_patch_title_ika =
{
	"T38706M", "V1.002", "patch_ika_fps_unlock",
	fps_unlock, cpu_percent, idle_loops, "patch_ika_code_opt", NULL, NULL, trap, settle, loaded,
	ready, NULL, NULL, NULL, NULL, NULL, NULL, NULL, code, NULL,
	"patch_ika_fast_io", fast_io
};
