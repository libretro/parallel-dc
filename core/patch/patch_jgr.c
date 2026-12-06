#include <string.h>
#include "patch_manager.h"

/* MK-51058 V1.005. FPS Unlock and the idle loops: docs/patch-jgr.md
 *
 * The game steps its logic and draws once a turn of its loop, a turn
 * every second vertical blank, and has no time step: a step is a
 * thirtieth. With FPS Unlock a turn is a vertical blank and draws a
 * picture, and the logic steps every 2, 3 or 4 turns: thirty steps a
 * second at 60, 90 and 120 Hz. The turns between two steps draw the
 * state put between the two, by vblank() here; the turn's code (at
 * 0x8C004000, in the 16 KiB the system leaves empty below the boot
 * file) draws, puts back what was changed for the picture, and steps
 * when its count of turns says so. A picture is up to a step behind
 * the newest state.
 */

/* The turn's control block and the list of words to put back */
#define JGR_CTL        0x8C004180u
#define JGR_LIST       0x8C0041A0u
#define JGR_LIST_ROOM  1996u
#define JGR_LIST2      0x8C008400u
#define JGR_LIST_MAX   (JGR_LIST_ROOM + 1664u)
/* (TURN: 1 while the turn runs, 2 once it is over, 3 once the next is
 * prepared here; PHASE: turns since the last step; STEPS: steps so far;
 * UNDO, UNDO2: pairs in the two lists; TURNS: turns to a step) */
#define CTL_TURN  0
#define CTL_PHASE 4
#define CTL_STEPS 8
#define CTL_UNDO  12
#define CTL_UNDO2 16
#define CTL_TURNS 20
#define JGR_DRAWS      0x8C2E9D04u
/* (the angle the sky is turned by, which its drawing adds to) */
#define JGR_SKY        0x8C2FAC44u

/* The game's state: its own variables, and its heap below the display
 * lists. (The libraries' variables lie between the two.) */
#define JGR_VARS       0x8C2B9000u
#define JGR_VARS_END   0x8C2FE000u
#define JGR_HEAP       0x8C35C000u
#define JGR_HEAP_END   0x8C5E0000u
#define JGR_VARS_WORDS ((JGR_VARS_END - JGR_VARS) / 4)
#define JGR_WORDS      (JGR_VARS_WORDS + (JGR_HEAP_END - JGR_HEAP) / 4)
#define JGR_CHANGES    8192u

/* The turn (from 0x8C004000; its source is in the document), then: the
 * loop's call of its turn goes there, and the display driver takes a new
 * picture at every vertical blank, where it counted two. */
static const pdc_patch_write_t jgr_on[] =
{
	{0x8C004000u, 0xD8252F86u, 32},
	{0x8C004004u, 0xE0016182u, 32},
	{0x8C004008u, 0x21182802u, 32},
	{0x8C00400Cu, 0xD0298921u, 32},
	{0x8C004010u, 0x20086002u, 32},
	{0x8C004014u, 0xD0288908u, 32},
	{0x8C004018u, 0x0009400Bu, 32},
	{0x8C00401Cu, 0x400BD027u, 32},
	{0x8C004020u, 0xD0270009u, 32},
	{0x8C004024u, 0x0009400Bu, 32},
	{0x8C004028u, 0xD21C5183u, 32},
	{0x8C00402Cu, 0x0009B02Au, 32},
	{0x8C004030u, 0xD21B5184u, 32},
	{0x8C004034u, 0x0009B026u, 32},
	{0x8C004038u, 0x1803E000u, 32},
	{0x8C00403Cu, 0xD01D1804u, 32},
	{0x8C004040u, 0x20086002u, 32},
	{0x8C004044u, 0x50818905u, 32},
	{0x8C004048u, 0x18017001u, 32},
	{0x8C00404Cu, 0x30125185u, 32},
	{0x8C004050u, 0xE0008B0Au, 32},
	{0x8C004054u, 0xD0151801u, 32},
	{0x8C004058u, 0x0009400Bu, 32},
	{0x8C00405Cu, 0x400BD014u, 32},
	{0x8C004060u, 0x50820009u, 32},
	{0x8C004064u, 0x18027001u, 32},
	{0x8C004068u, 0x400BD00Eu, 32},
	{0x8C00406Cu, 0x20080009u, 32},
	{0x8C004070u, 0xD00D8902u, 32},
	{0x8C004074u, 0x0009400Bu, 32},
	{0x8C004078u, 0x2802E002u, 32},
	{0x8C00407Cu, 0x4F2668F6u, 32},
	{0x8C004080u, 0xE000000Bu, 32},
	{0x8C004084u, 0x89042118u, 32},
	{0x8C004088u, 0x60266326u, 32},
	{0x8C00408Cu, 0x41102302u, 32},
	{0x8C004090u, 0x000B8BFAu, 32},
	{0x8C004094u, 0x00090009u, 32},
	{0x8C004098u, 0x8C004180u, 32},
	{0x8C00409Cu, 0x8C0041A0u, 32},
	{0x8C0040A0u, 0x8C008400u, 32},
	{0x8C0040A4u, 0x8C0C5384u, 32},
	{0x8C0040A8u, 0x8C0C5254u, 32},
	{0x8C0040ACu, 0x8C0B2828u, 32},
	{0x8C0040B0u, 0x8C0B2A60u, 32},
	{0x8C0040B4u, 0x8C2E9D04u, 32},
	{0x8C0040B8u, 0x8C0FC8DCu, 32},
	{0x8C0040BCu, 0x8C0B2F18u, 32},
	{0x8C0040C0u, 0x8C0FC914u, 32},
	/* the turn goes to the cave */
	{0x8C014378u, 0x8C004000u, 32},
	{0x8C01433Cu, 0x0000402Bu, 16},
	/* a picture each vertical blank */
	{0x8C223416u, 0x00000008u, 16}
};

