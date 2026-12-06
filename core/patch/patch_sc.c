#include <string.h>

#include "patch_manager.h"

/* T1401N V1.000. FPS Unlock: docs/patch-sc.md */

static const pdc_patch_write_t sc_off[] =
{
	{0x8C010118u, 0x00000000u, 32}, {0x8C01011Cu, 0x00000000u, 32}, {0x8C010120u, 0x00000000u, 32},
	{0x8C010124u, 0x00000000u, 32}, {0x8C010128u, 0x00000000u, 32}, {0x8C01012Cu, 0x00000000u, 32},
	{0x8C010130u, 0x00000000u, 32}, {0x8C010134u, 0x00000000u, 32}, {0x8C010138u, 0x00000000u, 32},
	{0x8C01013Cu, 0x00000000u, 32}, {0x8C010140u, 0x00000000u, 32}, {0x8C010144u, 0x00000000u, 32},
	{0x8C010148u, 0x00000000u, 32}, {0x8C01014Cu, 0x00000000u, 32}, {0x8C010150u, 0x00000000u, 32},
	{0x8C010154u, 0x00000000u, 32}, {0x8C010158u, 0x00000000u, 32}, {0x8C01015Cu, 0x00000000u, 32},
	{0x8C010160u, 0x00000000u, 32}, {0x8C010164u, 0x00000000u, 32}, {0x8C010168u, 0x00000000u, 32},
	{0x8C01016Cu, 0x00000000u, 32}, {0x8C010170u, 0x00000000u, 32}, {0x8C010174u, 0x00000000u, 32},
	{0x8C010178u, 0x00000000u, 32}, {0x8C01017Cu, 0x00000000u, 32}, {0x8C010180u, 0x00000000u, 32},
	{0x8C010184u, 0x00000000u, 32}, {0x8C03144Cu, 0x9447D82Bu, 32}, {0x8C031450u, 0x34AC4B0Bu, 32},
	{0x8C031458u, 0x8B264011u, 32}, {0x8C03145Cu, 0x480BD42Cu, 32}, {0x8C031460u, 0xD32C0009u, 32},
	{0x8C031514u, 0x8C222D20u, 32}, {0x8C031518u, 0x8C02014Cu, 32}, {0x8C031524u, 0x8C063040u, 32},
	{0x8C031534u, 0x00090009u, 32}, {0x8C031538u, 0x00090009u, 32}
};

static const pdc_patch_write_t sc_on[] =
{
	{0x8C010118u, 0xE001D114u, 32}, {0x8C01011Cu, 0xD1142102u, 32}, {0x8C010120u, 0x2008D019u, 32},
	{0x8C010124u, 0x412B8901u, 32}, {0x8C010128u, 0x000B0009u, 32}, {0x8C01012Cu, 0xD1110009u, 32},
	{0x8C010130u, 0x0009AFF6u, 32}, {0x8C010134u, 0x2008D014u, 32}, {0x8C010138u, 0x94158902u, 32},
	{0x8C01013Cu, 0x34AC4B2Bu, 32}, {0x8C010140u, 0x412BD10Du, 32}, {0x8C010144u, 0x4011E000u, 32},
	{0x8C010148u, 0xD1088B05u, 32}, {0x8C01014Cu, 0x2102E002u, 32}, {0x8C010150u, 0x482BD40Au, 32},
	{0x8C010154u, 0xD10A0009u, 32}, {0x8C010158u, 0x0009412Bu, 32}, {0x8C01015Cu, 0xE303D103u, 32},
	{0x8C010160u, 0xD1082132u, 32}, {0x8C010164u, 0x0009412Bu, 32}, {0x8C010168u, 0x0009010Cu, 32},
	{0x8C01016Cu, 0xFFF00008u, 32}, {0x8C010170u, 0x8C063040u, 32}, {0x8C010174u, 0x8C02014Cu, 32},
	{0x8C010178u, 0x8C031458u, 32}, {0x8C01017Cu, 0x8C24A494u, 32}, {0x8C010180u, 0x8C0314AAu, 32},
	{0x8C010184u, 0x8C222D20u, 32}, {0x8C03144Cu, 0xD33AD82Bu, 32}, {0x8C031450u, 0x0009430Bu, 32},
	{0x8C031458u, 0x430BD336u, 32}, {0x8C03145Cu, 0x00090009u, 32}, {0x8C031460u, 0xD32C0009u, 32},
	{0x8C031514u, 0x8C01015Cu, 32}, {0x8C031518u, 0x8C01012Eu, 32}, {0x8C031524u, 0x8C010118u, 32},
	{0x8C031534u, 0x8C010146u, 32}, {0x8C031538u, 0x8C010134u, 32}
};

