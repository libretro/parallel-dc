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

static unsigned mark(void)
{
	const u32 w = rd32(MARK);

	return (w & ~3u) == MARK_IS ? (unsigned)(w & 3u) : 0;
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

/* Whether the loop's turn at vertical blank p makes a step. One that
 * follows a turn with a picture and no step does, whatever its vertical
 * blank: a picture that outlasts its vertical blank is followed by one
 * without a step again, and the game would stand still. */
static int turn_steps(unsigned fps, u32 p)
{
	return steps(fps, p) || (mark() & MARK_PICTURED);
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

typedef struct field_type
{
	u32 draw;       /* the draw function */
	u16 first;      /* in field_offsets: floats, 32-bit angles, 16-bit angles */
	u8 floats, angles, angles16;
} field_type_t;

/* FIELDS BEGIN */
static const u16 field_offsets[] =
{
	0x01C, 0x038, 0x050, 0x024, 0x058, 0x078, 0x07C, 0x100, 0x048, 0x0A4, 0x01C, 0x020,
	0x024, 0x028, 0x02C, 0x024, 0x028, 0x02C, 0x050, 0x054, 0x058, 0x05C, 0x01C, 0x020,
	0x028, 0x01C, 0x020, 0x028, 0x038, 0x03C, 0x040, 0x048, 0x04C, 0x050, 0x058, 0x05C,
	0x060, 0x068, 0x06C, 0x070, 0x078, 0x07C, 0x080, 0x02C, 0x01C, 0x020, 0x024, 0x038,
	0x040, 0x044, 0x048, 0x04C, 0x050, 0x018, 0x01C, 0x020, 0x024, 0x078, 0x018, 0x01C,
	0x020, 0x024, 0x07C, 0x018, 0x01C, 0x020, 0x024, 0x020, 0x024, 0x02C, 0x030, 0x024,
	0x028, 0x030, 0x034, 0x020, 0x024, 0x02C, 0x030, 0x034, 0x038, 0x018, 0x01C, 0x020,
	0x024, 0x04C, 0x050, 0x054, 0x058, 0x064, 0x068, 0x06C, 0x070, 0x090, 0x094, 0x0A0,
	0x0A4, 0x0A8, 0x0AC, 0x0B0, 0x07C, 0x01C, 0x020, 0x024, 0x028, 0x034, 0x038, 0x048,
	0x01C, 0x020, 0x084, 0x038, 0x03C, 0x01C, 0x020, 0x024, 0x084, 0x038, 0x03C, 0x09C,
	0x01C, 0x020, 0x024, 0x084, 0x034, 0x038, 0x03C, 0x098, 0x0AC, 0x020, 0x024, 0x028,
	0x02C, 0x040, 0x044, 0x048, 0x050, 0x020, 0x024, 0x028, 0x038, 0x03C, 0x024, 0x028,
	0x038, 0x03C, 0x040, 0x050, 0x024, 0x028, 0x038, 0x03C, 0x040, 0x050, 0x02C, 0x030,
	0x034, 0x044, 0x048, 0x034, 0x044, 0x04C, 0x054, 0x05C, 0x064, 0x020, 0x024, 0x02C,
	0x030, 0x02C, 0x030, 0x034, 0x038, 0x03C, 0x044, 0x050, 0x054, 0x060, 0x064, 0x070,
	0x074, 0x080, 0x040, 0x044, 0x048, 0x04C, 0x050, 0x02C, 0x030, 0x044, 0x028, 0x02C,
	0x03C, 0x040, 0x044, 0x048, 0x018, 0x024, 0x01C, 0x01C, 0x020, 0x024, 0x084, 0x03C,
	0x01C, 0x020, 0x024, 0x0DC, 0x038, 0x090, 0x024, 0x028, 0x02C, 0x048, 0x040, 0x030,
	0x038, 0x03C, 0x040, 0x120, 0x124, 0x138, 0x144, 0x18C, 0x190, 0x058, 0x0D0, 0x020,
	0x024, 0x03C, 0x040, 0x044, 0x030, 0x034, 0x038, 0x064, 0x01C, 0x020, 0x024, 0x098,
	0x0A0, 0x0A4, 0x0A8, 0x02C, 0x030, 0x020, 0x024, 0x028, 0x02C, 0x030, 0x020, 0x024,
	0x02C, 0x030, 0x034, 0x038, 0x040, 0x054, 0x018, 0x024, 0x034, 0x038, 0x044, 0x054,
	0x058, 0x064, 0x068, 0x074, 0x078, 0x084, 0x088, 0x094, 0x09C, 0x024, 0x03C, 0x01C,
	0x020, 0x024, 0x028, 0x034, 0x038, 0x03C, 0x024, 0x01C, 0x01C, 0x020, 0x024, 0x084,
	0x088, 0x104, 0x020, 0x024, 0x028, 0x038, 0x03C, 0x040, 0x03C, 0x040, 0x01C, 0x020,
	0x084, 0x038, 0x01C, 0x024, 0x09C, 0x0A0, 0x018, 0x01C, 0x020, 0x084, 0x020, 0x138,
	0x13C, 0x140, 0x15C, 0x160, 0x164, 0x168, 0x16C, 0x17C, 0x180, 0x14C, 0x194, 0x198,
	0x1A8, 0x030, 0x02C, 0x030, 0x01C, 0x058, 0x05C, 0x074, 0x040, 0x088, 0x01C, 0x020,
	0x020, 0x024, 0x03C, 0x040, 0x048, 0x04C, 0x054, 0x058, 0x060, 0x064, 0x0C4, 0x0C8,
	0x020, 0x024, 0x028, 0x01C, 0x020, 0x088, 0x06C, 0x034, 0x038, 0x03C, 0x040, 0x044,
	0x048, 0x024, 0x018, 0x01C, 0x020, 0x024, 0x020, 0x024, 0x028, 0x038, 0x040, 0x0A4,
	0x01C, 0x024, 0x088, 0x0C4, 0x0C8, 0x03C, 0x018, 0x01C, 0x020, 0x04C, 0x05C, 0x060,
	0x390, 0x028, 0x038, 0x06C, 0x1A4, 0x1A8, 0x1AC, 0x1B0, 0x1B4, 0x030, 0x038, 0x03C,
	0x024, 0x01C, 0x020, 0x090, 0x038, 0x038, 0x08C, 0x038, 0x0A4, 0x0A8, 0x1D4, 0x018,
	0x01C, 0x020, 0x024, 0x090, 0x094, 0x018, 0x01C, 0x020, 0x024, 0x018, 0x01C, 0x020,
	0x024, 0x020, 0x024, 0x028, 0x038, 0x040, 0x058, 0x018, 0x01C, 0x024, 0x028, 0x01C,
	0x020, 0x024, 0x088, 0x0C4, 0x0C8, 0x03C, 0x01C, 0x020, 0x024, 0x088, 0x03C, 0x098,
	0x02C, 0x030, 0x034, 0x1B8, 0x1C4, 0x180, 0x184, 0x188, 0x030, 0x034, 0x038, 0x108,
	0x10C, 0x114, 0x118, 0x120, 0x124, 0x12C, 0x130, 0x138, 0x13C, 0x144, 0x148, 0x150,
	0x154, 0x15C, 0x160, 0x168, 0x16C, 0x174, 0x178, 0x180, 0x184, 0x18C, 0x190, 0x198,
	0x19C, 0x1A4, 0x1A8, 0x1B0, 0x1B4, 0x1BC, 0x1C0, 0x1C8, 0x1CC, 0x1D4, 0x1D8, 0x1E0,
	0x1E4, 0x1EC, 0x1F0, 0x1F8, 0x1FC, 0x204, 0x208, 0x210, 0x214, 0x21C, 0x220, 0x228,
	0x22C, 0x234, 0x238, 0x240, 0x244, 0x24C, 0x250, 0x258, 0x25C, 0x264, 0x268, 0x270,
	0x274, 0x27C, 0x280, 0x288, 0x28C, 0x030, 0x030, 0x034, 0x038, 0x03C, 0x044, 0x048,
	0x02C, 0x030, 0x070, 0x074, 0x078, 0x018, 0x01C, 0x020, 0x024, 0x04C, 0x050, 0x054,
	0x058, 0x064, 0x068, 0x06C, 0x070, 0x028, 0x038, 0x080, 0x084, 0x088, 0x104, 0x108,
	0x10C, 0x090, 0x0A0, 0x0A4, 0x018, 0x01C, 0x020, 0x024, 0x090, 0x048, 0x024, 0x028,
	0x02C, 0x030, 0x034, 0x038, 0x01C, 0x020, 0x220, 0x01C, 0x020, 0x018, 0x01C
};
static const field_type_t field_types[] =
{
	{0x8C06FB28u, 0, 3, 0, 0},
	{0x8C0740D4u, 3, 1, 0, 0},
	{0x8C075B24u, 4, 4, 2, 0},
	{0x8C076BD8u, 10, 4, 0, 0},
	{0x8C077088u, 14, 1, 0, 0},
	{0x8C07722Cu, 15, 7, 0, 0},
	{0x8C078534u, 22, 2, 1, 0},
	{0x8C078778u, 25, 2, 1, 0},
	{0x8C078A68u, 28, 15, 0, 0},
	{0x8C07B26Cu, 43, 1, 0, 0},
	{0x8C07C41Cu, 44, 9, 0, 0},
	{0x8C07C7B0u, 53, 4, 1, 0},
	{0x8C07CA98u, 58, 4, 1, 0},
	{0x8C07CEA4u, 63, 4, 0, 0},
	{0x8C07D20Cu, 67, 4, 0, 0},
	{0x8C07D354u, 71, 4, 0, 0},
	{0x8C07D494u, 75, 6, 0, 0},
	{0x8C07DB84u, 81, 19, 1, 0},
	{0x8C07E404u, 101, 3, 0, 0},
	{0x8C07E8CCu, 104, 4, 0, 0},
	{0x8C07F71Cu, 108, 3, 2, 0},
	{0x8C07F9F4u, 113, 4, 3, 0},
	{0x8C07FC8Cu, 120, 4, 5, 0},
	{0x8C080238u, 129, 6, 2, 0},
	{0x8C080F3Cu, 137, 5, 0, 0},
	{0x8C0811A4u, 142, 6, 0, 0},
	{0x8C08121Cu, 148, 6, 0, 0},
	{0x8C08163Cu, 154, 5, 0, 0},
	{0x8C081DC0u, 159, 6, 0, 0},
	{0x8C082018u, 165, 4, 0, 0},
	{0x8C0821D8u, 169, 13, 0, 0},
	{0x8C082648u, 182, 5, 0, 0},
	{0x8C082950u, 187, 3, 0, 0},
	{0x8C08359Cu, 190, 6, 0, 0},
	{0x8C0888B4u, 196, 2, 0, 0},
	{0x8C089798u, 198, 1, 0, 0},
	{0x8C08A198u, 199, 4, 1, 0},
	{0x8C08B590u, 204, 4, 2, 0},
	{0x8C08D60Cu, 210, 4, 1, 0},
	{0x8C08EC88u, 215, 10, 2, 0},
	{0x8C0914E4u, 227, 5, 4, 0},
	{0x8C091968u, 236, 7, 0, 0},
	{0x8C091F44u, 243, 2, 0, 0},
	{0x8C09208Cu, 245, 5, 0, 0},
	{0x8C0921B4u, 250, 6, 2, 0},
	{0x8C092834u, 258, 15, 0, 0},
	{0x8C093034u, 273, 1, 1, 0},
	{0x8C09371Cu, 275, 7, 0, 0},
	{0x8C093B48u, 282, 1, 1, 0},
	{0x8C094128u, 284, 3, 0, 0},
	{0x8C0950E8u, 287, 3, 0, 0},
	{0x8C0954FCu, 290, 3, 3, 0},
	{0x8C096E2Cu, 296, 2, 0, 0},
	{0x8C0970E8u, 298, 3, 1, 0},
	{0x8C099990u, 302, 4, 0, 0},
	{0x8C09ACC4u, 306, 2, 0, 0},
	{0x8C09B3D4u, 308, 2, 0, 0},
	{0x8C09B660u, 310, 1, 0, 0},
	{0x8C09C624u, 311, 10, 3, 1},
	{0x8C09F550u, 325, 1, 0, 0},
	{0x8C09F904u, 326, 2, 0, 0},
	{0x8C0A0014u, 328, 1, 0, 0},
	{0x8C0A2758u, 329, 3, 2, 0},
	{0x8C0A2BA4u, 334, 2, 0, 0},
	{0x8C0A38E0u, 336, 1, 0, 0},
	{0x8C0A3CC0u, 337, 1, 0, 0},
	{0x8C0A4B28u, 338, 10, 0, 0},
	{0x8C0A5388u, 348, 1, 0, 0},
	{0x8C0A5BB8u, 349, 2, 0, 0},
	{0x8C0A7948u, 351, 3, 0, 0},
	{0x8C0A94CCu, 354, 1, 6, 0},
	{0x8C0AAF04u, 361, 1, 0, 0},
	{0x8C0AB094u, 362, 4, 0, 0},
	{0x8C0AB5E8u, 366, 3, 3, 0},
	{0x8C0AD560u, 372, 5, 1, 0},
	{0x8C0AEFA4u, 378, 7, 3, 0},
	{0x8C0B003Cu, 388, 5, 3, 0},
	{0x8C0B0C98u, 396, 1, 0, 0},
	{0x8C0B226Cu, 397, 2, 0, 0},
	{0x8C0B2E28u, 399, 1, 1, 0},
	{0x8C0B33ECu, 401, 0, 1, 0},
	{0x8C0B383Cu, 402, 1, 1, 0},
	{0x8C0B40C0u, 404, 2, 1, 0},
	{0x8C0B5244u, 407, 6, 0, 0},
	{0x8C0B5578u, 413, 4, 0, 0},
	{0x8C0B58E4u, 417, 4, 0, 0},
	{0x8C0B5D7Cu, 421, 3, 2, 0},
	{0x8C0B73ACu, 426, 0, 1, 0},
	{0x8C0B7ACCu, 427, 4, 0, 0},
	{0x8C0B8BA8u, 431, 6, 1, 0},
	{0x8C0B9734u, 438, 4, 2, 0},
	{0x8C0BA7ACu, 444, 5, 3, 0},
	{0x8C0BDD7Cu, 452, 69, 0, 0},
	{0x8C0BE60Cu, 521, 1, 0, 0},
	{0x8C0BE8A8u, 522, 4, 2, 0},
	{0x8C0BECACu, 528, 5, 0, 0},
	{0x8C0BF31Cu, 533, 12, 0, 0},
	{0x8C0C0448u, 545, 8, 3, 0},
	{0x8C0C15D8u, 556, 5, 0, 0},
	{0x8C0C5304u, 561, 1, 6, 0},
	{0x8C0C58D8u, 568, 0, 2, 0},
	{0x8C0C74F0u, 570, 1, 0, 0},
	{0x8C0C9738u, 571, 1, 0, 0},
	{0x8C0C9C10u, 572, 1, 0, 0},
	{0x8C0CA138u, 573, 2, 0, 0}
};
#define VAR_FIELDS_MAX 6
static const u32 var_fields[] =
{
	0x8C1D1510u, 0x8C1D1528u, 0x8C1D152Cu, 0x8C1D1530u, 0x8C1D1534u, 0x8C1EA4E4u
};
/* FIELDS END */
#define FIELD_TYPES (sizeof(field_types) / sizeof(field_types[0]))
#define VAR_FIELDS  ((unsigned)(sizeof(var_fields) / sizeof(var_fields[0])))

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
			cpu->pc = turn_steps(fps, p) ? GAME_PADS : cpu->pr;
			break;
		case TRAP_FRAME:
			put_back();
			pass = 0;
			if (turn_steps(fps, p))
			{
				mark_set(MARK_PICTURED, 0);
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
					{
						/* (nothing moved: the step's own picture) */
						mark_set(MARK_FLIGHT, 0);
						pass = 2;
					}
				}
			}
			break;
		case TRAP_SERVICE:
			/* (after the wait: the vertical blank the next turn is for) */
			if (turn_steps(fps, p))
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
 * longer than its vertical blank) has the tasks and the variables as
 * the step left them, and MARK says the draw is on its way. Here the
 * draw goes on to its end, where all of it is put back. */