static const pdc_patch_write_t jgr_off[] =
{
	{0x8C004000u, 0x00000000u, 32},
	{0x8C004004u, 0x00000000u, 32},
	{0x8C004008u, 0x00000000u, 32},
	{0x8C00400Cu, 0x00000000u, 32},
	{0x8C004010u, 0x00000000u, 32},
	{0x8C004014u, 0x00000000u, 32},
	{0x8C004018u, 0x00000000u, 32},
	{0x8C00401Cu, 0x00000000u, 32},
	{0x8C004020u, 0x00000000u, 32},
	{0x8C004024u, 0x00000000u, 32},
	{0x8C004028u, 0x00000000u, 32},
	{0x8C00402Cu, 0x00000000u, 32},
	{0x8C004030u, 0x00000000u, 32},
	{0x8C004034u, 0x00000000u, 32},
	{0x8C004038u, 0x00000000u, 32},
	{0x8C00403Cu, 0x00000000u, 32},
	{0x8C004040u, 0x00000000u, 32},
	{0x8C004044u, 0x00000000u, 32},
	{0x8C004048u, 0x00000000u, 32},
	{0x8C00404Cu, 0x00000000u, 32},
	{0x8C004050u, 0x00000000u, 32},
	{0x8C004054u, 0x00000000u, 32},
	{0x8C004058u, 0x00000000u, 32},
	{0x8C00405Cu, 0x00000000u, 32},
	{0x8C004060u, 0x00000000u, 32},
	{0x8C004064u, 0x00000000u, 32},
	{0x8C004068u, 0x00000000u, 32},
	{0x8C00406Cu, 0x00000000u, 32},
	{0x8C004070u, 0x00000000u, 32},
	{0x8C004074u, 0x00000000u, 32},
	{0x8C004078u, 0x00000000u, 32},
	{0x8C00407Cu, 0x00000000u, 32},
	{0x8C004080u, 0x00000000u, 32},
	{0x8C004084u, 0x00000000u, 32},
	{0x8C004088u, 0x00000000u, 32},
	{0x8C00408Cu, 0x00000000u, 32},
	{0x8C004090u, 0x00000000u, 32},
	{0x8C004094u, 0x00000000u, 32},
	{0x8C004098u, 0x00000000u, 32},
	{0x8C00409Cu, 0x00000000u, 32},
	{0x8C0040A0u, 0x00000000u, 32},
	{0x8C0040A4u, 0x00000000u, 32},
	{0x8C0040A8u, 0x00000000u, 32},
	{0x8C0040ACu, 0x00000000u, 32},
	{0x8C0040B0u, 0x00000000u, 32},
	{0x8C0040B4u, 0x00000000u, 32},
	{0x8C0040B8u, 0x00000000u, 32},
	{0x8C0040BCu, 0x00000000u, 32},
	{0x8C0040C0u, 0x00000000u, 32},
	{0x8C014378u, 0x8C0B2828u, 32},
	{0x8C01433Cu, 0x0000400Bu, 16},
	{0x8C223416u, 0x00004211u, 16}
};