/* The waits of the display library (for the picture to be drawn, for a
 * vertical blank): each is a loop that calls a function that does
 * nothing and looks at a flag and a count the interrupt handlers set.
 * The call (jsr) is a sleep: the SH4 stands still until an interrupt. */
static const pdc_patch_write_t sc_idle_off[] =
{
	{0x8C2247FCu, 0x420Bu, 16}, {0x8C22483Cu, 0x420Bu, 16}, {0x8C224A62u, 0x420Bu, 16},
	{0x8C22529Cu, 0x420Bu, 16}, {0x8C2253EAu, 0x420Bu, 16}, {0x8C225512u, 0x420Bu, 16},
	{0x8C2256D2u, 0x420Bu, 16}, {0x8C225852u, 0x420Bu, 16}, {0x8C225888u, 0x420Bu, 16},
	{0x8C22591Eu, 0x420Bu, 16}, {0x8C228E40u, 0x420Bu, 16}, {0x8C229F66u, 0x420Bu, 16},
	{0x8C229F92u, 0x430Bu, 16}
};

static const pdc_patch_write_t sc_idle_on[] =
{
	{0x8C2247FCu, 0x001Bu, 16}, {0x8C22483Cu, 0x001Bu, 16}, {0x8C224A62u, 0x001Bu, 16},
	{0x8C22529Cu, 0x001Bu, 16}, {0x8C2253EAu, 0x001Bu, 16}, {0x8C225512u, 0x001Bu, 16},
	{0x8C2256D2u, 0x001Bu, 16}, {0x8C225852u, 0x001Bu, 16}, {0x8C225888u, 0x001Bu, 16},
	{0x8C22591Eu, 0x001Bu, 16}, {0x8C228E40u, 0x001Bu, 16}, {0x8C229F66u, 0x001Bu, 16},
	{0x8C229F92u, 0x001Bu, 16}
};

/* ---- the state between two steps ---- */

/* the patch's own words, after its code in the cave */
#define SC_FLAG      0x8C010188u /* this turn steps the fight */
#define SC_ACC       0x8C01018Cu /* sixtieths owed, in units of 1/(60*fps) s */
#define SC_SEQ       0x8C010190u /* the count of steps, to tell a state loaded */

/* the game's */
#define SC_RAM       0x8C000000u
#define SC_RAM_WORDS 0x00400000u
#define SC_VB_DESC   0x8C267304u /* -> the lists' descriptor */
#define SC_BLANKS    0x8C24A904u /* two counts of vertical blanks, kept by the game's handler */
#define SC_CAMERA    0x8C266D24u /* the view a picture is drawn with: a matrix of 4 by 4 */
#define SC_PAGE_WORDS 1024u
#define SC_PAGES     (SC_RAM_WORDS / SC_PAGE_WORDS)
/* what is looked at for words to put between two steps: the game's own
 * variables and its heap */
#define SC_FIRST_PAGE ((0x8C24A000u - SC_RAM) >> 12)
#define SC_LAST_PAGE  ((0x8CF00000u - SC_RAM) >> 12)
/* pages looked at a step for ones that have begun to change */
#define SC_SCAN_PAGES 64u
/* steps a page that has stopped changing is still compared for */
#define SC_PAGE_LIFE  120
#define SC_BLEND_MAX  32768u
/* words of a list a step may send for them to be put between two steps */
#define SC_SENT_MAX   16384u

/* The game's own variables: what a picture writes of them and reads back
 * for the next (the fighters' fades, what the lists were given) is put
 * back after a picture that is not the last of its step, so that a step
 * finds what one picture leaves. */
#define SC_OWN_FIRST  ((0x8C24A000u - SC_RAM) >> 12)
#define SC_OWN_LAST   ((0x8C27D000u - SC_RAM) >> 12)