static void settle(void)
{
	if (pass != 1 || !ram)
		return;
	put_back_state();
}

/* A state has been loaded: what was kept of the steps before is of
 * another time, and the pictures are the steps' own until two steps
 * have been seen again. A state saved in the middle of a picture's own
 * draw has the game as its step left it (settle()): that is set aside
 * here, for the end of that draw to put back what the rest of it
 * changes, at every setting of the option. (The heap's blocks are as that draw has them, and it gives
 * back what it took; the heap's three words are in the state.) */
static void loaded(unsigned fps)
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
	scene_end_off(GAME_SCENE_END);
	ram = pdc_patch_ram(RAM_BASE);
	if (!ram || !(mark() & MARK_FLIGHT))
		return;
	/* (with the option off the game's own call of the scene's end is
	 * written back only once that draw has ended through the trap) */
	if (!fps)
		scene_end_off(TRAP_END);
	keep(&aside);
	memcpy(aside_vars, ram + (VARS_BEGIN & RAM_MASK), sizeof(aside_vars));
	aside_heap_words[0] = rd32(MARK + 4);
	aside_heap_words[1] = rd32(MARK + 8);
	aside_heap_words[2] = rd32(MARK + 12);
	pass = 1;
}

const pdc_patch_title_t pdc_patch_title_ika =
{
	"T38706M", "V1.002", "patch_ika_fps_unlock",
	fps_unlock, cpu_percent, idle_loops, "patch_ika_code_opt", NULL, NULL, trap, settle, loaded
};