/* The display driver's two waits for a vertical blank's work to be done
 * (a picture taken, a render over): each turn of them called a function
 * that does nothing and looked again. They sleep until an interrupt
 * instead; what they wait for is set by the vertical blank's handler. */
static const pdc_patch_write_t jgr_idle_on[] =
{
	{0x8C22623Cu, 0x0000001Bu, 16},
	{0x8C22627Cu, 0x0000001Bu, 16}
};

static const pdc_patch_write_t jgr_idle_off[] =
{
	{0x8C22623Cu, 0x0000420Bu, 16},
	{0x8C22627Cu, 0x0000420Bu, 16}
};

static const pdc_patch_write_t *idle_loops(int on, size_t *count)
{
	*count = sizeof(jgr_idle_on) / sizeof(jgr_idle_on[0]);
	return on ? jgr_idle_on : jgr_idle_off;
}

static const pdc_patch_write_t *fps_unlock(unsigned fps, size_t *count)
{
	if (fps == 0)
	{
		*count = sizeof(jgr_off) / sizeof(jgr_off[0]);
		return jgr_off;
	}
	if (fps == 60 || fps == 90 || fps == 120)
	{
		*count = sizeof(jgr_on) / sizeof(jgr_on[0]);
		return jgr_on;
	}
	*count = 0;
	return NULL;
}

/* A turn, with the drawing of the heaviest scene measured, has to be
 * over before the next vertical blank: twice the game's speed at 60 Hz,
 * and a quarter more for what was not measured */
static unsigned cpu_percent(unsigned fps)
{
	return fps == 60 ? 250 : fps == 90 ? 375 : fps == 120 ? 500 : 100;
}

/* A word of the state that the last step changed */
typedef struct jgr_change
{
	u32 index;      /* which word of the state */
	u32 from, to;   /* before the step and after it */
} jgr_change_t;

static u32 jgr_snap[JGR_WORDS];
static jgr_change_t jgr_changes[2][JGR_CHANGES];
static unsigned jgr_count[2];
static unsigned jgr_now;       /* which of the two is the last step's */
static u32 jgr_steps;          /* steps the state kept is the state after */
static int jgr_synced;