static u32 sc_shadow[SC_RAM_WORDS]; /* the words as the last step left them */
static u8  sc_life[SC_PAGES];       /* > 0: a page that changes */
static u8  sc_drawn[SC_RAM_WORDS / 8]; /* words a picture writes itself: never changed for one */
static struct { u32 word; u32 value; } sc_blend[SC_BLEND_MAX];
static u32 sc_blends;       /* words standing changed for a picture */
static u32 sc_seq;          /* SC_SEQ as this side last left it */
static u32 sc_scan;         /* the next page to look at */
static u32 sc_lists[4];     /* the lists' ends after a step */
/* what the last two steps sent to each list kept in memory, [sc_sent_now]
 * the newer */
static u32 sc_sent[2][4][SC_SENT_MAX];
static u32 sc_sent_words[2][4];
static u8  sc_sent_now;
static u8  sc_sent_changed[4]; /* a list stands changed for a picture */
static u8  sc_shadow_ok;    /* sc_shadow holds the step before */
static u8  sc_lists_ok;
static u8  sc_own_ok;       /* sc_shadow holds all of the game's own variables */
static u32 sc_blanks[2];    /* SC_BLANKS as the last vertical blank left them */
static u32 sc_blank_acc;    /* sixtieths owed to them, as SC_ACC */
static u8  sc_drawing;      /* between the two calls round a picture */
static u8  sc_stepped;      /* the picture being drawn is a step's first */

static u32 *sc_ram(void)
{
	return (u32 *)pdc_patch_ram(SC_RAM);
}

static u32 sc_get(u32 address)
{
	return sc_ram()[(address - SC_RAM) >> 2];
}

static void sc_put(u32 address, u32 value)
{
	sc_ram()[(address - SC_RAM) >> 2] = value;
}

/* The lists' descriptor, 0 while the game has none */
static u32 sc_desc(void)
{
	const u32 desc = sc_get(SC_VB_DESC);

	if (desc < 0x8C010040u || desc >= 0x8D000000u - 0x40u || (desc & 3))
		return 0;
	return desc;
}

/* A word that holds a number of the size a game's are */
static int sc_number(u32 w)
{
	const u32 e = (w >> 23) & 0xFF;

	return (w << 1) == 0 || (e >= 0x67 && e <= 0x97);
}

static float sc_float(u32 w)
{
	float f;

	memcpy(&f, &w, sizeof(f));
	return f;
}

static float sc_abs(float f)
{
	return f < 0 ? -f : f;
}

/* Nothing kept is of the state in memory: a state was loaded */
static void sc_forget(void)
{
	memset(sc_life, 0, sizeof(sc_life));
	sc_blends    = 0;
	sc_shadow_ok = 0;
	sc_lists_ok  = 0;
	memset(sc_sent_words, 0, sizeof(sc_sent_words));
	memset(sc_sent_changed, 0, sizeof(sc_sent_changed));
	sc_own_ok    = 0;
	sc_drawing   = 0;
}

static void sc_sync(void)
{
	if (sc_get(SC_SEQ) != sc_seq)
	{
		sc_seq = sc_get(SC_SEQ);
		sc_forget();
	}
}

/* The words of 16 from first that changed over the step are put the
 * part t of the way from the step before, where both are numbers and
 * the step is no jump. The shadow is left holding the step's. */
static void sc_block(u32 *ram, u32 first, int blend, float t)
{
	float most = 0;
	u32 i;

	if (blend)
	{
		for (i = first; i < first + 16; i++)
		{
			if (sc_number(ram[i]) && sc_number(sc_shadow[i]))
			{
				const float a = sc_abs(sc_float(ram[i]));
				const float b = sc_abs(sc_float(sc_shadow[i]));

				if (a > most)
					most = a;
				if (b > most)
					most = b;
			}
		}
		most *= 0.125f;
		if (most < 0.75f)
			most = 0.75f;
	}
	for (i = first; i < first + 16; i++)
	{
		const u32 now = ram[i];
		const u32 was = sc_shadow[i];

		if (now == was)
			continue;
		sc_shadow[i] = now;
		if (blend && sc_blends < SC_BLEND_MAX
				&& !(sc_drawn[i >> 3] & (1 << (i & 7)))
				&& sc_number(now) && sc_number(was))
		{
			const float a = sc_float(was);
			const float b = sc_float(now);

			if (sc_abs(b - a) <= most)
			{
				const float f = a + (b - a) * t;
				u32 w;

				memcpy(&w, &f, sizeof(w));
				if (w != now)
				{
					ram[i] = w;
					sc_blend[sc_blends].word  = i;
					sc_blend[sc_blends].value = w;
					sc_blends++;
				}
			}
		}
	}
}

/* The view jumped over the step: a cut, with nothing between the two */
static int sc_cut(void)
{
	const u32 *now = sc_ram() + ((SC_CAMERA - SC_RAM) >> 2);
	const u32 *was = sc_shadow + ((SC_CAMERA - SC_RAM) >> 2);
	u32 i;

	for (i = 0; i < 15; i++)
	{
		const float d = sc_abs(sc_float(now[i]) - sc_float(was[i]));

		if (now[i] == was[i] || (i & 3) == 3)
			continue;
		if (!sc_number(now[i]) || !sc_number(was[i]))
			return 1;
		/* (a turn of the view, then its place) */
		if (d > (i < 12 ? 0.2f : 1.0f))
			return 1;
	}
	return 0;
}

/* The lists' buffers in memory, which are not state: pages [*lo, *hi) */
static void sc_list_pages(u32 *lo, u32 *hi)
{
	const u32 desc = sc_desc();
	u32 i;

	*lo = SC_PAGES;
	*hi = 0;
	if (!desc)
		return;
	for (i = 0; i < 4; i++)
	{
		const u32 base = sc_get(desc - 0x24 + i * 4) & 0x00FFFFFFu;

		if (!base)
			continue;
		if ((base >> 12) < *lo)
			*lo = base >> 12;
		if ((base >> 12) + 0x100 > *hi)
			*hi = (base >> 12) + 0x100;
	}
}

/* After a step: what changed since the one before it */
static void sc_step_pass(float t)
{
	u32 *ram = sc_ram();
	const int blend = sc_shadow_ok && t < 1.0f;
	u32 lo, hi, page, n;

	sc_blends = 0;
	sc_list_pages(&lo, &hi);
	/* what a picture's writes are taken back from is kept whole */
	sc_own_ok = 1;
	for (page = SC_OWN_FIRST; page < SC_OWN_LAST; page++)
	{
		if (!sc_life[page])
		{
			memcpy(sc_shadow + page * SC_PAGE_WORDS,
					ram + page * SC_PAGE_WORDS, SC_PAGE_WORDS * 4);
			sc_own_ok = 0;
		}
		sc_life[page] = SC_PAGE_LIFE + 1;
	}
	for (page = SC_FIRST_PAGE; page < SC_LAST_PAGE; page++)
	{
		const u32 first = page * SC_PAGE_WORDS;
		u32 b;

		if (!sc_life[page] || (page >= lo && page < hi))
			continue;
		if (!memcmp(ram + first, sc_shadow + first, SC_PAGE_WORDS * 4))
		{
			sc_life[page]--;
			continue;
		}
		sc_life[page] = SC_PAGE_LIFE;
		for (b = first; b < first + SC_PAGE_WORDS; b += 16)
			if (memcmp(ram + b, sc_shadow + b, 64))
				sc_block(ram, b, blend, t);
	}
	/* some of the rest, for pages that have begun to change */
	for (n = 0; n < SC_SCAN_PAGES; n++)
	{
		u32 first;

		if (sc_scan < SC_FIRST_PAGE || sc_scan >= SC_LAST_PAGE)
			sc_scan = SC_FIRST_PAGE;
		page  = sc_scan++;
		first = page * SC_PAGE_WORDS;
		if (sc_life[page] || (page >= lo && page < hi))
			continue;
		if (memcmp(ram + first, sc_shadow + first, SC_PAGE_WORDS * 4))
		{
			memcpy(sc_shadow + first, ram + first, SC_PAGE_WORDS * 4);
			sc_life[page] = SC_PAGE_LIFE;
		}
	}
	sc_shadow_ok = 1;
}

/* The words changed for a picture are the step's again. One the picture
 * wrote itself is the picture's own (a light's flicker, a fade it
 * counts): it keeps what the last picture of a step wrote, as it does
 * in the game, and is not changed for a picture again. */