static u32 rd32(const u8 *p)
{
	return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static void wr32(u8 *p, u32 v)
{
	p[0] = (u8)v;
	p[1] = (u8)(v >> 8);
	p[2] = (u8)(v >> 16);
	p[3] = (u8)(v >> 24);
}

static float as_float(u32 v)
{
	float f;

	memcpy(&f, &v, sizeof(f));
	return f;
}

static u32 as_word(float f)
{
	u32 v;

	memcpy(&v, &f, sizeof(v));
	return v;
}

/* Where word @index of the state is */
static u32 jgr_address(u32 index)
{
	return index < JGR_VARS_WORDS ? JGR_VARS + index * 4
		: JGR_HEAP + (index - JGR_VARS_WORDS) * 4;
}

/* A number the game could be drawing with: zero, or of a size between a
 * millionth and some millions */
static int is_number(u32 v)
{
	const u32 e = (v >> 23) & 0xFF;

	return (v << 1) == 0 || (e >= 0x68 && e <= 0x98);
}

/* The words of one part of the state that the step changed */
static unsigned jgr_note_part(const u8 *part, u32 first, u32 words,
		jgr_change_t *out, unsigned n)
{
	u32 i;

	for (i = 0; i < words; i++)
	{
		u32 v;

		memcpy(&v, part + i * 4, 4);
		if (v == jgr_snap[first + i])
			continue;
		if (n < JGR_CHANGES)
		{
			out[n].index = first + i;
			out[n].from  = rd32((const u8 *)&jgr_snap[first + i]);
			out[n].to    = rd32(part + i * 4);
			n++;
		}
		jgr_snap[first + i] = v;
	}
	return n;
}

/* The words the step changed, and the state as it is now */
static void jgr_note_step(void)
{
	const unsigned now = jgr_now ^ 1;
	unsigned n;

	n = jgr_note_part(pdc_patch_ram(JGR_VARS), 0, JGR_VARS_WORDS, jgr_changes[now], 0);
	n = jgr_note_part(pdc_patch_ram(JGR_HEAP), JGR_VARS_WORDS, JGR_WORDS - JGR_VARS_WORDS,
			jgr_changes[now], n);
	jgr_count[now] = n;
	jgr_now        = now;
}

/* The change of word @index among @c, NULL for none */
static const jgr_change_t *jgr_find(const jgr_change_t *c, unsigned n, u32 index)
{
	unsigned lo = 0, hi = n;

	while (lo < hi)
	{
		const unsigned mid = (lo + hi) / 2;

		if (c[mid].index < index)
			lo = mid + 1;
		else
			hi = mid;
	}
	return lo < n && c[lo].index == index ? &c[lo] : NULL;
}

/* The change at word @index of @c begins a pair that could be a joint:
 * two words side by side, neither an address, the second of 16 bits,
 * and the six words after them as they were */
static const jgr_change_t *jgr_pair(const jgr_change_t *all, unsigned n, u32 index)
{
	const jgr_change_t *c = jgr_find(all, n, index);
	u32 k;

	if (!c || c + 1 >= all + n || c[1].index != index + 1
			|| (c[1].from | c[1].to) > 0xFFFFu
			|| (c->from >> 24) == 0x8C || (c->to >> 24) == 0x8C)
		return NULL;
	for (k = 2; k < 8; k++)
		if (jgr_find(all, n, index + k))
			return NULL;
	return c;
}

/* A joint of a figure's pose: three 16-bit angles in a word and the half
 * of the next, every 32 bytes. @c is one if it is such a pair in a row
 * of three, 32 bytes apart. */
static int jgr_is_joint(const jgr_change_t *all, unsigned n, const jgr_change_t *c)
{
	const u32 i = c->index;
	int before, after;

	if (!jgr_pair(all, n, i))
		return 0;
	before = i >= 8 && jgr_pair(all, n, i - 8) != NULL;
	after  = jgr_pair(all, n, i + 8) != NULL;
	return (before && after)
		|| (before && i >= 16 && jgr_pair(all, n, i - 16))
		|| (after && jgr_pair(all, n, i + 16));
}

/* A 16-bit angle @num / @den of the way round, the short way; as it is
 * after the step if that is more than an eighth of a turn */
static u32 jgr_angle(u32 from, u32 to, unsigned num, unsigned den)
{
	int d = (int)((to - from) & 0xFFFFu);

	if (d >= 0x8000)
		d -= 0x10000;
	if (d > 0x2000 || d < -0x2000)
		return to & 0xFFFFu;
	return (u32)((int)(from & 0xFFFFu) + d * (int)num / (int)den) & 0xFFFFu;
}

/* What word @i of the step's changes is for a picture @num / @den of the
 * way from before the step to after it. A number is moved if it went on
 * as it had been going, by between a third of its step before and three
 * times it; a pose's angles are moved the short way round; anything else
 * is as it is after the step. *@pair: the word after it is the rest of a
 * joint, and *@second what that one is. */
static u32 jgr_word(const jgr_change_t *c, unsigned n, const jgr_change_t *p,
		unsigned pn, unsigned i, unsigned num, unsigned den, int *pair, u32 *second)
{
	const jgr_change_t *before;

	*pair = 0;
	if (jgr_is_joint(c, n, &c[i]))
	{
		*pair   = 1;
		*second = jgr_angle(c[i + 1].from, c[i + 1].to, num, den);
		return jgr_angle(c[i].from, c[i].to, num, den)
			| (jgr_angle(c[i].from >> 16, c[i].to >> 16, num, den) << 16);
	}
	before = jgr_find(p, pn, c[i].index);
	/* (not a number: words that keep their lower half, as colours and
	 * packed fields do) */
	if (before && before->to == c[i].from
			&& is_number(c[i].from) && is_number(c[i].to) && is_number(before->from)
			&& (((c[i].from ^ c[i].to) & 0xFFFFu) || !(c[i].to & 0xFFFFu)))
	{
		const float from = as_float(c[i].from);
		const float to   = as_float(c[i].to);
		float step = to - from;
		float last = from - as_float(before->from);

		if (step < 0.0f)
			step = -step;
		if (last < 0.0f)
			last = -last;
		if (step <= 3.0f * last && last <= 3.0f * step)
			return as_word(from + (to - from) * (float)num / (float)den);
	}
	return c[i].to;
}

/* The list's pair @undo: word @address is put back as @value */
static unsigned jgr_pair_put(unsigned undo, u32 address, u32 value)
{
	u8 *pair = undo < JGR_LIST_ROOM ? pdc_patch_ram(JGR_LIST + undo * 8)
		: pdc_patch_ram(JGR_LIST2 + (undo - JGR_LIST_ROOM) * 8);

	wr32(pair, address);
	wr32(pair + 4, value);
	return undo + 1;
}

/* The state put between the last two steps for a picture; the list has
 * what the turn puts back after it: the words moved, and the count the
 * drawing of the sky turns it by, which is to go on once a step. */
static unsigned jgr_between(unsigned num, unsigned den)
{
	const jgr_change_t *c = jgr_changes[jgr_now];
	const jgr_change_t *p = jgr_changes[jgr_now ^ 1];
	const unsigned n  = jgr_count[jgr_now];
	const unsigned pn = jgr_count[jgr_now ^ 1];
	unsigned i, undo;
	u32 value, second;
	int pair;

	undo = jgr_pair_put(0, JGR_SKY, rd32(pdc_patch_ram(JGR_SKY)));
	for (i = 0; i < n && undo + 1 < JGR_LIST_MAX; i++)
	{
		value = jgr_word(c, n, p, pn, i, num, den, &pair, &second);
		if (pair)
		{
			wr32(pdc_patch_ram(jgr_address(c[i].index)), value);
			undo = jgr_pair_put(undo, jgr_address(c[i].index), c[i].to);
			i++;
			wr32(pdc_patch_ram(jgr_address(c[i].index)), second);
			undo = jgr_pair_put(undo, jgr_address(c[i].index), c[i].to);
		}
		else if (value != c[i].to)
		{
			wr32(pdc_patch_ram(jgr_address(c[i].index)), value);
			undo = jgr_pair_put(undo, jgr_address(c[i].index), c[i].to);
		}
	}
	return undo;
}

static void vblank(unsigned fps)
{
	u8 *ctl = pdc_patch_ram(JGR_CTL);
	const unsigned turns = fps / 30;
	unsigned undo = 0;
	u32 steps, phase;

	/* (the turn's code is there, and no turn is running) */
	if (rd32(pdc_patch_ram(0x8C014378u)) != 0x8C004000u)
		return;
	wr32(ctl + CTL_TURNS, turns);
	if (rd32(ctl + CTL_TURN) != 2)
		return;
	steps = rd32(ctl + CTL_STEPS);
	phase = rd32(ctl + CTL_PHASE);
	if (jgr_synced && steps == jgr_steps + 1)
		jgr_note_step();
	else if (!jgr_synced || steps != jgr_steps)
	{
		/* From here: nothing is known of the steps before */
		memcpy(jgr_snap, pdc_patch_ram(JGR_VARS), JGR_VARS_WORDS * 4);
		memcpy(jgr_snap + JGR_VARS_WORDS, pdc_patch_ram(JGR_HEAP),
				(JGR_WORDS - JGR_VARS_WORDS) * 4);
		jgr_count[0] = jgr_count[1] = 0;
		jgr_synced   = 1;
	}
	jgr_steps = steps;

	/* The turn to come draws, then steps if it is the last before one */
	if (rd32(pdc_patch_ram(JGR_DRAWS)) != 0 && phase + 1 < turns)
		undo = jgr_between(phase + 1, turns);
	wr32(ctl + CTL_UNDO, undo < JGR_LIST_ROOM ? undo : JGR_LIST_ROOM);
	wr32(ctl + CTL_UNDO2, undo < JGR_LIST_ROOM ? 0 : undo - JGR_LIST_ROOM);
	wr32(ctl + CTL_TURN, 3);
}

const pdc_patch_title_t pdc_patch_title_jgr =
{
	"MK-51058", "V1.005", "patch_jgr_fps_unlock",
	fps_unlock, cpu_percent, idle_loops, "patch_jgr_code_opt", vblank, NULL, NULL, NULL
};