static void sc_unblend(int last)
{
	u32 *ram = sc_ram();
	u32 i;

	for (i = 0; i < sc_blends; i++)
	{
		const u32 word = sc_blend[i].word;

		if (ram[word] != sc_blend[i].value)
		{
			sc_drawn[word >> 3] |= (u8)(1 << (word & 7));
			if (last)
				continue;
		}
		ram[word] = sc_shadow[word];
	}
	sc_blends = 0;
}

/* After a picture that is not the last of its step: what it wrote of
 * the game's own variables is taken back */
static void sc_undraw(void)
{
	u32 *ram = sc_ram();
	u32 page;

	if (!sc_own_ok)
		return;
	for (page = SC_OWN_FIRST; page < SC_OWN_LAST; page++)
	{
		const u32 first = page * SC_PAGE_WORDS;

		if (memcmp(ram + first, sc_shadow + first, SC_PAGE_WORDS * 4))
			memcpy(ram + first, sc_shadow + first, SC_PAGE_WORDS * 4);
	}
}

/* Where list i (0 to 3: the four that are kept in memory until the
 * picture is sent) begins and how many words a step has sent to it, 0
 * for none or for what cannot be */
static u32 *sc_list(u32 i, u32 *words)
{
	const u32 desc = sc_desc();
	u32 base, end;

	*words = 0;
	if (!desc)
		return NULL;
	base = (sc_get(desc - 0x24 + i * 4) & 0x00FFFFFFu) + 0x20;
	end  = sc_get(desc + 4 + i * 4) & 0x00FFFFFFu;
	if (base < 0x00010000u || end <= base || end - base > SC_SENT_MAX * 4
			|| ((base | end) & 3))
		return NULL;
	*words = (end - base) >> 2;
	return sc_ram() + (base >> 2);
}

/* After a step: what it sent to the lists is kept, and for a picture
 * between this step and the last it is put between the two, where both
 * sent the same things. */
static void sc_sent_pass(int blend, float t)
{
	const u8 now = (u8)(sc_sent_now ^ 1);
	u32 i;

	for (i = 0; i < 4; i++)
	{
		u32 words, w;
		u32 *list       = sc_list(i, &words);
		u32 *kept       = sc_sent[now][i];
		const u32 *was  = sc_sent[sc_sent_now][i];

		sc_sent_words[now][i] = words;
		sc_sent_changed[i]    = 0;
		if (!words)
			continue;
		memcpy(kept, list, words * 4);
		if (!blend || sc_sent_words[sc_sent_now][i] != words)
			continue;
		/* the same things: every word that is no number is the same */
		for (w = 0; w < words; w++)
			if (kept[w] != was[w]
					&& !(sc_number(kept[w]) && sc_number(was[w])))
				break;
		if (w < words)
			continue;
		for (w = 0; w < words; w += 8)
		{
			float most = 0;
			u32 k;

			for (k = w; k < w + 8 && k < words; k++)
				if (sc_number(kept[k]))
				{
					const float a = sc_abs(sc_float(kept[k]));

					if (a > most)
						most = a;
				}
			most *= 0.125f;
			if (most < 0.75f)
				most = 0.75f;
			for (k = w; k < w + 8 && k < words; k++)
				if (kept[k] != was[k]
						&& sc_abs(sc_float(kept[k]) - sc_float(was[k])) > most)
					break;
			if (k < w + 8 && k < words)
				continue;
			for (k = w; k < w + 8 && k < words; k++)
				if (kept[k] != was[k])
				{
					const float a = sc_float(was[k]);
					const float f = a + (sc_float(kept[k]) - a) * t;

					memcpy(&list[k], &f, sizeof(f));
					sc_sent_changed[i] = 1;
				}
		}
	}
	sc_sent_now = now;
}

/* The lists hold what the step sent again */
static void sc_sent_back(void)
{
	u32 i;

	for (i = 0; i < 4; i++)
	{
		u32 words;
		u32 *list;

		if (!sc_sent_changed[i])
			continue;
		sc_sent_changed[i] = 0;
		list = sc_list(i, &words);
		/* (the picture has sent more since: the list is longer now) */
		if (list && words >= sc_sent_words[sc_sent_now][i])
			memcpy(list, sc_sent[sc_sent_now][i],
					sc_sent_words[sc_sent_now][i] * 4);
	}
}

static void sc_call(unsigned fps, u32 value)
{
	u32 acc;

	if (fps <= 60)
		return;
	sc_sync();
	acc = sc_get(SC_ACC);
	if (acc >= fps)
		acc = 0;
	switch (value)
	{
		case 1: /* a turn begins, at the pads: does it step? */
			acc = (acc + 60) % fps;
			sc_put(SC_ACC, acc);
			sc_put(SC_FLAG, acc < 60);
			if (acc < 60)
				sc_put(SC_SEQ, ++sc_seq);
			break;
		case 2: /* before the picture */
		{
			const u32 desc = sc_desc();
			u32 i;

			sc_stepped = sc_get(SC_FLAG) != 0;
			if (sc_stepped)
			{
				float t   = (float)(acc + fps - 60) / (float)fps;
				int blend = sc_shadow_ok && t < 1.0f;

				if (blend && sc_cut())
				{
					blend = 0;
					t     = 1.0f;
				}

				sc_step_pass(t);
				sc_sent_pass(blend, t);
				for (i = 0; desc && i < 4; i++)
					sc_lists[i] = sc_get(desc + 4 + i * 4);
				sc_lists_ok = desc != 0;
			}
			else if (sc_lists_ok && desc)
			{
				/* what the step sent to the lists is still in them */
				for (i = 0; i < 4; i++)
					sc_put(desc + 4 + i * 4, sc_lists[i]);
			}
			sc_drawing = 1;
			break;
		}
		case 3: /* after it */
			if (!sc_drawing)
				break;
			sc_drawing = 0;
			sc_sent_back();
			if ((acc + 60) % fps >= 60)
			{
				/* another picture of this step follows */
				sc_unblend(0);
				sc_undraw();
			}
			else
				sc_unblend(1);
			break;
		default:
			break;
	}
}

static void sc_vblank(unsigned fps)
{
	if (fps <= 60)
		return;
	/* (before the game's first turn, as after a reset: a turn steps) */
	if (!sc_get(SC_SEQ))
	{
		if (sc_seq)
		{
			sc_seq = 0;
			sc_forget();
		}
		sc_put(SC_FLAG, 1);
	}
	/* The game counts vertical blanks for what it times by them: its two
	 * counts go up sixty times a second, as they do at its own rate. One
	 * that has gone up by one since the last blank, at a blank that is
	 * not a sixtieth's, is put back by it. */
	{
		const int sixtieth = (sc_blank_acc += 60) >= fps;
		u32 i;

		if (sixtieth)
			sc_blank_acc -= fps;
		for (i = 0; i < 2; i++)
		{
			u32 count = sc_get(SC_BLANKS + i * 4);

			if (!sixtieth && count == sc_blanks[i] + 1)
				sc_put(SC_BLANKS + i * 4, --count);
			sc_blanks[i] = count;
		}
	}
	/* a picture is never left standing changed over a vertical blank,
	 * where a state may be saved */
	if (sc_drawing)
	{
		if (sc_blends)
			sc_unblend(1);
		sc_sent_back();
	}
}

static const pdc_patch_write_t *fps_unlock(unsigned fps, size_t *count)
{
	if (fps == 90 || fps == 120)
	{
		*count = sizeof(sc_on) / sizeof(sc_on[0]);
		return sc_on;
	}
	if (fps == 0 || fps == 60)
	{
		/* off, and 60: the game's own program */
		*count = sizeof(sc_off) / sizeof(sc_off[0]);
		return sc_off;
	}
	*count = 0;
	return NULL;
}

static const pdc_patch_write_t *idle_loops(int on, size_t *count)
{
	*count = sizeof(sc_idle_on) / sizeof(sc_idle_on[0]);
	return on ? sc_idle_on : sc_idle_off;
}

static unsigned cpu_percent(unsigned fps)
{
	return fps > 60 ? fps * 100 / 60 : 100;
}

const pdc_patch_title_t pdc_patch_title_sc =
{
	"T1401N", "V1.000", "patch_sc_fps_unlock",
	fps_unlock, cpu_percent, idle_loops, "patch_sc_code_opt", sc_vblank, sc_call, NULL, NULL
};
