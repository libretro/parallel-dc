#include <math.h>
#include <string.h>
#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
#elif defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#endif

#include "patch_manager.h"
#include "hw/sh4/sh4_if.h"
#include "hw/sh4/sh4_mem.h"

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
	{0x8C031534u, 0x00090009u, 32}, {0x8C031538u, 0x00090009u, 32},
	{0x8C27C800u, 0x00000000u, 32},
	{0x8C27C804u, 0x00000000u, 32},
	{0x8C27C808u, 0x00000000u, 32},
	{0x8C27C80Cu, 0x00000000u, 32},
	{0x8C27C810u, 0x00000000u, 32},
	{0x8C27C814u, 0x00000000u, 32},
	{0x8C27C818u, 0x00000000u, 32},
	{0x8C27C81Cu, 0x00000000u, 32},
	{0x8C27C820u, 0x00000000u, 32},
	{0x8C27C824u, 0x00000000u, 32},
	{0x8C27C828u, 0x00000000u, 32},
	{0x8C27C82Cu, 0x00000000u, 32}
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
	{0x8C031514u, 0x8C01015Cu, 32}, {0x8C031518u, 0x8C27C800u, 32}, {0x8C031524u, 0x8C010118u, 32},
	{0x8C031534u, 0x8C010146u, 32}, {0x8C031538u, 0x8C010134u, 32},
	/* The loop's call of the fade, in memory the game never uses (after
	 * its variables): it tells the core before the fade (4) and, on a
	 * turn that steps, calls it and tells the core after (5). */
	{0x8C27C800u, 0xE004D108u, 32},
	{0x8C27C804u, 0xD2082102u, 32},
	{0x8C27C808u, 0x20086022u, 32},
	{0x8C27C80Cu, 0x4F228907u, 32},
	{0x8C27C810u, 0x410BD106u, 32},
	{0x8C27C814u, 0x4F260009u, 32},
	{0x8C27C818u, 0xE005D102u, 32},
	{0x8C27C81Cu, 0x000B2102u, 32},
	{0x8C27C820u, 0x00090009u, 32},
	{0x8C27C824u, 0xFFF00008u, 32},
	{0x8C27C828u, 0x8C010188u, 32},
	{0x8C27C82Cu, 0x8C02014Cu, 32}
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
/* Its lowest byte: sixtieths owed, in units of 1/(60*fps) s. The next:
 * the same for the game's two counts of vertical blanks. The two above:
 * those counts' lowest bytes as the last vertical blank left them. */
#define SC_ACC       0x8C01018Cu
#define SC_SEQ       0x8C010190u /* the count of steps */
/* Where the last step left the four lists' ends: 24 bits each in three
 * words (the fourth's a byte at the top of each), all 0 for none. */
#define SC_ENDS      0x8C010194u
/* All that a turn goes by is in those words, which are the state's: what
 * is kept on this side is for the pictures alone. */

/* the game's */
#define SC_RAM       0x8C000000u
#define SC_RAM_WORDS 0x00400000u
#define SC_VB_DESC   0x8C267304u /* -> the lists' descriptor */
/* The game's handler of the vertical blank counts them here, and keeps
 * the count with its lowest bit turned over in the word after */
#define SC_BLANKS    0x8C24A904u
#define SC_CAMERA    0x8C266D24u /* the view a picture is drawn with: a matrix of 4 by 4 */
#define SC_PAGE_WORDS 1024u
#define SC_PAGES     (SC_RAM_WORDS / SC_PAGE_WORDS)
/* what is looked at for words to put between two steps: the game's own
 * variables and its heap */
#define SC_FIRST_PAGE ((0x8C24A000u - SC_RAM) >> 12)
#define SC_LAST_PAGE  ((0x8CF00000u - SC_RAM) >> 12)
/* Pages looked at a step for ones that have begun to change: all of
 * them in 13 steps. A page is kept the first time round and compared
 * from the second. */
#define SC_SCAN_PAGES 256u
/* steps a page that has stopped changing is still compared for */
#define SC_PAGE_LIFE  120
#define SC_BLEND_MAX  32768u
/* words of a list a step may send for them to be put between two steps */
#define SC_SENT_MAX   32768u
/* words of its own variables a picture may write for them to be taken
 * back before the next of its step */
#define SC_UNDO_MAX   4096u
/* how far from its start a list may reach: what is taken for the lists'
 * buffers, which are no state */
#define SC_LIST_BYTES 0x00100000u
/* Steps seen since a state was loaded before a picture is drawn from
 * anything but its step: more than a frontend that runs ahead or
 * rewinds runs between two loads, so that with one the frames are the
 * same whichever of them were run before. */
#define SC_WARM       16

/* The game's own variables: what a picture writes of them and reads back
 * for the next (the fighters' fades, the flags it clears, what the lists
 * were given) is taken back before another picture of the same step, so
 * that a step finds what one picture leaves. Between two pictures memory
 * holds what the first left, as it does at the game's own rate. */
#define SC_OWN_FIRST  ((0x8C24A000u - SC_RAM) >> 12)
#define SC_OWN_LAST   ((0x8C27D000u - SC_RAM) >> 12)
/* Among them, what the interrupts' handlers keep (the pad's library, the
 * counts of vertical blanks): written whenever an interrupt comes, in
 * the middle of a picture too, and never a picture's to take back. */
#define SC_IRQ_FIRST  ((0x8C24A4C0u - SC_RAM) >> 2)
#define SC_IRQ_LAST   ((0x8C24A910u - SC_RAM) >> 2)
/* The libraries' own memory, after the game's variables and before its
 * heap: the buffers the music is read from the disc into (16-bit
 * samples), its stream's and the file system's words, the display
 * library's and the pad's. A picture of the game is drawn from none of
 * it: never numbers to put between two steps. */
#define SC_LIBS_FIRST ((0x8C27D000u - SC_RAM) >> 2)
#define SC_LIBS_LAST  ((0x8C392000u - SC_RAM) >> 2)
/* Where the game keeps the address of its effects' pool: 56 KB of its
 * heap behind a head that begins with the word below and has the pool's
 * end at +0x10. Records the step alone writes and reads, numbers among
 * counts and addresses that are not in the same places two steps
 * running. Never numbers to put between two steps. */
#define SC_POOL      0x8C27D988u
#define SC_POOL_HEAD 0x6666656Fu
/* What the step sends straight to the tile accelerator (the windows of
 * the pause menu and of other menus, drawn as opaque polygons before
 * the picture's own) is in no list a picture without a step has. The
 * game sends them as it always does; they are taken from the
 * accelerator's input as it gives them and kept in memory that is the
 * game's and that it never uses (after its variables, before its
 * libraries'), and sent from there before every picture of the step
 * without one. The first 32 bytes: the count of steps of the step that
 * sent them and how many bytes; then the blocks. */
#define SC_FREE         0x8C277800u /* to 0x8C27D000 */
#define SC_DIRECT       0x8C277800u
#define SC_DIRECT_DATA  (SC_DIRECT + 0x20u)
#define SC_DIRECT_BYTES 0x3FE0u
/* More than that is kept in video memory (pdc_patch_ta_keep()), up to
 * this; the header's third and fourth words are its place and its sum */
#define SC_KEEP_BYTES   0x00200000u
/* The fade (0x8C02014C), called after the picture on a turn that
 * steps, draws too: what it sends to the lists and straight to the
 * accelerator is kept here and sent again where a turn that does not
 * step leaves it out. The first 64 bytes: the count of steps of the
 * step whose fade it is, whether it is being sent (all ones) or kept
 * (0), the four lists' ends before it, a word not used, then how many
 * bytes it sent straight and to each list; then the blocks, the
 * accelerator's first. */
#define SC_FADE         0x8C27B800u
#define SC_FADE_DATA    (SC_FADE + 0x40u)
#define SC_FADE_BYTES   0x0FC0u
/* (and the code that calls it, SC_FADE + 0x1000) */
/* What the picture being drawn shows, for the tests to read from the
 * game's memory (tools/patch/sc_disc.sh): the count of pictures, each
 * fighter's root as it is drawn (x and z), the view's place, the view's
 * turn (3 by 3), each fighter's hips and head (x y z), and each
 * fighter's shortest row of a bone's turn and six limbs' lengths, as
 * the picture has them and as the step does */
#define SC_SHOWN        0x8C27CF00u
#define SC_FREE_FIRST   ((SC_FREE - SC_RAM) >> 2)
#define SC_FREE_LAST    ((0x8C27D000u - SC_RAM) >> 2)
/* Volumes of a list that are moved for a picture between two steps, and
 * how far on the screen a volume may have moved over a step to be
 * taken for the same one */
#define SC_VOLUMES_MAX 16u
#define SC_VOLUME_STEP 64.0f

/* All of it static memory, 18.3 MB, touched only while this title runs
 * at 90 or 120. */
static u32 sc_shadow[SC_RAM_WORDS]; /* the words as the last step left them */
static u8  sc_life[SC_PAGES];       /* > 0: a page that changes */
static u8  sc_known[SC_PAGES];      /* sc_shadow holds the page as a step since the last state left it */
static u8  sc_drawn[SC_RAM_WORDS / 8]; /* words a picture writes itself, or that proved no number: never changed for one */
static u8  sc_mixed[SC_RAM_WORDS / 8]; /* words that have been changed for a picture */
static struct { u32 word; u32 value; } sc_blend[SC_BLEND_MAX];
static u32 sc_blends;       /* words standing changed for a picture */
/* what the last picture wrote of the game's own variables, where another
 * picture of its step follows: the word, and what it wrote */
static struct { u32 word; u32 value; } sc_undo[SC_UNDO_MAX];
static u32 sc_undos;
static u32 sc_seq;          /* SC_SEQ as this side last left it */
static u32 sc_scan;         /* the next page to look at */
static u8  sc_seen;         /* steps seen since a state was loaded, to SC_WARM */
static u8  sc_marked;       /* sc_drawn or sc_mixed has a bit set */
static u8  sc_over;         /* more words to change than SC_BLEND_MAX: none is */
static u8  sc_last;         /* the picture being drawn is the last of its step */
static u8  sc_warm;         /* SC_WARM steps had been seen before this one */
/* what the last two steps sent to each list kept in memory, [sc_sent_now]
 * the newer */
static u32 sc_sent[2][4][SC_SENT_MAX];
static u32 sc_sent_words[2][4];
static u8  sc_sent_now;
static u8  sc_sent_changed[4]; /* a list stands changed for a picture */
static u8  sc_shadow_ok;    /* sc_shadow holds the step before */
static u8  sc_own_ok;       /* sc_shadow holds all of the game's own variables */
static u8  sc_drawing;      /* between the two calls round a picture */
/* where the step's (or the fade's) blocks to the accelerator began in
 * its input, while they are being given (sc_take_begin()) */
static const u32 *sc_take_base;
static u32 sc_take_from;
static u8  sc_taking;
static u8  sc_fade_live; /* a fade began, and no state since */
static void sc_rig_kept_drop(void);

/* What the bounds above were put to, for the tests: the most words
 * changed for a picture, sent by a step to a list and reached by a list
 * (bytes); the steps one of them was passed at (the picture was then the
 * step's own, or the list's numbers the step's); the views that jumped;
 * words changed for a picture that later held what is no number (an
 * integer or a packed word; an address, where memory was given to
 * another use), with the last of them; steps seen, and steps drawn
 * between; the most words a picture wrote of the game's own variables,
 * and the pictures that wrote more than are taken back; the most bytes a
 * step sent straight to the accelerator, the steps that sent more than
 * there is room for, and the pictures without a step they were sent
 * again for; the same for what the fade sends, to the lists and
 * straight. */
enum
{
	SC_N_BLENDS, SC_N_SENT, SC_N_LIST, SC_N_BLENDS_OVER, SC_N_SENT_OVER,
	SC_N_LIST_OVER, SC_N_CUTS, SC_N_FALSE, SC_N_FALSE_ADDRESS, SC_N_STEPS,
	SC_N_BETWEEN, SC_N_FALSE_WORD, SC_N_FALSE_VALUE, SC_N_UNDO, SC_N_UNDO_OVER,
	SC_N_DIRECT, SC_N_DIRECT_OVER, SC_N_DIRECT_SENT, SC_N_FADE, SC_N_FADE_OVER,
	SC_N_FADE_SENT,
	SC_N_COUNT
};
extern u32 pdc_patch_sc_counts[SC_N_COUNT];
u32 pdc_patch_sc_counts[SC_N_COUNT];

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

/* A packed colour: the word after the four of a sprite's parameter for
 * the tile accelerator (its control word has 0xA0 at the top), as the
 * game keeps one with each of its sparks, or the one after that. Its
 * top byte can make it look a number while it fades. */
static int sc_colour(const u32 *ram, u32 i)
{
	return (ram[i - 4] >> 24) == 0xA0 || (ram[i - 5] >> 24) == 0xA0;
}

/* Nothing kept is of the state in memory: a state was loaded */
static void sc_forget(void)
{
	memset(sc_life, 0, sizeof(sc_life));
	memset(sc_known, 0, sizeof(sc_known));
	sc_scan = 0;
	if (sc_marked)
	{
		memset(sc_drawn, 0, sizeof(sc_drawn));
		memset(sc_mixed, 0, sizeof(sc_mixed));
		sc_marked = 0;
	}
	sc_blends    = 0;
	sc_undos     = 0;
	sc_shadow_ok = 0;
	sc_seen      = 0;
	sc_warm      = 0;
	sc_over      = 0;
	memset(sc_sent_words, 0, sizeof(sc_sent_words));
	memset(sc_sent_changed, 0, sizeof(sc_sent_changed));
	sc_own_ok    = 0;
	sc_drawing   = 0;
	sc_rig_kept_drop();
}

/* (a reset, or a load this side was not told of: the steps' count is
 * not what it left) */
static void sc_sync(void)
{
	if (sc_get(SC_SEQ) != sc_seq)
	{
		sc_seq = sc_get(SC_SEQ);
		sc_forget();
	}
}

static void sc_loaded(unsigned fps)
{
	(void)fps;
	sc_forget();
	sc_taking    = 0;
	sc_fade_live = 0;
	sc_seq = sc_get(SC_SEQ);
}

/* The words of a fighter's newest pose, where its bones are put between
 * two steps whole (sc_rig_put()) and not word by word: [lo, hi) of each
 * fighter, empty for none */
static u32 sc_rig_lo[2], sc_rig_hi[2];

static int sc_rig_skip(u32 i)
{
	return (i >= sc_rig_lo[0] && i < sc_rig_hi[0])
		|| (i >= sc_rig_lo[1] && i < sc_rig_hi[1]);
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
		if (!sc_number(now))
		{
			/* one that was changed for a picture is no number after
			 * all: never again */
			if ((sc_mixed[i >> 3] & (1 << (i & 7)))
					&& !(sc_drawn[i >> 3] & (1 << (i & 7))))
			{
				const u32 e = (now >> 23) & 0xFF;
				/* (an address of main memory: the word is another's now) */
				const int address = (now & 0x1F000000u) == 0x0C000000u
					&& ((now >> 29) == 4 || (now >> 29) == 5 || (now >> 29) == 0);

				/* (a number that has grown too small is one still, and
				 * so is what stands for none) */
				if ((e >= 1 && e < 0x67 && !address) || e >= 0xFE)
					continue;
				sc_drawn[i >> 3] |= (u8)(1 << (i & 7));
				pdc_patch_sc_counts[address ? SC_N_FALSE_ADDRESS : SC_N_FALSE]++;
				pdc_patch_sc_counts[SC_N_FALSE_WORD]  = SC_RAM + i * 4;
				pdc_patch_sc_counts[SC_N_FALSE_VALUE] = now;
			}
			continue;
		}
		if (blend && !sc_over
				&& !(sc_drawn[i >> 3] & (1 << (i & 7)))
				&& sc_number(was) && !sc_colour(ram, i) && !sc_rig_skip(i))
		{
			const float a = sc_float(was);
			const float b = sc_float(now);

			if (sc_abs(b - a) <= most)
			{
				const float f = a + (b - a) * t;
				u32 w;

				memcpy(&w, &f, sizeof(w));
				if (w == now)
					continue;
				if (sc_blends == SC_BLEND_MAX)
				{
					sc_over = 1;
					continue;
				}
				ram[i] = w;
				sc_blend[sc_blends].word  = i;
				sc_blend[sc_blends].value = w;
				sc_blends++;
				if (!(sc_mixed[i >> 3] & (1 << (i & 7))))
				{
					sc_mixed[i >> 3] |= (u8)(1 << (i & 7));
					sc_marked = 1;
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

/* The view as the words at from hold it (sc_shadow: as the last step
 * left it), as 16 numbers: 0 where they are not numbers */
static int sc_view_copy(float *to, const u32 *from)
{
	const u32 *v = from + ((SC_CAMERA - SC_RAM) >> 2);
	u32 i;

	for (i = 0; i < 16; i++)
	{
		if (!sc_number(v[i]))
			return 0;
		to[i] = sc_float(v[i]);
	}
	return 1;
}

/* The lists' buffers in memory, which are not state: pages [*lo, *hi).
 * 0 if a list reaches further than one is taken to: nothing can then be
 * told from a list. */
static int sc_list_pages(u32 *lo, u32 *hi)
{
	const u32 desc = sc_desc();
	int ok = 1;
	u32 i;

	*lo = SC_PAGES;
	*hi = 0;
	if (!desc)
		return 1;
	for (i = 0; i < 4; i++)
	{
		const u32 base = sc_get(desc - 0x24 + i * 4) & 0x00FFFFFFu;
		const u32 end  = sc_get(desc + 4 + i * 4) & 0x00FFFFFFu;

		if (!base)
			continue;
		if (end > base)
		{
			if (end - base > pdc_patch_sc_counts[SC_N_LIST])
				pdc_patch_sc_counts[SC_N_LIST] = end - base;
			if (end - base > SC_LIST_BYTES)
				ok = 0;
		}
		if ((base >> 12) < *lo)
			*lo = base >> 12;
		if ((base >> 12) + (SC_LIST_BYTES >> 12) > *hi)
			*hi = (base >> 12) + (SC_LIST_BYTES >> 12);
	}
	if (!ok)
		pdc_patch_sc_counts[SC_N_LIST_OVER]++;
	return ok;
}

/* Each fighter's skeleton is kept twice, its two copies 0x1A80 bytes
 * apart: a step writes its pose into one (the word at SC_POSE_NEW names
 * it) and leaves the other with the pose of the step before (SC_POSE_NEW
 * + 8), and the next step the other way round. What the new copy held
 * before the step is the pose of two steps ago: put between two steps
 * from that, a picture between them would show the step before. It is
 * put between the two from the other copy, the step before's. And what
 * is drawn from the other copy (a fighter's weapon is) is put between
 * the pose of two steps ago and it, which is what the new copy held. */
#define SC_POSE_NEW   0x8C250704u
#define SC_POSE_NEXT  0x86DCu  /* to the second fighter's */
#define SC_POSE_BYTES 0x1A80u

static u32 sc_pose_old[2][SC_POSE_BYTES / 4];
static u32 sc_pose_other[2]; /* the other copy, 0 for none this step */

static void sc_pose_from(const u32 *ram)
{
	u32 f;

	sc_pose_other[0] = sc_pose_other[1] = 0;
	for (f = 0; f < 2; f++)
	{
		const u32 at   = ((SC_POSE_NEW + f * SC_POSE_NEXT) - SC_RAM) >> 2;
		const u32 now  = ram[at];
		const u32 then = ram[at + 2];

		/* (two copies of the game's variables, side by side, that have
		 * changed places since the last step) */
		if ((now != then + SC_POSE_BYTES && then != now + SC_POSE_BYTES)
				|| (now & 3) || now < 0x8C24A000u || then < 0x8C24A000u
				|| now + SC_POSE_BYTES > 0x8C27D000u || then + SC_POSE_BYTES > 0x8C27D000u
				|| sc_shadow[at] != then || sc_shadow[at + 2] != now)
			continue;
		memcpy(sc_pose_old[f], sc_shadow + ((now - SC_RAM) >> 2), SC_POSE_BYTES);
		memcpy(sc_shadow + ((now - SC_RAM) >> 2), ram + ((then - SC_RAM) >> 2), SC_POSE_BYTES);
		sc_pose_other[f] = then;
	}
}

/* ---- the fighters' bones between two steps ----
 *
 * Each copy of a pose is 106 matrices of 4 by 4, one a bone: three rows
 * of its turn (and scale), a row of its place, the fourth column 0 0 0
 * 1 (a point is a row times it). Put between two steps word by word, a
 * bone that turns by a large angle over the step shrinks (its rows grow
 * shorter, to nothing at 180 degrees half way) and a limb's joints come
 * closer together than either step has them. So a copy is put between
 * two steps as bones: each bone is taken from a bone before it that it
 * keeps still against (its place in that bone's frame the same at both
 * steps: the bone it hangs from), and its turn and place against that
 * bone are put between the two steps' and set on that bone as it is
 * drawn; a bone with none such is put between the two in the world. A
 * turn goes between the two the short way round (a quaternion), with
 * its scale and shear (the rest of a triangular matrix) in a line. Which
 * bone another hangs from is found from the two steps' poses alone.
 * Where a copy is not such matrices, words of it are no numbers, or
 * what is put between two steps is no number, it is put between the two
 * word by word as before.
 *
 * All that depends on the two steps alone is made once, when a step
 * takes its new pose (sc_rig_take(): a pair); a picture then only puts
 * the pair's turns the part of its way (four bones at once where the
 * host has SSE2 or NEON) and sets each bone on the one it hangs from,
 * in order. The other copy of a step is the pair the step before made
 * for its newest, kept while its words are the same. */
#define SC_BONES (SC_POSE_BYTES / 64u)
#define SC_LANES 108u /* SC_BONES, to a multiple of 4 */

#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#define SC_RIG_SSE2 1
#elif defined(__aarch64__) || defined(_M_ARM64)
#define SC_RIG_NEON 1
#endif

#if defined(SC_RIG_SSE2)
#define SC_V        __m128
#define SC_VLOAD(p) _mm_loadu_ps(p)
#define SC_VSTORE(p, v) _mm_storeu_ps(p, v)
#define SC_VSET(f)  _mm_set1_ps(f)
#define SC_VADD(a, b) _mm_add_ps(a, b)
#define SC_VSUB(a, b) _mm_sub_ps(a, b)
#define SC_VMUL(a, b) _mm_mul_ps(a, b)
#define SC_VDIV(a, b) _mm_div_ps(a, b)
#define SC_VSQRT(a) _mm_sqrt_ps(a)
#elif defined(SC_RIG_NEON)
#define SC_V        float32x4_t
#define SC_VLOAD(p) vld1q_f32(p)
#define SC_VSTORE(p, v) vst1q_f32(p, v)
#define SC_VSET(f)  vdupq_n_f32(f)
#define SC_VADD(a, b) vaddq_f32(a, b)
#define SC_VSUB(a, b) vsubq_f32(a, b)
#define SC_VMUL(a, b) vmulq_f32(a, b)
#define SC_VDIV(a, b) vdivq_f32(a, b)
#define SC_VSQRT(a) vsqrtq_f32(a)
#endif

/* how a bone is drawn: as the newer step has it, to the bit; in the
 * world; or set on the bone it hangs from */
enum { SC_RIG_NEWER, SC_RIG_WORLD, SC_RIG_CHILD };
/* and its turn: put between the two (a quaternion), the newer's, each
 * number in a line (flat or mirrored), or none (a place alone) */
enum { SC_TURN_BLEND, SC_TURN_NEWER, SC_TURN_LINE, SC_TURN_NONE };

typedef struct
{
	u32   a[SC_POSE_BYTES / 4], b[SC_POSE_BYTES / 4]; /* the two steps' words */
	u8    how[SC_BONES], turn[SC_BONES], hang[SC_BONES], lane[SC_BONES];
	u8    same[SC_BONES]; /* drawn as the newer step has it, to the bit */
	float ta[SC_BONES][3], tb[SC_BONES][3];   /* places, against what it hangs from */
	float ra[SC_BONES][9], rb[SC_BONES][9];   /* turns, the same */
	float wr[SC_BONES][9], wt[SC_BONES][3];   /* the newer step's, in the world */
	/* the turns put between the two, a lane each: the quaternions (w x y
	 * z, the newer's on the short way round), the triangles of scale and
	 * shear, and the part's correction (sc_turn_part()) */
	float qa[4][SC_LANES], qb[4][SC_LANES], la[6][SC_LANES], lb[6][SC_LANES];
	float ka[SC_LANES], kb[SC_LANES];
	u32   lanes;
	u8    ok;
} sc_pair_t;

/* each fighter's two pairs: the newest copy's and the other's */
static sc_pair_t sc_pairs[2][2];
static u8 sc_pair_new[2]; /* which of a fighter's two is the newest copy's */

/* (a state loaded: none kept) */
static void sc_rig_kept_drop(void)
{
	sc_pairs[0][0].ok = sc_pairs[0][1].ok = sc_pairs[1][0].ok = sc_pairs[1][1].ok = 0;
}
/* made once a step, for the newest pair: what its bones are */
typedef struct
{
	float r[9]; /* the rows of its turn */
	float t[3]; /* its place */
} sc_xf_t;
static sc_xf_t sc_rig_a[SC_BONES], sc_rig_b[SC_BONES];
static float   sc_rig_ia[SC_BONES][9], sc_rig_ib[SC_BONES][9];
static u8      sc_rig_kind[SC_BONES];
/* the bones others may hang from, in order, a lane each: their places
 * (x y z at the older step, then the newer) and their turns undone
 * (the older's, then the newer's) */
static float   sc_cand[24][SC_LANES];
static u8      sc_cand_bone[SC_LANES];
enum { SC_KIND_NONE, SC_KIND_FLAT, SC_KIND_BONE, SC_KIND_FRAME };
/* a picture's: the turns of the lanes, each bone as drawn, and whether it
 * is the newer step's to the bit */
static float   sc_lane_r[9][SC_LANES];
static sc_xf_t sc_rig_o[SC_BONES];
/* the copies as a picture between two steps shows them: [fighter][0 the
 * newest, 1 the other], where sc_rig_ok says so */
static u32 sc_rig_out[2][2][SC_POSE_BYTES / 4];
static u8  sc_rig_ok[2][2];
/* (the tests: 1 puts the turns between the two one at a time, as a host
 * without SSE2 or NEON does) */
extern int pdc_patch_sc_rig_scalar;
int pdc_patch_sc_rig_scalar;

static float sc_sqrt(float f)
{
	/* (the double's root rounded to a float is the float's root, on every
	 * host) */
	return (float)sqrt((double)f);
}

/* o = a b, of 3 by 3 */
static void sc_mul3(const float *a, const float *b, float *o)
{
	u32 i, k;

	for (i = 0; i < 3; i++)
		for (k = 0; k < 3; k++)
			o[i * 3 + k] = a[i * 3] * b[k] + a[i * 3 + 1] * b[3 + k] + a[i * 3 + 2] * b[6 + k];
}

/* o = v m: a row by 3 by 3 */
static void sc_row3(const float *v, const float *m, float *o)
{
	u32 k;

	for (k = 0; k < 3; k++)
		o[k] = v[0] * m[k] + v[1] * m[3 + k] + v[2] * m[6 + k];
}

/* The inverse of m; its determinant, 0 where there is none */
static float sc_inv3(const float *m, float *o)
{
	const float c0 = m[4] * m[8] - m[5] * m[7];
	const float c1 = m[5] * m[6] - m[3] * m[8];
	const float c2 = m[3] * m[7] - m[4] * m[6];
	const float det = m[0] * c0 + m[1] * c1 + m[2] * c2;
	float r;

	if (!(det > 1e-6f))
		return 0;
	r = 1.0f / det;
	o[0] = c0 * r;
	o[1] = (m[2] * m[7] - m[1] * m[8]) * r;
	o[2] = (m[1] * m[5] - m[2] * m[4]) * r;
	o[3] = c1 * r;
	o[4] = (m[0] * m[8] - m[2] * m[6]) * r;
	o[5] = (m[2] * m[3] - m[0] * m[5]) * r;
	o[6] = c2 * r;
	o[7] = (m[1] * m[6] - m[0] * m[7]) * r;
	o[8] = (m[0] * m[4] - m[1] * m[3]) * r;
	return det;
}

/* m = l q: q's rows a turn (orthonormal, no mirror), l lower triangular
 * with a positive diagonal (l[0] l[1] l[2] l[3] l[4] l[5]: 00 10 11 20
 * 21 22). 0 where m is flat or a mirror. */
static int sc_lq(const float *m, float *l, float *q)
{
	float v[3], n, d0, d1;
	u32 k;

	n = sc_sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
	if (!(n > 1e-6f))
		return 0;
	l[0] = n;
	for (k = 0; k < 3; k++)
		q[k] = m[k] / n;
	d0 = m[3] * q[0] + m[4] * q[1] + m[5] * q[2];
	for (k = 0; k < 3; k++)
		v[k] = m[3 + k] - d0 * q[k];
	n = sc_sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	if (!(n > 1e-6f))
		return 0;
	l[1] = d0;
	l[2] = n;
	for (k = 0; k < 3; k++)
		q[3 + k] = v[k] / n;
	d0 = m[6] * q[0] + m[7] * q[1] + m[8] * q[2];
	d1 = m[6] * q[3] + m[7] * q[4] + m[8] * q[5];
	for (k = 0; k < 3; k++)
		v[k] = m[6 + k] - d0 * q[k] - d1 * q[3 + k];
	n = sc_sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	if (!(n > 1e-6f))
		return 0;
	l[3] = d0;
	l[4] = d1;
	l[5] = n;
	for (k = 0; k < 3; k++)
		q[6 + k] = v[k] / n;
	/* (a mirror) */
	if (q[6] * (q[1] * q[5] - q[2] * q[4]) + q[7] * (q[2] * q[3] - q[0] * q[5])
			+ q[8] * (q[0] * q[4] - q[1] * q[3]) <= 0)
		return 0;
	return 1;
}

/* The quaternion (w x y z) of a turn's rows */
static void sc_quat(const float *q, float *o)
{
	const float tr = q[0] + q[4] + q[8];
	float s;

	if (tr > 0)
	{
		s = sc_sqrt(tr + 1.0f) * 2.0f;
		o[0] = 0.25f * s;
		o[1] = (q[5] - q[7]) / s;
		o[2] = (q[6] - q[2]) / s;
		o[3] = (q[1] - q[3]) / s;
	}
	else if (q[0] > q[4] && q[0] > q[8])
	{
		s = sc_sqrt(1.0f + q[0] - q[4] - q[8]) * 2.0f;
		o[0] = (q[5] - q[7]) / s;
		o[1] = 0.25f * s;
		o[2] = (q[3] + q[1]) / s;
		o[3] = (q[6] + q[2]) / s;
	}
	else if (q[4] > q[8])
	{
		s = sc_sqrt(1.0f + q[4] - q[0] - q[8]) * 2.0f;
		o[0] = (q[6] - q[2]) / s;
		o[1] = (q[3] + q[1]) / s;
		o[2] = 0.25f * s;
		o[3] = (q[7] + q[5]) / s;
	}
	else
	{
		s = sc_sqrt(1.0f + q[8] - q[0] - q[4]) * 2.0f;
		o[0] = (q[1] - q[3]) / s;
		o[1] = (q[6] + q[2]) / s;
		o[2] = (q[7] + q[5]) / s;
		o[3] = 0.25f * s;
	}
}

/* A turn of a pair, from ra to rb (made once a step): which way it goes
 * between the two, and for one put between them (a lane), its
 * quaternions on the short way round and its triangles. The same turn
 * but for the last bits of the numbers it was found from is the newer
 * one; more than 150 degrees apart is a jump, not a turn: the newer;
 * flat or mirrored, each number in a line as before. */
static int sc_turn_take(sc_pair_t *pr, const float *ra, const float *rb)
{
	float la[6], lb[6], qa[9], qb[9], ua[4], ub[4], d;
	u32 i, n;

	for (i = 0; i < 9; i++)
		if (sc_abs(rb[i] - ra[i]) > 2e-6f)
			break;
	if (i == 9)
		return SC_TURN_NEWER;
	if (!sc_lq(ra, la, qa) || !sc_lq(rb, lb, qb))
		return SC_TURN_LINE;
	sc_quat(qa, ua);
	sc_quat(qb, ub);
	d = ua[0] * ub[0] + ua[1] * ub[1] + ua[2] * ub[2] + ua[3] * ub[3];
	if (d < 0)
	{
		d = -d;
		for (i = 0; i < 4; i++)
			ub[i] = -ub[i];
	}
	if (d < 0.2588f)
		return SC_TURN_NEWER;
	n = pr->lanes;
	for (i = 0; i < 4; i++)
	{
		pr->qa[i][n] = ua[i];
		pr->qb[i][n] = ub[i];
	}
	for (i = 0; i < 6; i++)
	{
		pr->la[i][n] = la[i];
		pr->lb[i][n] = lb[i];
	}
	/* (a normalized line between the quaternions, its part corrected to
	 * the arc's: within a thousandth of a radian of a spherical one, with
	 * no sine or arc cosine, so every host has the same) */
	pr->ka[n] = 1.0904f + d * (-3.2452f + d * (3.55645f - d * 1.43519f));
	pr->kb[n] = 0.848013f + d * (-1.06021f + d * 0.215638f);
	return SC_TURN_BLEND;
}

/* A bone's number: any to 2^24 (a turn's rows hold some grown very small) */
static int sc_rig_number(u32 w)
{
	return ((w >> 23) & 0xFF) <= 0x97;
}

static u32 sc_rig_u32(float f)
{
	u32 w;

	memcpy(&w, &f, sizeof(w));
	return w;
}

static float sc_len3(const float *v)
{
	return sc_sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

/* How far bone x's place moved in the frames of the candidates from lane
 * i on (four of them), as squares, into v: x's place at both steps in each
 * one's frame, the newer's less the older's */
static void sc_cand_one(const sc_xf_t *xa, const sc_xf_t *xb, u32 i, float *v)
{
	u32 n;

	for (n = 0; n < 4; n++, i++)
	{
		const float ax = xa->t[0] - sc_cand[0][i], ay = xa->t[1] - sc_cand[1][i], az = xa->t[2] - sc_cand[2][i];
		const float bx = xb->t[0] - sc_cand[3][i], by = xb->t[1] - sc_cand[4][i], bz = xb->t[2] - sc_cand[5][i];
		const float dx = (bx * sc_cand[15][i] + by * sc_cand[18][i] + bz * sc_cand[21][i])
			- (ax * sc_cand[6][i] + ay * sc_cand[9][i] + az * sc_cand[12][i]);
		const float dy = (bx * sc_cand[16][i] + by * sc_cand[19][i] + bz * sc_cand[22][i])
			- (ax * sc_cand[7][i] + ay * sc_cand[10][i] + az * sc_cand[13][i]);
		const float dz = (bx * sc_cand[17][i] + by * sc_cand[20][i] + bz * sc_cand[23][i])
			- (ax * sc_cand[8][i] + ay * sc_cand[11][i] + az * sc_cand[14][i]);

		v[n] = dx * dx + dy * dy + dz * dz;
	}
}

#ifdef SC_V
static void sc_cand_four(const sc_xf_t *xa, const sc_xf_t *xb, u32 i, float *v)
{
	const SC_V ax = SC_VSUB(SC_VSET(xa->t[0]), SC_VLOAD(&sc_cand[0][i]));
	const SC_V ay = SC_VSUB(SC_VSET(xa->t[1]), SC_VLOAD(&sc_cand[1][i]));
	const SC_V az = SC_VSUB(SC_VSET(xa->t[2]), SC_VLOAD(&sc_cand[2][i]));
	const SC_V bx = SC_VSUB(SC_VSET(xb->t[0]), SC_VLOAD(&sc_cand[3][i]));
	const SC_V by = SC_VSUB(SC_VSET(xb->t[1]), SC_VLOAD(&sc_cand[4][i]));
	const SC_V bz = SC_VSUB(SC_VSET(xb->t[2]), SC_VLOAD(&sc_cand[5][i]));
	SC_V d[3];
	u32 k;

	for (k = 0; k < 3; k++)
		d[k] = SC_VSUB(
				SC_VADD(SC_VADD(SC_VMUL(bx, SC_VLOAD(&sc_cand[15 + k][i])), SC_VMUL(by, SC_VLOAD(&sc_cand[18 + k][i]))),
					SC_VMUL(bz, SC_VLOAD(&sc_cand[21 + k][i]))),
				SC_VADD(SC_VADD(SC_VMUL(ax, SC_VLOAD(&sc_cand[6 + k][i])), SC_VMUL(ay, SC_VLOAD(&sc_cand[9 + k][i]))),
					SC_VMUL(az, SC_VLOAD(&sc_cand[12 + k][i]))));
	SC_VSTORE(v, SC_VADD(SC_VADD(SC_VMUL(d[0], d[0]), SC_VMUL(d[1], d[1])), SC_VMUL(d[2], d[2])));
}
#endif

/* Of a bone's words at both steps: any, the bits of their sizes; and
 * whether all are numbers to 2^24 (a size of 2^24 or more, its bits less
 * than 2^31, carries into bad's top bit) */
static void sc_rig_bits(const u32 *wa, const u32 *wb, u32 *any, u32 *bad)
{
	u32 i, x = 0, e = 0;

#if defined(SC_RIG_SSE2)
	if (!pdc_patch_sc_rig_scalar)
	{
		const __m128i mask = _mm_set1_epi32(0x7FFFFFFF), add = _mm_set1_epi32(0x34000000);
		__m128i vx = _mm_setzero_si128(), ve = _mm_setzero_si128();
		u32 v[8];

		for (i = 0; i < 16; i += 4)
		{
			const __m128i a = _mm_and_si128(_mm_loadu_si128((const __m128i *)(wa + i)), mask);
			const __m128i b = _mm_and_si128(_mm_loadu_si128((const __m128i *)(wb + i)), mask);

			vx = _mm_or_si128(vx, _mm_or_si128(a, b));
			ve = _mm_or_si128(ve, _mm_or_si128(_mm_add_epi32(a, add), _mm_add_epi32(b, add)));
		}
		_mm_storeu_si128((__m128i *)v, vx);
		_mm_storeu_si128((__m128i *)(v + 4), ve);
		*any = v[0] | v[1] | v[2] | v[3];
		*bad = v[4] | v[5] | v[6] | v[7];
		return;
	}
#elif defined(SC_RIG_NEON)
	if (!pdc_patch_sc_rig_scalar)
	{
		const uint32x4_t mask = vdupq_n_u32(0x7FFFFFFFu), add = vdupq_n_u32(0x34000000u);
		uint32x4_t vx = vdupq_n_u32(0), ve = vdupq_n_u32(0);

		for (i = 0; i < 16; i += 4)
		{
			const uint32x4_t a = vandq_u32(vld1q_u32(wa + i), mask);
			const uint32x4_t b = vandq_u32(vld1q_u32(wb + i), mask);

			vx = vorrq_u32(vx, vorrq_u32(a, b));
			ve = vorrq_u32(ve, vorrq_u32(vaddq_u32(a, add), vaddq_u32(b, add)));
		}
		*any = vmaxvq_u32(vx);
		*bad = vmaxvq_u32(vandq_u32(ve, vdupq_n_u32(0x80000000u)));
		return;
	}
#endif
	for (i = 0; i < 16; i++)
	{
		const u32 a = wa[i] & 0x7FFFFFFFu, b = wb[i] & 0x7FFFFFFFu;

		x |= a | b;
		e |= (a + 0x34000000u) | (b + 0x34000000u);
	}
	*any = x;
	*bad = e;
}

/* The largest size of a bone's numbers at both steps (numbers to 2^24
 * all: sc_rig_take() has looked) */
static float sc_most(const u32 *wa, const u32 *wb)
{
	float most = 0;
	u32 i;

#if defined(SC_RIG_SSE2)
	if (!pdc_patch_sc_rig_scalar)
	{
		const __m128 sign = _mm_set1_ps(-0.0f);
		__m128 m = _mm_setzero_ps();
		float v[4];

		for (i = 0; i < 16; i += 4)
			m = _mm_max_ps(m, _mm_max_ps(_mm_andnot_ps(sign, _mm_loadu_ps((const float *)(wa + i))),
						_mm_andnot_ps(sign, _mm_loadu_ps((const float *)(wb + i)))));
		_mm_storeu_ps(v, m);
		for (i = 0; i < 4; i++)
			most = v[i] > most ? v[i] : most;
		return most;
	}
#elif defined(SC_RIG_NEON)
	if (!pdc_patch_sc_rig_scalar)
	{
		float32x4_t m = vdupq_n_f32(0);

		for (i = 0; i < 16; i += 4)
			m = vmaxq_f32(m, vmaxq_f32(vabsq_f32(vld1q_f32((const float *)(wa + i))),
						vabsq_f32(vld1q_f32((const float *)(wb + i)))));
		return vmaxvq_f32(m);
	}
#endif
	for (i = 0; i < 16; i++)
	{
		const float fa = sc_abs(sc_float(wa[i])), fb = sc_abs(sc_float(wb[i]));

		most = fa > most ? fa : most;
		most = fb > most ? fb : most;
	}
	return most;
}

/* A pair, from a (the older step's copy) and b: 0 where the copy is not
 * to be put between the two so */
static int sc_rig_take(sc_pair_t *pr, const u32 *a, const u32 *b)
{
	u32 j, i, nframes = 0;

	pr->ok    = 0;
	pr->lanes = 0;
	memcpy(pr->a, a, SC_POSE_BYTES);
	memcpy(pr->b, b, SC_POSE_BYTES);
	for (j = 0; j < SC_BONES; j++)
	{
		const u32 *wa = a + j * 16, *wb = b + j * 16;
		u32 any = 0, e = 0;
		int za = 1, zb = 1;

		sc_rig_bits(wa, wb, &any, &e);
		if (e & 0x80000000u)
			return 0;
		/* (a bone the fighter has not: nothing at both steps) */
		if (!any)
		{
			sc_rig_kind[j] = SC_KIND_NONE;
			continue;
		}
		if (wa[3] || wa[7] || wa[11] || wb[3] || wb[7] || wb[11])
			return 0;
		for (i = 0; i < 9; i++)
		{
			const u32 k = (i / 3) * 4 + i % 3;

			sc_rig_a[j].r[i] = sc_float(wa[k]);
			sc_rig_b[j].r[i] = sc_float(wb[k]);
			if (wa[k] << 1)
				za = 0;
			if (wb[k] << 1)
				zb = 0;
		}
		for (i = 0; i < 3; i++)
		{
			sc_rig_a[j].t[i] = sc_float(wa[12 + i]);
			sc_rig_b[j].t[i] = sc_float(wb[12 + i]);
		}
		/* (a place alone keeps its fourth word, 0 or 1; a bone's is 1) */
		if (za && zb)
			sc_rig_kind[j] = wa[15] == wb[15] ? SC_KIND_FLAT : SC_KIND_NONE;
		else if (wa[15] != 0x3F800000u || wb[15] != 0x3F800000u)
			return 0;
		else if (za || zb)
			sc_rig_kind[j] = SC_KIND_NONE;
		else if (sc_inv3(sc_rig_a[j].r, sc_rig_ia[j]) != 0
				&& sc_inv3(sc_rig_b[j].r, sc_rig_ib[j]) != 0)
			sc_rig_kind[j] = SC_KIND_FRAME;
		else
			sc_rig_kind[j] = SC_KIND_BONE;
	}
	for (j = 0; j < SC_BONES; j++)
	{
		const u32 *wa = a + j * 16, *wb = b + j * 16;
		const sc_xf_t *xa = &sc_rig_a[j], *xb = &sc_rig_b[j];
		float most = 0, move[3], moved;
		int p = -1;

		memcpy(pr->wr[j], xb->r, sizeof(xb->r));
		memcpy(pr->wt[j], xb->t, sizeof(xb->t));
		pr->how[j] = SC_RIG_NEWER;
		if (sc_rig_kind[j] == SC_KIND_NONE)
			continue;
		/* how far a step may move a bone for it to be put between the
		 * two: as far as a word of it may move word by word */
		most = sc_most(wa, wb) * 0.125f;
		if (most < 0.75f)
			most = 0.75f;
		for (i = 0; i < 3; i++)
			move[i] = xb->t[i] - xa->t[i];
		moved = sc_len3(move);
		if (sc_rig_kind[j] != SC_KIND_FLAT)
		{
			/* the bone before it that it keeps stillest against (its place
			 * in that bone's frame the most nearly the same at both
			 * steps), the nearest of those as still: a bone's own come
			 * after it */
			float best = 0, reach, v[4];
			u32 n = nframes, m;

			/* (four candidates' distances at once, from the last four
			 * down, each looked at in turn) */
			while (n > 0)
			{
				const u32 base = (n - 1) & ~3u;

#ifdef SC_V
				if (!pdc_patch_sc_rig_scalar)
					sc_cand_four(xa, xb, base, v);
				else
#endif
					sc_cand_one(xa, xb, base, v);
				for (m = n - base; m-- > 0; )
				{
					const float v2 = v[m];

					/* (by the squares: v < best - 1e-4, v <= 1e-4) */
					if (p < 0 || (best > 1e-4f && v2 < (best - 1e-4f) * (best - 1e-4f)))
					{
						p    = (int)sc_cand_bone[base + m];
						best = sc_sqrt(v2);
					}
					if (v2 <= 1e-8f)
						break;
				}
				if (m != (u32)-1)
					break;
				n = base;
			}
			if (p >= 0)
			{
				float la[3], lb[3], da[3], db[3], na, nb;

				for (i = 0; i < 3; i++)
				{
					da[i] = xa->t[i] - sc_rig_a[p].t[i];
					db[i] = xb->t[i] - sc_rig_b[p].t[i];
				}
				sc_row3(da, sc_rig_ia[p], la);
				sc_row3(db, sc_rig_ib[p], lb);
				na    = sc_len3(la);
				nb    = sc_len3(lb);
				reach = na > nb ? na : nb;
				/* (none still enough: in the world) */
				if (!(best <= most && (best <= 0.02f || (best <= 0.5f * reach && best <= moved + 0.02f))))
					p = -1;
			}
			if (sc_rig_kind[j] == SC_KIND_FRAME)
			{
				for (i = 0; i < 3; i++)
				{
					sc_cand[i][nframes]     = xa->t[i];
					sc_cand[3 + i][nframes] = xb->t[i];
				}
				for (i = 0; i < 9; i++)
				{
					sc_cand[6 + i][nframes]  = sc_rig_ia[j][i];
					sc_cand[15 + i][nframes] = sc_rig_ib[j][i];
				}
				sc_cand_bone[nframes++] = (u8)j;
			}
		}
		if (p >= 0)
		{
			float da[3], db[3];

			pr->how[j]  = SC_RIG_CHILD;
			pr->hang[j] = (u8)p;
			sc_mul3(xa->r, sc_rig_ia[p], pr->ra[j]);
			sc_mul3(xb->r, sc_rig_ib[p], pr->rb[j]);
			for (i = 0; i < 3; i++)
			{
				da[i] = xa->t[i] - sc_rig_a[p].t[i];
				db[i] = xb->t[i] - sc_rig_b[p].t[i];
			}
			sc_row3(da, sc_rig_ia[p], pr->ta[j]);
			sc_row3(db, sc_rig_ib[p], pr->tb[j]);
		}
		else
		{
			/* (a jump, as word by word: the newer) */
			if (sc_abs(move[0]) > most || sc_abs(move[1]) > most || sc_abs(move[2]) > most)
				continue;
			pr->how[j] = SC_RIG_WORLD;
			memcpy(pr->ra[j], xa->r, sizeof(xa->r));
			memcpy(pr->rb[j], xb->r, sizeof(xb->r));
			memcpy(pr->ta[j], xa->t, sizeof(xa->t));
			memcpy(pr->tb[j], xb->t, sizeof(xb->t));
		}
		if (sc_rig_kind[j] == SC_KIND_FLAT)
			pr->turn[j] = SC_TURN_NONE;
		else
		{
			pr->lane[j] = (u8)pr->lanes;
			pr->turn[j] = (u8)sc_turn_take(pr, pr->ra[j], pr->rb[j]);
			if (pr->turn[j] == SC_TURN_BLEND)
				pr->lanes++;
		}
	}
	/* (a bone the same at both steps, in the world or hung from one drawn
	 * as the newer step has it, is drawn so too) */
	for (j = 0; j < SC_BONES; j++)
		pr->same[j] = (u8)(pr->how[j] == SC_RIG_NEWER
				|| (!memcmp(a + j * 16, b + j * 16, 64)
					&& (pr->how[j] == SC_RIG_WORLD || pr->same[pr->hang[j]])));
	/* (the lanes past the last: turns of nothing, harmless) */
	for (i = pr->lanes; i < SC_LANES; i++)
	{
		for (j = 0; j < 4; j++)
			pr->qa[j][i] = pr->qb[j][i] = j ? 0.0f : 1.0f;
		for (j = 0; j < 6; j++)
			pr->la[j][i] = pr->lb[j][i] = 0;
		pr->ka[i] = pr->kb[i] = 0;
	}
	pr->ok = 1;
	return 1;
}

/* The lanes' turns the part t of the way, from i to n (four at once on
 * SSE2 and NEON, the same operations in the same order as one at a
 * time, so every path has the same numbers): the corrected part, the
 * quaternion between the two and made whole, its rows, times the
 * triangle between the two */
static void sc_lanes_one(const sc_pair_t *pr, float t, u32 i, u32 n)
{
	const float h = t - 0.5f, g = t * h * (t - 1.0f), hh = h * h;

	for (; i < n; i++)
	{
		const float tt = t + g * (pr->ka[i] * hh + pr->kb[i]);
		const float w0 = pr->qa[0][i] + (pr->qb[0][i] - pr->qa[0][i]) * tt;
		const float x0 = pr->qa[1][i] + (pr->qb[1][i] - pr->qa[1][i]) * tt;
		const float y0 = pr->qa[2][i] + (pr->qb[2][i] - pr->qa[2][i]) * tt;
		const float z0 = pr->qa[3][i] + (pr->qb[3][i] - pr->qa[3][i]) * tt;
		const float s  = sc_sqrt(w0 * w0 + x0 * x0 + y0 * y0 + z0 * z0);
		const float w = w0 / s, x = x0 / s, y = y0 / s, z = z0 / s;
		const float q0 = 1.0f - 2.0f * (y * y + z * z), q1 = 2.0f * (x * y + z * w), q2 = 2.0f * (x * z - y * w);
		const float q3 = 2.0f * (x * y - z * w), q4 = 1.0f - 2.0f * (x * x + z * z), q5 = 2.0f * (y * z + x * w);
		const float q6 = 2.0f * (x * z + y * w), q7 = 2.0f * (y * z - x * w), q8 = 1.0f - 2.0f * (x * x + y * y);
		const float l0 = pr->la[0][i] + (pr->lb[0][i] - pr->la[0][i]) * t;
		const float l1 = pr->la[1][i] + (pr->lb[1][i] - pr->la[1][i]) * t;
		const float l2 = pr->la[2][i] + (pr->lb[2][i] - pr->la[2][i]) * t;
		const float l3 = pr->la[3][i] + (pr->lb[3][i] - pr->la[3][i]) * t;
		const float l4 = pr->la[4][i] + (pr->lb[4][i] - pr->la[4][i]) * t;
		const float l5 = pr->la[5][i] + (pr->lb[5][i] - pr->la[5][i]) * t;

		sc_lane_r[0][i] = l0 * q0;
		sc_lane_r[1][i] = l0 * q1;
		sc_lane_r[2][i] = l0 * q2;
		sc_lane_r[3][i] = l1 * q0 + l2 * q3;
		sc_lane_r[4][i] = l1 * q1 + l2 * q4;
		sc_lane_r[5][i] = l1 * q2 + l2 * q5;
		sc_lane_r[6][i] = l3 * q0 + l4 * q3 + l5 * q6;
		sc_lane_r[7][i] = l3 * q1 + l4 * q4 + l5 * q7;
		sc_lane_r[8][i] = l3 * q2 + l4 * q5 + l5 * q8;
	}
}


#ifdef SC_V
static void sc_lanes_four(const sc_pair_t *pr, float t, u32 n)
{
	const float hf = t - 0.5f;
	const SC_V vt = SC_VSET(t), g = SC_VSET(t * hf * (t - 1.0f)), hh = SC_VSET(hf * hf);
	const SC_V one = SC_VSET(1.0f), two = SC_VSET(2.0f);
	u32 i;

	for (i = 0; i < n; i += 4)
	{
		const SC_V tt = SC_VADD(vt, SC_VMUL(g, SC_VADD(SC_VMUL(SC_VLOAD(&pr->ka[i]), hh), SC_VLOAD(&pr->kb[i]))));
		const SC_V aw = SC_VLOAD(&pr->qa[0][i]), ax = SC_VLOAD(&pr->qa[1][i]);
		const SC_V ay = SC_VLOAD(&pr->qa[2][i]), az = SC_VLOAD(&pr->qa[3][i]);
		const SC_V w0 = SC_VADD(aw, SC_VMUL(SC_VSUB(SC_VLOAD(&pr->qb[0][i]), aw), tt));
		const SC_V x0 = SC_VADD(ax, SC_VMUL(SC_VSUB(SC_VLOAD(&pr->qb[1][i]), ax), tt));
		const SC_V y0 = SC_VADD(ay, SC_VMUL(SC_VSUB(SC_VLOAD(&pr->qb[2][i]), ay), tt));
		const SC_V z0 = SC_VADD(az, SC_VMUL(SC_VSUB(SC_VLOAD(&pr->qb[3][i]), az), tt));
		const SC_V s = SC_VSQRT(SC_VADD(SC_VADD(SC_VADD(SC_VMUL(w0, w0), SC_VMUL(x0, x0)), SC_VMUL(y0, y0)), SC_VMUL(z0, z0)));
		const SC_V w = SC_VDIV(w0, s), x = SC_VDIV(x0, s), y = SC_VDIV(y0, s), z = SC_VDIV(z0, s);
		const SC_V q0 = SC_VSUB(one, SC_VMUL(two, SC_VADD(SC_VMUL(y, y), SC_VMUL(z, z))));
		const SC_V q1 = SC_VMUL(two, SC_VADD(SC_VMUL(x, y), SC_VMUL(z, w)));
		const SC_V q2 = SC_VMUL(two, SC_VSUB(SC_VMUL(x, z), SC_VMUL(y, w)));
		const SC_V q3 = SC_VMUL(two, SC_VSUB(SC_VMUL(x, y), SC_VMUL(z, w)));
		const SC_V q4 = SC_VSUB(one, SC_VMUL(two, SC_VADD(SC_VMUL(x, x), SC_VMUL(z, z))));
		const SC_V q5 = SC_VMUL(two, SC_VADD(SC_VMUL(y, z), SC_VMUL(x, w)));
		const SC_V q6 = SC_VMUL(two, SC_VADD(SC_VMUL(x, z), SC_VMUL(y, w)));
		const SC_V q7 = SC_VMUL(two, SC_VSUB(SC_VMUL(y, z), SC_VMUL(x, w)));
		const SC_V q8 = SC_VSUB(one, SC_VMUL(two, SC_VADD(SC_VMUL(x, x), SC_VMUL(y, y))));
		SC_V l[6];
		u32 k;

		for (k = 0; k < 6; k++)
		{
			const SC_V a = SC_VLOAD(&pr->la[k][i]);

			l[k] = SC_VADD(a, SC_VMUL(SC_VSUB(SC_VLOAD(&pr->lb[k][i]), a), vt));
		}
		SC_VSTORE(&sc_lane_r[0][i], SC_VMUL(l[0], q0));
		SC_VSTORE(&sc_lane_r[1][i], SC_VMUL(l[0], q1));
		SC_VSTORE(&sc_lane_r[2][i], SC_VMUL(l[0], q2));
		SC_VSTORE(&sc_lane_r[3][i], SC_VADD(SC_VMUL(l[1], q0), SC_VMUL(l[2], q3)));
		SC_VSTORE(&sc_lane_r[4][i], SC_VADD(SC_VMUL(l[1], q1), SC_VMUL(l[2], q4)));
		SC_VSTORE(&sc_lane_r[5][i], SC_VADD(SC_VMUL(l[1], q2), SC_VMUL(l[2], q5)));
		SC_VSTORE(&sc_lane_r[6][i], SC_VADD(SC_VADD(SC_VMUL(l[3], q0), SC_VMUL(l[4], q3)), SC_VMUL(l[5], q6)));
		SC_VSTORE(&sc_lane_r[7][i], SC_VADD(SC_VADD(SC_VMUL(l[3], q1), SC_VMUL(l[4], q4)), SC_VMUL(l[5], q7)));
		SC_VSTORE(&sc_lane_r[8][i], SC_VADD(SC_VADD(SC_VMUL(l[3], q2), SC_VMUL(l[4], q5)), SC_VMUL(l[5], q8)));
	}
}
#endif

/* A copy for a picture the part t of the way, from its pair, into out.
 * 0 where what comes out is no number (out not made). */
static int sc_rig_blend(const sc_pair_t *pr, float t, u32 *out)
{
	const u32 lanes = (pr->lanes + 3u) & ~3u;
	u32 j, i;

#ifdef SC_V
	if (!pdc_patch_sc_rig_scalar)
		sc_lanes_four(pr, t, lanes);
	else
#endif
		sc_lanes_one(pr, t, 0, lanes);
	for (j = 0; j < SC_BONES; j++)
	{
		sc_xf_t *xo = &sc_rig_o[j];
		float r[9];
		u32 p = 0;

		if (pr->same[j])
		{
			memcpy(xo->r, pr->wr[j], sizeof(xo->r));
			memcpy(xo->t, pr->wt[j], sizeof(xo->t));
			continue;
		}
		switch (pr->turn[j])
		{
			case SC_TURN_BLEND:
				for (i = 0; i < 9; i++)
					r[i] = sc_lane_r[i][pr->lane[j]];
				break;
			case SC_TURN_LINE:
				for (i = 0; i < 9; i++)
					r[i] = pr->ra[j][i] + (pr->rb[j][i] - pr->ra[j][i]) * t;
				break;
			default: /* (the newer's, or a place alone's: none) */
				memcpy(r, pr->rb[j], sizeof(r));
				break;
		}
		if (pr->how[j] == SC_RIG_CHILD)
		{
			float l[3];

			p = pr->hang[j];
			for (i = 0; i < 3; i++)
				l[i] = pr->ta[j][i] + (pr->tb[j][i] - pr->ta[j][i]) * t;
			{
				const float *m = sc_rig_o[p].r;

				for (i = 0; i < 3; i++)
				{
					xo->r[i]     = r[0] * m[i] + r[1] * m[3 + i] + r[2] * m[6 + i];
					xo->r[3 + i] = r[3] * m[i] + r[4] * m[3 + i] + r[5] * m[6 + i];
					xo->r[6 + i] = r[6] * m[i] + r[7] * m[3 + i] + r[8] * m[6 + i];
					xo->t[i]     = l[0] * m[i] + l[1] * m[3 + i] + l[2] * m[6 + i] + sc_rig_o[p].t[i];
				}
			}
		}
		else
		{
			memcpy(xo->r, r, sizeof(r));
			for (i = 0; i < 3; i++)
				xo->t[i] = pr->ta[j][i] + (pr->tb[j][i] - pr->ta[j][i]) * t;
		}
	}
	for (j = 0; j < SC_BONES; j++)
	{
		u32 *wo = out + j * 16;

		if (pr->same[j])
		{
			memcpy(wo, pr->b + j * 16, 64);
			continue;
		}
		memcpy(&wo[0], &sc_rig_o[j].r[0], 12);
		memcpy(&wo[4], &sc_rig_o[j].r[3], 12);
		memcpy(&wo[8], &sc_rig_o[j].r[6], 12);
		memcpy(&wo[12], &sc_rig_o[j].t[0], 12);
		wo[3] = wo[7] = wo[11] = 0;
		wo[15] = pr->b[j * 16 + 15];
	}
	/* (numbers to 2^24 and nothing else, as sc_rig_take() has them) */
	for (i = 0, j = 0; i < SC_POSE_BYTES / 4; i++)
		j |= (out[i] & 0x7FFFFFFFu) + 0x34000000u;
	return !(j & 0x80000000u);
}

/* When a step takes its new pose (after sc_pose_from()): each fighter's
 * pair for its newest copy, made, and for its other copy, the pair the
 * step before made for its newest where its words are the same, or made */
static void sc_rig_step(const u32 *ram)
{
	u32 f;

	for (f = 0; f < 2; f++)
	{
		const u32 then = sc_pose_other[f] ? (sc_pose_other[f] - SC_RAM) >> 2 : 0;
		const u32 now  = (ram[((SC_POSE_NEW + f * SC_POSE_NEXT) - SC_RAM) >> 2] - SC_RAM) >> 2;
		sc_pair_t *was = &sc_pairs[f][sc_pair_new[f]];

		if (!then)
		{
			sc_pairs[f][0].ok = sc_pairs[f][1].ok = 0;
			continue;
		}
		if (!(was->ok && !memcmp(was->a, sc_pose_old[f], SC_POSE_BYTES)
					&& !memcmp(was->b, ram + then, SC_POSE_BYTES)))
			sc_rig_take(was, sc_pose_old[f], ram + then);
		sc_pair_new[f] ^= 1;
		sc_rig_take(&sc_pairs[f][sc_pair_new[f]], ram + then, ram + now);
	}
}

/* Before the step's words are looked at: both copies of each fighter's
 * pose made for a picture the part t of the way, where they can be; the
 * newest left out of the words put between two steps one by one */
static void sc_rig_make(const u32 *ram, float t)
{
	u32 f;

	for (f = 0; f < 2; f++)
	{
		const sc_pair_t *pn = &sc_pairs[f][sc_pair_new[f]], *po = &sc_pairs[f][sc_pair_new[f] ^ 1];
		const u32 now = (ram[((SC_POSE_NEW + f * SC_POSE_NEXT) - SC_RAM) >> 2] - SC_RAM) >> 2;

		sc_rig_ok[f][0] = sc_rig_ok[f][1] = 0;
		if (!sc_pose_other[f])
			continue;
		sc_rig_ok[f][1] = (u8)(po->ok && sc_rig_blend(po, t, sc_rig_out[f][1]));
		sc_rig_ok[f][0] = (u8)(pn->ok && sc_rig_blend(pn, t, sc_rig_out[f][0]));
		if (sc_rig_ok[f][0])
		{
			sc_rig_lo[f] = now;
			sc_rig_hi[f] = now + SC_POSE_BYTES / 4;
		}
	}
}

/* The copy at first (a word's index) as want has it, for the picture */
static void sc_rig_put(u32 *ram, u32 first, const u32 *want, int mixed)
{
	u32 i;

	for (i = 0; i < SC_POSE_BYTES / 4; i++)
	{
		const u32 word = first + i;

		if (ram[word] == want[i] || (sc_drawn[word >> 3] & (1 << (word & 7))))
			continue;
		if (sc_blends == SC_BLEND_MAX)
		{
			sc_over = 1;
			return;
		}
		ram[word] = want[i];
		sc_blend[sc_blends].word  = word;
		sc_blend[sc_blends].value = want[i];
		sc_blends++;
		if (mixed && !(sc_mixed[word >> 3] & (1 << (word & 7))))
		{
			sc_mixed[word >> 3] |= (u8)(1 << (word & 7));
			sc_marked = 1;
		}
	}
}

/* After: put in place (and the newest no longer left out) */
static void sc_rig_place(u32 *ram)
{
	u32 f;

	for (f = 0; f < 2; f++)
	{
		if (sc_rig_ok[f][0] && !sc_over)
			sc_rig_put(ram, sc_rig_lo[f], sc_rig_out[f][0], 1);
		if (sc_rig_ok[f][1] && !sc_over)
			sc_rig_put(ram, (sc_pose_other[f] - SC_RAM) >> 2, sc_rig_out[f][1], 0);
	}
}

/* The other copies, for a picture the part t of the way */
static void sc_pose_between(u32 *ram, float t)
{
	u32 f, b, i;

	for (f = 0; f < 2; f++)
	{
		const u32 first = sc_pose_other[f] ? (sc_pose_other[f] - SC_RAM) >> 2 : 0;
		const u32 *was  = sc_pose_old[f];

		/* (put between the two as bones: sc_rig_place()) */
		if (!first || sc_rig_ok[f][1])
			continue;
		for (b = 0; b < SC_POSE_BYTES / 4; b += 16)
		{
			float most = 0;

			for (i = b; i < b + 16; i++)
				if (sc_number(ram[first + i]) && sc_number(was[i]))
				{
					const float x = sc_abs(sc_float(ram[first + i]));
					const float y = sc_abs(sc_float(was[i]));

					if (x > most)
						most = x;
					if (y > most)
						most = y;
				}
			most *= 0.125f;
			if (most < 0.75f)
				most = 0.75f;
			for (i = b; i < b + 16; i++)
			{
				const u32 word = first + i;
				const u32 now  = ram[word];
				float a, c, v;
				u32 w;

				if (now == was[i] || !sc_number(now) || !sc_number(was[i])
						|| (sc_drawn[word >> 3] & (1 << (word & 7))))
					continue;
				a = sc_float(was[i]);
				c = sc_float(now);
				if (sc_abs(c - a) > most)
					continue;
				v = a + (c - a) * t;
				memcpy(&w, &v, sizeof(w));
				if (w == now)
					continue;
				if (sc_blends == SC_BLEND_MAX)
				{
					sc_over = 1;
					return;
				}
				ram[word] = w;
				sc_blend[sc_blends].word  = word;
				sc_blend[sc_blends].value = w;
				sc_blends++;
			}
		}
	}
}


/* After a step: what changed since the one before it. Returns whether
 * words stand changed for the picture. */
static int sc_step_pass(int blend, float t)
{
	u32 *ram = sc_ram();
	u32 lo, hi, page, n;
	u32 work_lo = sc_get(SC_POOL), work_hi = 0;

	sc_blends = 0;
	sc_over   = 0;
	if (!sc_list_pages(&lo, &hi))
		blend = 0;
	/* (only what such a pool can be: in the heap, a megabyte at most) */
	if (work_lo >= 0x8C392000u && work_lo < 0x8CF00000u - 0x20u && !(work_lo & 3)
			&& sc_get(work_lo) == SC_POOL_HEAD)
		work_hi = sc_get(work_lo + 0x10);
	if (work_hi > 0x8CF00000u || work_hi <= work_lo
			|| work_hi - work_lo > SC_LIST_BYTES)
		work_lo = work_hi = SC_RAM;
	work_lo = (work_lo - SC_RAM) >> 2;
	work_hi = (work_hi - SC_RAM + 3) >> 2;
	sc_rig_lo[0] = sc_rig_hi[0] = sc_rig_lo[1] = sc_rig_hi[1] = 0;
	sc_rig_ok[0][0] = sc_rig_ok[0][1] = sc_rig_ok[1][0] = sc_rig_ok[1][1] = 0;
	if (sc_own_ok && sc_shadow_ok)
	{
		sc_pose_from(ram);
		sc_rig_step(ram);
		if (blend)
			sc_rig_make(ram, t);
	}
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
				sc_block(ram, b, blend
						&& (b < SC_LIBS_FIRST || b >= SC_LIBS_LAST)
						&& (b + 16 <= SC_FREE_FIRST || b >= SC_FREE_LAST)
						&& (b + 16 <= work_lo || b >= work_hi), t);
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
		/* (what is kept of a page from before the last state is never
		 * looked at: a core that has loaded the state keeps none) */
		if (!sc_known[page])
		{
			memcpy(sc_shadow + first, ram + first, SC_PAGE_WORDS * 4);
			sc_known[page] = 1;
		}
		else if (memcmp(ram + first, sc_shadow + first, SC_PAGE_WORDS * 4))
		{
			memcpy(sc_shadow + first, ram + first, SC_PAGE_WORDS * 4);
			sc_life[page] = SC_PAGE_LIFE;
		}
	}
	sc_shadow_ok = 1;
	if (blend && !sc_over)
	{
		sc_rig_place(ram);
		if (!sc_over)
			sc_pose_between(ram, t);
	}
	sc_rig_lo[0] = sc_rig_hi[0] = sc_rig_lo[1] = sc_rig_hi[1] = 0;
	if (sc_blends > pdc_patch_sc_counts[SC_N_BLENDS])
		pdc_patch_sc_counts[SC_N_BLENDS] = sc_blends;
	if (sc_over)
	{
		/* too many: the picture is the step's own */
		u32 i;

		for (i = 0; i < sc_blends; i++)
			ram[sc_blend[i].word] = sc_shadow[sc_blend[i].word];
		sc_blends = 0;
		pdc_patch_sc_counts[SC_N_BLENDS_OVER]++;
		return 0;
	}
	return blend;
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
			sc_marked = 1;
			if (last)
				continue;
		}
		ram[word] = sc_shadow[word];
	}
	sc_blends = 0;
}

/* After a picture that is not the last of its step: what it wrote of
 * the game's own variables is noted */
static void sc_drawn_note(void)
{
	const u32 *ram = sc_ram();
	u32 page;

	sc_undos = 0;
	if (!sc_own_ok)
		return;
	for (page = SC_OWN_FIRST; page < SC_OWN_LAST; page++)
	{
		const u32 first = page * SC_PAGE_WORDS;
		u32 i;

		if (!memcmp(ram + first, sc_shadow + first, SC_PAGE_WORDS * 4))
			continue;
		for (i = first; i < first + SC_PAGE_WORDS; i++)
		{
			if (ram[i] == sc_shadow[i] || (i >= SC_IRQ_FIRST && i < SC_IRQ_LAST)
					|| (i >= SC_FREE_FIRST && i < SC_FREE_LAST))
				continue;
			if (sc_undos == SC_UNDO_MAX)
			{
				/* too many: none is taken back, and the next picture
				 * is drawn over what this one left */
				sc_undos = 0;
				pdc_patch_sc_counts[SC_N_UNDO_OVER]++;
				return;
			}
			sc_undo[sc_undos].word  = i;
			sc_undo[sc_undos].value = ram[i];
			sc_undos++;
		}
	}
	if (sc_undos > pdc_patch_sc_counts[SC_N_UNDO])
		pdc_patch_sc_counts[SC_N_UNDO] = sc_undos;
}

/* Before the next picture of the same step: it is taken back, where
 * nothing else has written since */
static void sc_undraw(void)
{
	u32 *ram = sc_ram();
	u32 i;

	for (i = 0; i < sc_undos; i++)
		if (ram[sc_undo[i].word] == sc_undo[i].value)
			ram[sc_undo[i].word] = sc_shadow[sc_undo[i].word];
	sc_undos = 0;
}

/* Where list i (0 to 3: the four that are kept in memory until the
 * picture is sent) begins and how many words have been sent to it, 0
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
	if (base < 0x00010000u || end <= base || end - base > SC_LIST_BYTES
			|| ((base | end) & 3))
		return NULL;
	*words = (end - base) >> 2;
	return sc_ram() + (base >> 2);
}

/* The first list is the shadows': volumes, each a parameter of the tile
 * accelerator's (8 words, the first with 4 in its top three bits and
 * the list's type, 1 or 3, below them) and after it triangles (16 words:
 * one with 7 at the top, three corners x y z on the screen, 6 unused).
 * A step sends as many triangles as face the light, so two steps'
 * lists are seldom of one shape. */
typedef struct
{
	u32 head, isp; /* the parameter's first two words */
	u32 first;     /* the word its triangles begin at */
	u32 count;     /* how many they are */
	float mid[3];  /* the middle of their corners */
} sc_volume_t;

/* The volumes of a list of that many words, SC_VOLUMES_MAX at most.
 * Returns how many, 0 for a list that is not volumes alone. */
static u32 sc_volumes(const u32 *list, u32 words, sc_volume_t *v)
{
	u32 n = 0, w = 0, k;

	while (w < words)
	{
		const u32 head = list[w];

		if ((head & 0xE5000000u) == 0x81000000u)
		{
			if (n == SC_VOLUMES_MAX || w + 8 > words)
				return 0;
			v[n].head   = head;
			v[n].isp    = list[w + 1];
			v[n].first  = w + 8;
			v[n].count  = 0;
			v[n].mid[0] = v[n].mid[1] = v[n].mid[2] = 0;
			n++;
			w += 8;
		}
		else if ((head >> 29) == 7 && n && w + 16 <= words)
		{
			for (k = 0; k < 9; k++)
			{
				if (!sc_number(list[w + 1 + k]))
					return 0;
				v[n - 1].mid[k % 3] += sc_float(list[w + 1 + k]);
			}
			v[n - 1].count++;
			w += 16;
		}
		else
			return 0;
	}
	for (k = 0; k < n; k++)
	{
		const float corners = (float)v[k].count * 3.0f;

		if (!v[k].count)
			return 0;
		v[k].mid[0] /= corners;
		v[k].mid[1] /= corners;
		v[k].mid[2] /= corners;
	}
	return n;
}

/* A picture the part t of the way from the step before: where both
 * steps sent the same volumes, each is moved back whole by the part of
 * the way its middle has come that is still to go. now is what the
 * step sent, in the list too. Returns whether the list was changed. */
static int sc_volumes_move(u32 *list, const u32 *now, u32 now_words,
		const u32 *was, u32 was_words, float t)
{
	sc_volume_t a[SC_VOLUMES_MAX], b[SC_VOLUMES_MAX];
	const u32 n = sc_volumes(now, now_words, b);
	int moved = 0;
	u32 i, k, w;

	if (!n || sc_volumes(was, was_words, a) != n)
		return 0;
	for (i = 0; i < n; i++)
		if (a[i].head != b[i].head || a[i].isp != b[i].isp)
			return 0;
	for (i = 0; i < n; i++)
	{
		float d[3];

		for (k = 0; k < 3; k++)
			d[k] = b[i].mid[k] - a[i].mid[k];
		/* (too far: another volume in this one's place, and the step's) */
		if (sc_abs(d[0]) > SC_VOLUME_STEP || sc_abs(d[1]) > SC_VOLUME_STEP)
			continue;
		for (k = 0; k < 3; k++)
			d[k] *= t - 1.0f;
		for (w = b[i].first; w < b[i].first + b[i].count * 16; w += 16)
			for (k = 0; k < 9; k++)
			{
				const float f = sc_float(now[w + 1 + k]) + d[k % 3];

				memcpy(&list[w + 1 + k], &f, sizeof(f));
			}
		moved = 1;
	}
	return moved;
}

/* What a step sends to the lists that is drawn where its view puts it:
 * sprites (a parameter for the tile accelerator with 5 in its top three
 * bits, then vertices of 64 bytes: four corners, x y z, the last without
 * its z) and strips of polygons of 32-byte vertices (a parameter with 4,
 * then vertices of x y z, the last with bit 28). The scenery far off,
 * drawn as much as is in view, so seldom the same things two steps
 * running. One of the newer step's that has, among the step before's,
 * one with the same parameter, of about its size and with as many
 * corners, nearest where it would be now, not farther than
 * SC_SPRITE_NEAR pixels from there, and is that one's nearest too, is
 * put between the two. Where it would be now: where the newer step's
 * view shows the place, at its depth, that the step before's view
 * showed it at (the view turns as the fighters circle, and all the
 * scenery with it), or where it would be had it moved as the sprites
 * sure to be the same moved (each the other's nearest, SC_SPRITE_STEP
 * pixels at most apart: the middle of their moves), the nearer. */
#define SC_SPRITES_MAX 512u
#define SC_SPRITE_STEP 64.0f
#define SC_SPRITE_NEAR 12.0f
#define SC_STRIP_MAX   64u
/* the game's projection: the length to the screen, and its middle */
#define SC_FOCAL       576.7f
#define SC_MID_X       320.0f
#define SC_MID_Y       240.0f

typedef struct
{
	u32 at;        /* the word its (first) vertex begins at */
	u32 param;     /* the word its parameter begins at */
	u32 corners;   /* 0 for a sprite, else the strip's vertices */
	float x, y, z, w, h;
	float px, py;  /* where the views put it in the newer step */
	int seen;      /* px, py are */
} sc_sprite_t;

/* A place in the world from one on the screen and its depth (the tile
 * accelerator's z is 1 over it), through a view (16 numbers: a turn in
 * the first three rows, a place in the fourth); and back */
static int sc_unproject(const float *v, float sx, float sy, float sz, float *out)
{
	float p[3], d;
	u32 i;

	if (!(sz > 1e-6f))
		return 0;
	d    = 1.0f / sz;
	p[0] = (sx - SC_MID_X) * d / SC_FOCAL - v[12];
	p[1] = (sy - SC_MID_Y) * d / SC_FOCAL - v[13];
	p[2] = d - v[14];
	for (i = 0; i < 3; i++)
		out[i] = p[0] * v[i * 4] + p[1] * v[i * 4 + 1] + p[2] * v[i * 4 + 2];
	return 1;
}

static int sc_project(const float *v, const float *at, float *sx, float *sy)
{
	float p[3];
	u32 j;

	for (j = 0; j < 3; j++)
		p[j] = at[0] * v[j] + at[1] * v[4 + j] + at[2] * v[8 + j] + v[12 + j];
	if (!(p[2] > 1e-6f))
		return 0;
	*sx = SC_MID_X + SC_FOCAL * p[0] / p[2];
	*sy = SC_MID_Y + SC_FOCAL * p[1] / p[2];
	return 1;
}

/* A polygon's parameter in words (intensity with an offset colour: 16),
 * and 0 for one whose vertices are not of 32 bytes (two volumes, floating
 * colours with a texture) or that is a modifier volume */
static u32 sc_poly_words(u32 pcw)
{
	const u32 list = (pcw >> 24) & 7;
	const u32 col  = (pcw >> 4) & 3;

	if (list == 1 || list == 3 || (pcw & 0x40) || (col == 1 && (pcw & 8)))
		return 0;
	return col == 2 && (pcw & 4) ? 16 : 8;
}

static u32 sc_sprites(const u32 *list, u32 words, sc_sprite_t *s)
{
	u32 n = 0, w = 0, param = 0;
	int kind = 0; /* 1 sprites, 2 strips */

	while (w + 8 <= words && n < SC_SPRITES_MAX)
	{
		const u32 head = list[w] >> 29;

		if (head == 4 || head == 5)
		{
			const u32 size = head == 4 ? sc_poly_words(list[w]) : 8;

			param = w;
			kind  = head == 5 ? 1 : size ? 2 : 0;
			w += size ? size : 8;
		}
		else if (head == 7 && kind == 1 && w + 16 <= words)
		{
			float x0, y0, x1, y1;

			x0 = sc_float(list[w + 1]);
			y0 = sc_float(list[w + 2]);
			x1 = sc_float(list[w + 7]);
			y1 = sc_float(list[w + 8]);
			if (sc_number(list[w + 1]) && sc_number(list[w + 2]) && sc_number(list[w + 3])
					&& sc_number(list[w + 7]) && sc_number(list[w + 8]))
			{
				s[n].at      = w;
				s[n].param   = param;
				s[n].corners = 0;
				s[n].x       = (x0 + x1) * 0.5f;
				s[n].y       = (y0 + y1) * 0.5f;
				s[n].z       = sc_float(list[w + 3]);
				s[n].w       = sc_abs(x1 - x0);
				s[n].h       = sc_abs(y1 - y0);
				s[n].seen    = 0;
				n++;
			}
			w += 16;
		}
		else if (head == 7 && kind == 2)
		{
			/* a strip, to the vertex that ends it */
			float lo[2], hi[2], sum[3];
			u32 v = w, c = 0, k;
			int ok = 1, ended = 0;

			lo[0] = lo[1] = 1e30f;
			hi[0] = hi[1] = -1e30f;
			sum[0] = sum[1] = sum[2] = 0;
			while (v + 8 <= words && (list[v] >> 29) == 7 && !ended)
			{
				for (k = 0; k < 3; k++)
				{
					if (!sc_number(list[v + 1 + k]))
						ok = 0;
					sum[k] += sc_float(list[v + 1 + k]);
				}
				for (k = 0; k < 2; k++)
				{
					const float f = sc_float(list[v + 1 + k]);

					if (f < lo[k])
						lo[k] = f;
					if (f > hi[k])
						hi[k] = f;
				}
				ended = (list[v] & 0x10000000u) != 0;
				c++;
				v += 8;
			}
			if (ok && ended && c <= SC_STRIP_MAX)
			{
				s[n].at      = w;
				s[n].param   = param;
				s[n].corners = c;
				s[n].x       = sum[0] / (float)c;
				s[n].y       = sum[1] / (float)c;
				s[n].z       = sum[2] / (float)c;
				s[n].w       = hi[0] - lo[0];
				s[n].h       = hi[1] - lo[1];
				s[n].seen    = 0;
				n++;
			}
			w = v;
		}
		else
			w += 8;
	}
	return n;
}

static int sc_sprite_like(const u32 *a, const sc_sprite_t *p, const u32 *b, const sc_sprite_t *q)
{
	u32 k;

	if (p->corners != q->corners)
		return 0;
	for (k = 0; k < 4; k++)
		if (a[p->param + k] != b[q->param + k])
			return 0;
	return sc_abs(p->w - q->w) <= 0.25f * (p->w + 1.0f)
		&& sc_abs(p->h - q->h) <= 0.25f * (p->h + 1.0f);
}

/* How far the newer step's q is from where the step before's p would be
 * now, squared: by the views, or moved by (ox, oy) */
static float sc_sprite_gap(const sc_sprite_t *p, const sc_sprite_t *q, float ox, float oy)
{
	const float dx = q->x - (p->x + ox), dy = q->y - (p->y + oy);
	float d = dx * dx + dy * dy;

	if (p->seen)
	{
		const float ex = q->x - p->px, ey = q->y - p->py;

		if (ex * ex + ey * ey < d)
			d = ex * ex + ey * ey;
	}
	return d;
}

/* The nearest of the step before's (a, m of them) to the newer's q, or of
 * the newer's (b, n of them) to the step before's p: n or m for none
 * within far pixels */
static u32 sc_sprite_was(const u32 *now, const sc_sprite_t *q, const u32 *was,
		const sc_sprite_t *a, u32 m, float ox, float oy, float far)
{
	float most = far * far;
	u32 best = m, k;

	for (k = 0; k < m; k++)
	{
		const float d = sc_sprite_gap(&a[k], q, ox, oy);

		if (d <= most && sc_sprite_like(was, &a[k], now, q))
		{
			most = d;
			best = k;
		}
	}
	return best;
}

static u32 sc_sprite_now(const u32 *was, const sc_sprite_t *p, const u32 *now,
		const sc_sprite_t *b, u32 n, float ox, float oy, float far)
{
	float most = far * far;
	u32 best = n, k;

	for (k = 0; k < n; k++)
	{
		const float d = sc_sprite_gap(p, &b[k], ox, oy);

		if (d <= most && sc_sprite_like(was, p, now, &b[k]))
		{
			most = d;
			best = k;
		}
	}
	return best;
}

/* The one like the newer step's q among the step before's within
 * SC_SPRITE_STEP pixels, where q is the only one like it within as many
 * of that one among the newer's (a lens flare's parts, each its own,
 * laid out from where the sun is): m for none */
static u32 sc_sprite_only(const u32 *now, const sc_sprite_t *q, const u32 *was,
		const sc_sprite_t *a, u32 m, const sc_sprite_t *b, u32 n)
{
	const float far = SC_SPRITE_STEP * SC_SPRITE_STEP;
	u32 found = m, k;

	for (k = 0; k < m; k++)
	{
		const float dx = a[k].x - q->x, dy = a[k].y - q->y;

		if (dx * dx + dy * dy <= far && sc_sprite_like(was, &a[k], now, q))
		{
			if (found < m)
				return m;
			found = k;
		}
	}
	if (found == m)
		return m;
	for (k = 0; k < n; k++)
	{
		const float dx = b[k].x - a[found].x, dy = b[k].y - a[found].y;

		if (&b[k] != q && dx * dx + dy * dy <= far && sc_sprite_like(was, &a[found], now, &b[k]))
			return m;
	}
	return found;
}

/* the middle of n numbers, n of them at most SC_SPRITES_MAX (they are
 * put in order) */
static float sc_middle(float *v, u32 n)
{
	u32 i, k;

	for (i = 1; i < n; i++)
	{
		const float x = v[i];

		for (k = i; k > 0 && v[k - 1] > x; k--)
			v[k] = v[k - 1];
		v[k] = x;
	}
	return n ? v[n / 2] : 0.0f;
}

/* views: the step before's and the newer step's (16 numbers each), or
 * NULL where they are not to be had */
static int sc_sprites_move(u32 *list, const u32 *now, u32 now_words,
		const u32 *was, u32 was_words, float t, const float *views)
{
	static sc_sprite_t a[SC_SPRITES_MAX], b[SC_SPRITES_MAX];
	static float mx[SC_SPRITES_MAX], my[SC_SPRITES_MAX];
	const u32 n = sc_sprites(now, now_words, b);
	const u32 m = n ? sc_sprites(was, was_words, a) : 0;
	u32 sure = 0;
	float ox = 0, oy = 0;
	int moved = 0;
	u32 i, j, k, c;

	if (!m)
		return 0;
	for (i = 0; i < n; i++)
	{
		const u32 at = sc_sprite_was(now, &b[i], was, a, m, 0, 0, SC_SPRITE_STEP);

		if (at < m && sc_sprite_now(was, &a[at], now, b, n, 0, 0, SC_SPRITE_STEP) == i)
		{
			mx[sure] = b[i].x - a[at].x;
			my[sure] = b[i].y - a[at].y;
			sure++;
		}
	}
	if (sure)
	{
		ox = sc_middle(mx, sure);
		oy = sc_middle(my, sure);
	}
	if (views)
		for (j = 0; j < m; j++)
		{
			float place[3];

			a[j].seen = sc_unproject(views, a[j].x, a[j].y, a[j].z, place)
				&& sc_project(views + 16, place, &a[j].px, &a[j].py);
		}
	for (i = 0; i < n; i++)
	{
		const u32 at = b[i].at;

		j = sc_sprite_was(now, &b[i], was, a, m, ox, oy, SC_SPRITE_NEAR);
		if (j == m || sc_sprite_now(was, &a[j], now, b, n, ox, oy, SC_SPRITE_NEAR) != i)
			j = sc_sprite_only(now, &b[i], was, a, m, b, n);
		if (j == m)
			continue;
		if (a[j].x == b[i].x && a[j].y == b[i].y && a[j].w == b[i].w && a[j].h == b[i].h)
			continue;
		/* the corners: x y z three times and x y the fourth of a sprite,
		 * x y z of each vertex of a strip */
		for (c = 0; c < (b[i].corners ? b[i].corners : 1); c++)
			for (k = 1; k <= (b[i].corners ? 3u : 11u); k++)
			{
				const u32 from = was[a[j].at + c * 8 + k];
				const u32 to   = now[at + c * 8 + k];

				if (from != to && sc_number(from) && sc_number(to))
				{
					const float f = sc_float(from) + (sc_float(to) - sc_float(from)) * t;

					memcpy(&list[at + c * 8 + k], &f, sizeof(f));
					moved = 1;
				}
			}
	}
	return moved;
}

/* The words of a list that are where something is drawn: x y z of each
 * vertex of a polygon, the corners of a sprite (x y z three times, x y),
 * the corners of a modifier volume's triangle (x y z three times). Only
 * those are put between two steps where two steps sent lists of one
 * shape: the rest (texture coordinates, two to a word, and colours, four
 * to a word, which can look numbers, and the parameters) is the newer
 * step's. Marked in sc_coords. */
static u8 sc_coords[SC_SENT_MAX / 8];

static void sc_coords_find(const u32 *list, u32 words)
{
	u32 w = 0, vertex = 8, last = 3, k;
	int open = 0; /* vertices follow */

	memset(sc_coords, 0, (words + 7) / 8);
	while (w + 8 <= words)
	{
		const u32 head = list[w] >> 29;

		if (head == 4 || head == 5)
		{
			const u32 pcw  = list[w];
			const u32 type = (pcw >> 24) & 7;
			const u32 col  = (pcw >> 4) & 3;
			const int textured = (pcw & 8) != 0, two = (pcw & 0x40) != 0;

			open = 1;
			if (head == 5)
			{
				vertex = 16;
				last   = 11;
			}
			else if (type == 1 || type == 3)
			{
				vertex = 16;
				last   = 9;
			}
			else
			{
				vertex = textured && (two || col == 1) ? 16 : 8;
				last   = 3;
			}
			w += head == 4 && type != 1 && type != 3 && (two || (col == 2 && (pcw & 4))) ? 16 : 8;
			continue;
		}
		if (head == 7 && open && w + vertex <= words)
		{
			for (k = 1; k <= last; k++)
				sc_coords[(w + k) >> 3] |= (u8)(1 << ((w + k) & 7));
			w += vertex;
			continue;
		}
		open = 0;
		w += 8;
	}
}

/* After a step: what it sent to the lists is kept, and for a picture
 * between this step and the last it is put between the two, where both
 * sent the same things; the shadows' volumes and the sprites are
 * moved. */
static void sc_sent_pass(int blend, float t, const float *views)
{
	const u8 now = (u8)(sc_sent_now ^ 1);
	u32 i;

	for (i = 0; i < 4; i++)
	{
		u32 words, w;
		u32 *list       = sc_list(i, &words);
		u32 *kept       = sc_sent[now][i];
		const u32 *was  = sc_sent[sc_sent_now][i];

		sc_sent_changed[i] = 0;
		if (words > pdc_patch_sc_counts[SC_N_SENT])
			pdc_patch_sc_counts[SC_N_SENT] = words;
		if (words > SC_SENT_MAX)
		{
			/* more than is kept: the list is the step's as it is */
			pdc_patch_sc_counts[SC_N_SENT_OVER]++;
			words = 0;
		}
		sc_sent_words[now][i] = words;
		if (!words)
			continue;
		memcpy(kept, list, words * 4);
		if (!blend)
			continue;
		if (i == 0 && sc_volumes_move(list, kept, words, was,
					sc_sent_words[sc_sent_now][0], t))
		{
			sc_sent_changed[0] = 1;
			continue;
		}
		if (sc_sent_words[sc_sent_now][i] != words)
		{
			if (sc_sprites_move(list, kept, words, was, sc_sent_words[sc_sent_now][i], t, views))
				sc_sent_changed[i] = 1;
			continue;
		}
		/* the same things: every word that is no number is the same */
		sc_coords_find(kept, words);
		for (w = 0; w < words; w++)
			if (kept[w] != was[w]
					&& !(sc_number(kept[w]) && sc_number(was[w])))
				break;
		if (w < words)
		{
			if (sc_sprites_move(list, kept, words, was, words, t, views))
				sc_sent_changed[i] = 1;
			continue;
		}
		for (w = 0; w < words; w += 8)
		{
			float most = 0;
			u32 k;

			for (k = w; k < w + 8 && k < words; k++)
				if (sc_number(kept[k]) && (sc_coords[k >> 3] & (1 << (k & 7))))
				{
					const float a = sc_abs(sc_float(kept[k]));

					if (a > most)
						most = a;
				}
			most *= 0.125f;
			if (most < 0.75f)
				most = 0.75f;
			for (k = w; k < w + 8 && k < words; k++)
				if (kept[k] != was[k] && (sc_coords[k >> 3] & (1 << (k & 7)))
						&& sc_abs(sc_float(kept[k]) - sc_float(was[k])) > most)
					break;
			if (k < w + 8 && k < words)
				continue;
			for (k = w; k < w + 8 && k < words; k++)
				if (kept[k] != was[k] && (sc_coords[k >> 3] & (1 << (k & 7))))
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
	const u32 desc = sc_desc();
	u32 i;

	for (i = 0; i < 4; i++)
	{
		u32 base;

		if (!sc_sent_changed[i])
			continue;
		sc_sent_changed[i] = 0;
		if (!desc)
			continue;
		/* (where the list begins, whatever its end is by now: the lists
		 * have been sent and begun again since) */
		base = (sc_get(desc - 0x24 + i * 4) & 0x00FFFFFFu) + 0x20;
		if (base >= 0x00010000u && !(base & 3)
				&& base + sc_sent_words[sc_sent_now][i] * 4 <= 0x01000000u)
			memcpy(sc_ram() + (base >> 2), sc_sent[sc_sent_now][i],
					sc_sent_words[sc_sent_now][i] * 4);
	}
}

/* Where the step left the lists' ends, in the state's own words */
static void sc_ends_keep(u32 desc)
{
	u32 e[4], i;

	for (i = 0; i < 4; i++)
		e[i] = desc ? sc_get(desc + 4 + i * 4) & 0x00FFFFFFu : 0;
	for (i = 0; i < 3; i++)
		sc_put(SC_ENDS + i * 4, e[i] | ((e[3] >> (i * 8)) & 0xFF) << 24);
}

/* What the step sent to the lists is still in them: their ends are
 * where it left them, for a picture without a step */
static void sc_ends_back(u32 desc)
{
	u32 e[4], i;

	e[3] = 0;
	for (i = 0; i < 3; i++)
	{
		const u32 w = sc_get(SC_ENDS + i * 4);

		e[i]  = w & 0x00FFFFFFu;
		e[3] |= (w >> 24) << (i * 8);
	}
	for (i = 0; i < 4; i++)
	{
		const u32 base = sc_get(desc - 0x24 + i * 4);

		/* (only what an end of that list can be) */
		if (e[i] >= (base & 0x00FFFFFFu) + 0x20
				&& e[i] - (base & 0x00FFFFFFu) <= SC_LIST_BYTES && !(e[i] & 3))
			sc_put(desc + 4 + i * 4, (base & 0xFF000000u) | e[i]);
	}
}

/* Whatever stands changed for the picture being drawn is the step's
 * again: before a state is saved, and at a vertical blank that comes
 * before the picture is done. */
static void sc_settle(void)
{
	if (sc_drawing && sc_blends)
		sc_unblend(sc_last);
	sc_sent_back();
}

/* What the accelerator has been given since the start of its input, in
 * blocks, where the core can tell (pdc_patch_ta_input); and that input */
static const u32 *sc_ta_base;
static u32 sc_ta_at(void)
{
	sc_ta_base = NULL;
	return pdc_patch_ta_input ? pdc_patch_ta_input(&sc_ta_base) : 0;
}

/* The step's (and the fade's) blocks to the accelerator are taken from
 * its input as the game gives them: where they began is kept on this
 * side for as long as the turn lasts. A state saved or loaded in
 * between forgets it, and nothing of that step's is kept, in the core
 * that goes on as in one that loads the state. */


static void sc_take_begin(void)
{
	sc_take_from = sc_ta_at();
	sc_take_base = sc_ta_base;
	sc_taking    = sc_take_base != NULL;
}

/* Bytes given since sc_take_begin(), copied to the game's memory at to,
 * where at most room bytes fit; 0 for none or for what does not fit */
static u32 sc_take_end(u32 to, u32 room)
{
	const u32 at = sc_ta_at();
	u32 bytes;

	if (!sc_taking || sc_ta_base != sc_take_base || at < sc_take_from)
	{
		sc_taking = 0;
		return 0;
	}
	sc_taking = 0;
	bytes = (at - sc_take_from) * 32;
	if (bytes > room)
	{
		pdc_patch_sc_counts[to == SC_DIRECT_DATA ? SC_N_DIRECT_OVER : SC_N_FADE_OVER]++;
		return 0;
	}
	if (bytes)
		memcpy(pdc_patch_ram(to), sc_take_base + sc_take_from * 8, bytes);
	return bytes;
}

/* A turn that steps, at its start: what its step sends straight to the
 * accelerator is noted from here */
static void sc_direct_take(void)
{
	sc_put(SC_DIRECT, sc_get(SC_SEQ));
	sc_put(SC_DIRECT + 4, 0);
	sc_take_begin();
}

/* Before its picture: what the step sent straight is kept, here if it
 * fits and in video memory if not (the opening's steps send up to 565 KB),
 * where the header has its place and its sum */
static void sc_direct_give(void)
{
	const u32 at = sc_ta_at();
	u32 bytes, where = 0, sum = 0;

	if (!sc_taking)
		return;
	if (sc_ta_base == sc_take_base && at >= sc_take_from
			&& (at - sc_take_from) * 32 > SC_DIRECT_BYTES)
	{
		sc_taking = 0;
		bytes = (at - sc_take_from) * 32;
		if (bytes > SC_KEEP_BYTES || !pdc_patch_ta_keep
				|| !pdc_patch_ta_keep(sc_take_base + sc_take_from * 8, bytes >> 5, &where, &sum))
		{
			pdc_patch_sc_counts[SC_N_DIRECT_OVER]++;
			bytes = 0;
		}
	}
	else
		bytes = sc_take_end(SC_DIRECT_DATA, SC_DIRECT_BYTES);
	if (bytes > pdc_patch_sc_counts[SC_N_DIRECT])
		pdc_patch_sc_counts[SC_N_DIRECT] = bytes;
	sc_put(SC_DIRECT + 4, bytes);
	sc_put(SC_DIRECT + 8, where);
	sc_put(SC_DIRECT + 12, sum);
}

/* A turn that does not step: the blocks its step sent, again, where the
 * accelerator's input has nothing of the turn's yet (the game's pointer
 * for it at its start), and the pointer where sending them would have
 * left it */
static void sc_direct_again(u32 desc)
{
	const u32 bytes = sc_get(SC_DIRECT + 4);
	const u32 from  = desc ? sc_get(desc + 0x14) : 0;

	if (!desc || sc_get(SC_DIRECT) != sc_get(SC_SEQ) || !bytes
			|| bytes > SC_KEEP_BYTES || (bytes & 31)
			|| sc_get(desc) != from || ((from >> 26) & 7) != 4)
		return;
	if (bytes <= SC_DIRECT_BYTES)
	{
		if (pdc_patch_ta)
			pdc_patch_ta((u32 *)pdc_patch_ram(SC_DIRECT_DATA), bytes >> 5);
	}
	/* (what video memory holds is the state's: a core that loaded it sends
	 * the same, or, written over since, neither does) */
	else if (!pdc_patch_ta_kept
			|| !pdc_patch_ta_kept(sc_get(SC_DIRECT + 8), bytes >> 5, sc_get(SC_DIRECT + 12)))
		return;
	sc_put(desc, from + bytes);
	pdc_patch_sc_counts[SC_N_DIRECT_SENT]++;
}

/* Where list i ends now (an address of main memory, 0 for none) */
static u32 sc_list_end(u32 desc, u32 i)
{
	const u32 end = sc_get(desc + 4 + i * 4);

	return (end & 0x1C000000u) == 0x0C000000u ? 0x8C000000u | (end & 0x00FFFFFFu) : 0;
}

/* Before the fade on a turn that steps: where it begins sending */
static void sc_fade_take(u32 desc)
{
	u32 i;

	sc_put(SC_FADE, sc_get(SC_SEQ));
	sc_put(SC_FADE + 4, 0xFFFFFFFFu);
	for (i = 0; i < 4; i++)
		sc_put(SC_FADE + 8 + i * 4, sc_list_end(desc, i));
	for (i = 0; i < 6; i++)
		sc_put(SC_FADE + 0x18 + i * 4, 0);
	sc_take_begin();
	sc_fade_live = 1;
}

/* After the fade on a turn that steps: what it sent to the lists is
 * kept after what it sent straight */
static void sc_fade_keep(u32 desc)
{
	u32 room, i;

	if (sc_get(SC_FADE + 4) != 0xFFFFFFFFu || sc_get(SC_FADE) != sc_get(SC_SEQ))
		return;
	if (!sc_fade_live)
	{
		/* (a state was saved or loaded since the fade began) */
		sc_put(SC_FADE + 4, 0x7FFFFFFFu);
		return;
	}
	sc_fade_live = 0;
	sc_put(SC_FADE + 0x1C, sc_taking ? sc_take_end(SC_FADE_DATA, SC_FADE_BYTES) : 0);
	room = SC_FADE_BYTES - sc_get(SC_FADE + 0x1C);
	for (i = 0; i < 4; i++)
	{
		const u32 from = sc_get(SC_FADE + 8 + i * 4);
		const u32 to   = sc_list_end(desc, i);
		u32 bytes      = to > from && from ? to - from : 0;

		if (bytes > SC_LIST_BYTES || (bytes & 31))
			bytes = 0;
		if (bytes > room)
		{
			pdc_patch_sc_counts[SC_N_FADE_OVER]++;
			bytes = 0;
		}
		if (bytes)
			memcpy(pdc_patch_ram(SC_FADE_DATA + SC_FADE_BYTES - room),
					pdc_patch_ram(from), bytes);
		sc_put(SC_FADE + 0x20 + i * 4, bytes);
		room -= bytes;
	}
	if (SC_FADE_BYTES - room > pdc_patch_sc_counts[SC_N_FADE])
		pdc_patch_sc_counts[SC_N_FADE] = SC_FADE_BYTES - room;
	sc_put(SC_FADE + 4, 0);
}

/* Where the fade is left out (a turn that does not step): what it sent
 * on the last step's turn, again */
static void sc_fade_again(u32 desc)
{
	const u32 direct = sc_get(SC_FADE + 0x1C);
	u32 used = direct, total = direct, i, at;

	if (sc_get(SC_FADE) != sc_get(SC_SEQ) || sc_get(SC_FADE + 4) != 0)
		return;
	for (i = 0; i < 4; i++)
		total += sc_get(SC_FADE + 0x20 + i * 4);
	if (total > SC_FADE_BYTES || !total)
		return;
	at = sc_get(desc);
	if (direct && ((at >> 26) & 7) == 4)
	{
		if (pdc_patch_ta)
			pdc_patch_ta((u32 *)pdc_patch_ram(SC_FADE_DATA), direct >> 5);
		sc_put(desc, at + direct);
	}
	for (i = 0; i < 4; i++)
	{
		const u32 bytes = sc_get(SC_FADE + 0x20 + i * 4);
		const u32 end   = sc_list_end(desc, i);
		const u32 base  = sc_get(desc - 0x24 + i * 4) & 0x00FFFFFFu;

		if (bytes && end && (end & 0x00FFFFFFu) + bytes - base <= SC_LIST_BYTES)
		{
			memcpy(pdc_patch_ram(end), pdc_patch_ram(SC_FADE_DATA + used), bytes);
			sc_put(desc + 4 + i * 4, sc_get(desc + 4 + i * 4) + bytes);
		}
		used += bytes;
	}
	pdc_patch_sc_counts[SC_N_FADE_SENT]++;
}

static void sc_shown(void)
{
	u32 f, k;

	sc_put(SC_SHOWN, sc_get(SC_SHOWN) + 1);
	for (f = 0; f < 2; f++)
	{
		const u32 pose = sc_get(SC_POSE_NEW + f * SC_POSE_NEXT);
		const int ok = !(pose & 3) && pose >= 0x8C24A000u && pose + 0x80u <= 0x8C27D000u;

		sc_put(SC_SHOWN + 4 + f * 8, ok ? sc_get(pose + 0x70) : 0);
		sc_put(SC_SHOWN + 8 + f * 8, ok ? sc_get(pose + 0x78) : 0);
	}
	for (k = 0; k < 3; k++)
		sc_put(SC_SHOWN + 0x14 + k * 4, sc_get(SC_CAMERA + 0x30 + k * 4));
	/* the view's turn, and of each fighter its hips and its head (the
	 * second and fifth of its bones' places), for a turn and a length on
	 * the screen */
	for (k = 0; k < 9; k++)
		sc_put(SC_SHOWN + 0x20 + k * 4, sc_get(SC_CAMERA + (k / 3) * 0x10 + (k % 3) * 4));
	for (f = 0; f < 2; f++)
	{
		const u32 pose = sc_get(SC_POSE_NEW + f * SC_POSE_NEXT);
		const int ok = !(pose & 3) && pose >= 0x8C24A000u && pose + 0x140u <= 0x8C27D000u;

		for (k = 0; k < 6; k++)
			sc_put(SC_SHOWN + 0x44 + f * 0x18 + k * 4,
					ok ? sc_get(pose + (k < 3 ? 0x70 : 0x130) + (k % 3) * 4) : 0);
	}
	/* and of each fighter's bones, the shortest row of any of their turns
	 * (1 where none is shrunk), and the lengths of six limbs: shoulder
	 * to elbow and elbow to wrist of both arms, knee to ankle of both
	 * legs (bones 6 to 7, 7 to 8, 10 to 11, 11 to 12, 15 to 16, 18 to
	 * 19); as the picture has them, then as the step does. 0 where the
	 * pose is not such bones. */
	for (f = 0; f < 2; f++)
	{
		static const u8 limb[6][2] = { {6, 7}, {7, 8}, {10, 11}, {11, 12}, {15, 16}, {18, 19} };
		const u32 pose = sc_get(SC_POSE_NEW + f * SC_POSE_NEXT);
		const int ok = !(pose & 3) && pose >= 0x8C24A000u && pose + SC_POSE_BYTES <= 0x8C27D000u;
		u32 n;

		for (n = 0; n < 2; n++)
		{
			const u32 *m = !ok ? NULL : (n && sc_blends ? sc_shadow : sc_ram()) + ((pose - SC_RAM) >> 2);
			const u32 at = SC_SHOWN + 0x74 + f * 0x38 + n * 0x1C;
			float least = 0, v[3];
			u32 j, i;

			for (j = 0; m && j < SC_BONES; j++)
				for (k = 0; k < 3; k++)
				{
					float r;

					for (i = 0; i < 3; i++)
						v[i] = sc_rig_number(m[j * 16 + k * 4 + i]) ? sc_float(m[j * 16 + k * 4 + i]) : 0;
					r = sc_len3(v);
					if (r != 0 && (least == 0 || r < least))
						least = r;
				}
			sc_put(at, sc_rig_u32(least));
			for (k = 0; k < 6; k++)
			{
				const u32 *p = m ? m + limb[k][0] * 16 + 12 : NULL;
				const u32 *q = m ? m + limb[k][1] * 16 + 12 : NULL;

				for (i = 0; m && i < 3; i++)
					v[i] = sc_rig_number(p[i]) && sc_rig_number(q[i]) ? sc_float(q[i]) - sc_float(p[i]) : 0;
				sc_put(at + 4 + k * 4, m ? sc_rig_u32(sc_len3(v)) : 0);
			}
		}
	}
}

/* Before a state is saved: the picture's words are put back, and all
 * that is kept is dropped, as it is when a state is loaded. The core
 * that goes on from here and one that loads the state then draw the
 * same pictures, which is what the game's time goes by: its randomness
 * is a timer's, read by the step after a picture that took as long as
 * it took. */
static void sc_saved(void)
{
	const u32 desc = sc_desc();

	sc_settle();
	sc_forget();
	/* (in the middle of a step: what it has sent so far goes on, and the
	 * rest goes straight, as with the option off) */
	(void)desc;
	/* (in the middle of a step or a fade: nothing of it is kept) */
	sc_taking    = 0;
	sc_fade_live = 0;
}

static void sc_call(unsigned fps, u32 value)
{
	u32 acc;

	if (fps <= 60)
		return;
	sc_sync();
	acc = sc_get(SC_ACC) & 0xFF;
	if (acc >= fps)
		acc = 0;
	switch (value)
	{
		case 1: /* a turn begins, at the pads: does it step? */
			/* (the lists of the picture before have been sent by now) */
			sc_sent_back();
			acc = (acc + 60) % fps;
			sc_put(SC_ACC, (sc_get(SC_ACC) & ~0xFFu) | acc);
			sc_put(SC_FLAG, acc < 60);
			if (acc < 60)
			{
				sc_put(SC_SEQ, ++sc_seq);
				sc_direct_take();
			}
			break;
		case 2: /* before the picture */
		{
			const u32 desc = sc_desc();

			/* (a picture left undone, which cannot be: as after it) */
			if (sc_drawing && sc_blends)
				sc_unblend(sc_last);
			sc_last = (u8)((acc + 60) % fps < 60);
			if (sc_get(SC_FLAG) != 0)
				sc_direct_give();
			else
				sc_direct_again(desc);
			if (sc_get(SC_FLAG) != 0)
			{
				float t   = (float)(acc + fps - 60) / (float)fps;
				float views[32];
				int blend, views_ok;

				sc_warm = sc_seen >= SC_WARM;
				if (!sc_warm)
					sc_seen++;
				blend = sc_shadow_ok && sc_warm && t < 1.0f;
				if (blend && sc_cut())
				{
					pdc_patch_sc_counts[SC_N_CUTS]++;
					blend = 0;
				}
				/* the step before's view, for what the step sent */
				views_ok = sc_shadow_ok && sc_view_copy(views, sc_shadow);
				blend = sc_step_pass(blend, blend ? t : 1.0f);
				views_ok = views_ok && sc_view_copy(views + 16, sc_shadow);
				sc_sent_pass(blend, t, views_ok ? views : NULL);
				sc_ends_keep(desc);
				sc_undos = 0;
				pdc_patch_sc_counts[SC_N_STEPS]++;
				if (blend)
					pdc_patch_sc_counts[SC_N_BETWEEN]++;
			}
			else
			{
				sc_undraw();
				if (desc)
					sc_ends_back(desc);
			}
			sc_drawing = 1;
			sc_shown();
			break;
		}
		case 4: /* before the fade (a turn that does not step leaves it out) */
		{
			const u32 desc = sc_desc();

			if (!desc)
				break;
			if (sc_get(SC_FLAG) != 0)
				sc_fade_take(desc);
			else
				sc_fade_again(desc);
			break;
		}
		case 5: /* after it */
		{
			const u32 desc = sc_desc();

			if (desc)
				sc_fade_keep(desc);
			break;
		}
		case 3: /* after it */
			if (!sc_drawing)
				break;
			/* (what was put between two steps in the lists stays there
			 * until the lists are sent, at the end of the turn) */
			if (sc_blends)
				sc_unblend(sc_last);
			sc_drawing = 0;
			/* another picture of this step follows: what this one wrote
			 * of the game's own variables is taken back before it */
			if (!sc_last && sc_warm)
				sc_drawn_note();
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
	/* The game counts vertical blanks for what it times by them: its
	 * count goes up sixty times a second, as it does at its own rate.
	 * Gone up by one since the last blank, at a blank that is not a
	 * sixtieth's, it is put back by it; and the word after, which the
	 * game's handler has just made of it, is made of it again. */
	{
		u32 word = sc_get(SC_ACC);
		u32 acc  = ((word >> 8) & 0xFF) + 60;
		const int sixtieth = acc >= fps;
		u32 count = sc_get(SC_BLANKS);

		if (sixtieth)
			acc -= fps;
		if (acc >= fps)
			acc = 0;
		if (!sixtieth && (count & 0xFF) == (((word >> 16) + 1) & 0xFF))
		{
			if (sc_get(SC_BLANKS + 4) == (count ^ 1))
				sc_put(SC_BLANKS + 4, (count - 1) ^ 1);
			sc_put(SC_BLANKS, --count);
		}
		sc_put(SC_ACC, (word & 0xFFu) | acc << 8 | (count & 0xFF) << 16
				| (sc_get(SC_BLANKS + 4) & 0xFF) << 24);
	}
	/* a picture is never left standing changed over a vertical blank:
	 * what the game does at one finds the step's own state */
	sc_settle();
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

/* ---- the decoder ----
 *
 * The game's decoder of what it keeps packed (the program's own data,
 * CINIT.DAT's, the fighters' and the stages' parts in HUMAN.DAT and
 * STAGE.DAT): an LZ77 with no window of its own, which copies from what
 * it has written. 0x8C0EE76C, r4 the packed bytes, r5 where to; a flag
 * byte, its bits from the lowest up, ended by its highest 1: 1 a byte as
 * it is, 0 a copy of two bytes hhhhhooo oooooooo (length h, 0 for 32;
 * back o, 0 for 2048), from the bytes written. A flag byte of 0xFF is
 * seven bytes as they are, one of 0 the end. Returns (r0, and r5) the
 * bytes written rounded up to a word, r4 past the end; r1, r2, r3 and r7
 * as its last instructions left them, T set; r8 to r12 pushed and
 * popped (their words below r15). docs/patch-sc.md, "Code
 * Optimizations".
 *
 * With Code Optimizations its first instruction is a trap: the hook does
 * all of it at once, at the trap's cost, with the same reads and writes
 * in the same order (the packed and the unpacked may overlap) and leaves
 * every register and word as the routine does. Off, or for memory it
 * does not take (not main memory in P1 or P2), the trap runs the
 * instruction it stands for and the routine goes on. */
#define SC_LZ     0x8C0EE76Cu
#define SC_LZ_OWN 0x2F86u   /* mov.l r8,@-r15 */
/* main memory in P1 and P2, and far enough from the end of its area
 * for anything a decode can reach */
#define SC_LZ_TAKEN(a) (((a) & 0xDC000000u) == 0x8C000000u && ((a) & 0x03FFFFFFu) < 0x03000000u)

/* a byte of SH4 memory as mov.b loads it */
#define SC_SX8(b) ((u32)(int)(signed char)(b))

static void sc_lz_put32(u8 *p, u32 v)
{
	p[0] = (u8)v;
	p[1] = (u8)(v >> 8);
	p[2] = (u8)(v >> 16);
	p[3] = (u8)(v >> 24);
}

/* The routine, from its first instruction to its return */
static void sc_lz(Sh4Context *cpu)
{
	u8 *const ram = pdc_patch_ram(0x8C000000u);
	const u32 mask = RAM_SIZE - 1;
	const u32 first = cpu->r[5];
	u32 src = cpu->r[4], dst = cpu->r[5];
	u32 r1 = cpu->r[1], r2 = cpu->r[2], r3 = cpu->r[3];
	u32 sp = cpu->r[15], i;

	/* (its pushes) */
	for (i = 8; i <= 12; i++)
	{
		sp -= 4;
		sc_lz_put32(&ram[sp & mask], cpu->r[i]);
	}
	for (;;)
	{
		u32 f = ram[src++ & mask];

		if (f == 0xFF)
		{
			/* seven as they are: four read and written from the last,
			 * then three */
			u8 b[7];

			for (i = 0; i < 4; i++)
				b[i] = ram[(src + i) & mask];
			for (i = 4; i-- > 0;)
				ram[(dst + i) & mask] = b[i];
			for (i = 4; i < 7; i++)
				b[i] = ram[(src + i) & mask];
			for (i = 7; i-- > 4;)
				ram[(dst + i) & mask] = b[i];
			src += 7;
			dst += 7;
			r3 = SC_SX8(b[3]);
			r1 = SC_SX8(b[5]);
			r2 = SC_SX8(b[6]);
			continue;
		}
		if (f == 0)
			break;
		for (; f != 1; f >>= 1)
		{
			if (f & 1)
			{
				r1 = SC_SX8(ram[src++ & mask]);
				ram[dst++ & mask] = (u8)r1;
			}
			else
			{
				const u32 w = SC_SX8(ram[src & mask]) << 8 | ram[(src + 1) & mask];
				u32 n = (((w >> 11) - 1) & 31) + 1;

				src += 2;
				r3 = dst - ((((w - 1) & 0x7FFu)) + 1);
				do
				{
					r1 = SC_SX8(ram[r3++ & mask]);
					ram[dst++ & mask] = (u8)r1;
				} while (--n != 0);
			}
		}
	}
	cpu->r[0]  = ((dst - first + 3) >> 2) << 2;
	cpu->r[5]  = cpu->r[0];
	cpu->r[1]  = r1;
	cpu->r[2]  = r2;
	cpu->r[3]  = r3;
	cpu->r[4]  = src;
	cpu->r[7]  = 0;
	cpu->sr.T  = 1;
	cpu->pc    = cpu->pr;
}

/* ---- the models' geometry and the fighters' motion ----
 *
 * Every picture the game draws its models itself, on the SH4, before the
 * tile accelerator sees a vertex: a third of a fight's frame, and more
 * than half of what the SH4 does in it (docs/patch-sc.md, "Code
 * Optimizations"). A model is drawn by 0x8C03CEA0, which calls, for each
 * of its bones, the bone's matrix made into XMTRX (0x8C03C81C,
 * 0x8C03C7C0) and then:
 *
 * - 0x8C03C920, the bone's vertices: (x, y, z, w) by XMTRX into a table
 *   of 16 bytes a vertex, from the 12 bits of an index in the low half of
 *   the first one's w on; then, for the vertices two bones share, each
 *   one's own index and the bone's part added to what is there.
 * - 0x8C03C9EC, the light on them: each normal (with its weight) by a
 *   matrix of up to four lights, every part below 0 made 0, into another
 *   table, a byte of the normal's z kept in the first; a shared vertex's
 *   added to what is there as above.
 * - 0x8C03CA9C, once a model, the lights into colours: the four by a
 *   matrix of their colours (XMTRX, which it writes), each channel cut at
 *   255 and what is over made a highlight (its square times the vertex's
 *   byte), two packed words a vertex.
 * - 0x8C03C998, once a model, the vertices projected: x and y over z
 *   about (320, 240), 1/z kept; behind the eye, all three by infinity.
 * - 0x8C03CC1A, the strips: for each of the model's strips whose group
 *   is drawn, a vertex of 32 bytes for each entry of 8 (two indices of
 *   14 bits, one into each table above, the second's sign the strip's
 *   end, and the u and v packed as the high halves of two floats, or a
 *   float u plus an offset of the strip's), written to the store queues
 *   and sent to the accelerator one at a time.
 *
 * And the fighters' poses are kept packed (0x8C046D1C): for every eighth
 * frame of a motion, the pose in halfwords; for each frame after it, a
 * change for each halfword in a stream of bits, two bits saying how many
 * more (4, 8, 12 or 16) make the signed change, read through a function
 * of its own (0x8C046C5C), lowest bit first.
 *
 * With Code Optimizations each of those six has its first instruction a
 * trap, and the hook does all of it at once in C: the same reads and
 * writes in the same order, the same store queue words sent at the same
 * places, every register (the FPU's too), T, MACL, FPUL and the words
 * its pushes leave below r15 as the routine leaves them, and returns to
 * pr. The arithmetic is the core's own: FTRV's sums in doubles, a NaN
 * made the one NaN the core gives, FTRC's limits; nothing is kept on the
 * host. For anything else - memory that is not main memory in P1 or P2
 * (the strips: or the store queues with the MMU off), a count of 0, the
 * FPU not in single precision with single moves, a stream of strips that
 * does not end - it does the instruction the trap stands for and the
 * routine goes on, run by the SH4. */
#define SC_SKIN    0x8C03C920u
#define SC_PROJECT 0x8C03C998u
#define SC_LIGHT   0x8C03C9ECu
#define SC_COLOUR  0x8C03CA9Cu
#define SC_STRIPS  0x8C03CC1Au
#define SC_MOTION  0x8C046D1Cu
#define SC_BITS    0x8C046C5Cu  /* the motion's reader of bits (in SC_MOTION's work) */

/* the instructions the traps stand for */
#define SC_PUSH_R8  0x2F86u /* mov.l r8,@-r15 (SC_SKIN, SC_COLOUR) */
#define SC_PROJ_OWN 0xD008u /* mov.l @(0x8C03C9BC),r0 */
#define SC_LIGHT_OWN 0xD117u /* mov.l @(0x8C03CA4C),r1 */
#define SC_STRIPS_OWN 0x63F2u /* mov.l @r15,r3 */
#define SC_PUSH_R14 0x2FE6u /* mov.l r14,@-r15 (SC_MOTION) */

/* the most entries of 8 bytes, and strips, a stream may have: well over
 * any model's; past them it is left to the game */
#define SC_STRIPS_MAX 65536u

typedef struct sc_mem
{
	u8 *ram;                     /* main memory */
	u8 *sq;                      /* the store queues' 64 bytes */
	void (*send)(u32 address);   /* a pref of a store queue's address */
} sc_mem_t;

#define SC_RAM_MASK (RAM_SIZE - 1)
#define SC_IS_SQ(a) (((a) >> 26) == 0x38u)

static u32 sc_r8(const sc_mem_t *m, u32 a)  { return m->ram[a & SC_RAM_MASK]; }
static u32 sc_r16(const sc_mem_t *m, u32 a)
{
	const u8 *p = &m->ram[a & SC_RAM_MASK];
	return (u32)p[0] | (u32)p[1] << 8;
}
static u32 sc_r32(const sc_mem_t *m, u32 a)
{
	const u8 *p = &m->ram[a & SC_RAM_MASK];
	return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
}
static u8 *sc_wp(const sc_mem_t *m, u32 a)
{
	return SC_IS_SQ(a) ? &m->sq[a & 63u] : &m->ram[a & SC_RAM_MASK];
}
static void sc_w8(const sc_mem_t *m, u32 a, u32 v)  { *sc_wp(m, a) = (u8)v; }
static void sc_w16(const sc_mem_t *m, u32 a, u32 v)
{
	u8 *p = sc_wp(m, a);
	p[0] = (u8)v;
	p[1] = (u8)(v >> 8);
}
static void sc_w32(const sc_mem_t *m, u32 a, u32 v)
{
	u8 *p = sc_wp(m, a);
	p[0] = (u8)v;
	p[1] = (u8)(v >> 8);
	p[2] = (u8)(v >> 16);
	p[3] = (u8)(v >> 24);
}
/* pref: a store queue's address sends it; anything else nothing here */
static void sc_pref(const sc_mem_t *m, u32 a)
{
	if (SC_IS_SQ(a))
		m->send(a);
}

static float sc_f(u32 v)  { float f; memcpy(&f, &v, 4); return f; }
static u32 sc_u(float f)  { u32 v; memcpy(&v, &f, 4); return v; }
static float sc_rf(const sc_mem_t *m, u32 a) { return sc_f(sc_r32(m, a)); }
static void sc_wf(const sc_mem_t *m, u32 a, float f) { sc_w32(m, a, sc_u(f)); }

#define SC_SX8(b) ((u32)(int)(signed char)(b))
#define SC_SX16(h) ((u32)(int)(short)(h))

/* A NaN as the core leaves one (fixNaN(), hw/sh4/sh4_core.h) */
static float sc_nan(float f)
{
#ifdef STRICT_MODE
	if (f != f)
		f = sc_f(0x7FBFFFFFu);
#elif HOST_CPU != CPU_ARM && HOST_CPU != CPU_ARM64
	if (f != f)
		f = sc_f(0x7FC00000u);
#endif
	return f;
}

/* ftrv xmtrx,fv: the core's (shil_canonical.h), the sums in doubles */
static void sc_ftrv(const float *xf, float *v)
{
	const double v1 = (double)xf[0] * v[0] + (double)xf[4] * v[1]
		+ (double)xf[8] * v[2] + (double)xf[12] * v[3];
	const double v2 = (double)xf[1] * v[0] + (double)xf[5] * v[1]
		+ (double)xf[9] * v[2] + (double)xf[13] * v[3];
	const double v3 = (double)xf[2] * v[0] + (double)xf[6] * v[1]
		+ (double)xf[10] * v[2] + (double)xf[14] * v[3];
	const double v4 = (double)xf[3] * v[0] + (double)xf[7] * v[1]
		+ (double)xf[11] * v[2] + (double)xf[15] * v[3];

	v[0] = sc_nan((float)v1);
	v[1] = sc_nan((float)v2);
	v[2] = sc_nan((float)v3);
	v[3] = sc_nan((float)v4);
}

/* ftrc fr,fpul: the interpreter's, without its host's own conversion of
 * what does not fit (the largest or smallest by the sign, a NaN the
 * smallest) */
static u32 sc_ftrc(float f)
{
	if (f != f)
		return 0x80000000u;
	if (f >= 2147483648.0f)
		return 0x7FFFFFFFu;
	if (f <= -2147483648.0f)
		return 0x80000000u;
	return (u32)(s32)f;
}

/* shld and shad, as the interpreter has them */
static u32 sc_shld(u32 n, u32 m)
{
	if (!(m & 0x80000000u))
		return n << (m & 31u);
	if (!(m & 31u))
		return 0;
	return n >> ((~m & 31u) + 1);
}
static u32 sc_shad(u32 n, u32 m)
{
	if (!(m & 0x80000000u))
		return n << (m & 31u);
	if (!(m & 31u))
		return (u32)((s32)n >> 31);
	return (u32)((s32)n >> ((~m & 31u) + 1));
}

/* Main memory in P1 or P2, far from the end of its area, at a multiple of
 * align (a power of 2) */
static int sc_main(u32 a, u32 align)
{
	return SC_LZ_TAKEN(a) && !(a & (align - 1));
}

/* 0x8C03C920: r4 the table, r5 the bone's counts and vertices */
static int sc_skin(Sh4Context *c, const sc_mem_t *m)
{
	float *const fr = &c->xffr[16];
	const float *const xf = c->xffr;
	u32 r0 = c->r[0], r4 = c->r[4], r5 = c->r[5], r6, r7, sp = c->r[15];
	int t;

	if (!sc_main(r5, 4) || !sc_main(r4, 4) || !sc_main(sp - 4, 4))
		return 0;
	/* (its push, which the routine makes again if it is left to it) */
	sc_w32(m, sp - 4, c->r[8]);
	if (!sc_main(sc_r32(m, r5 + 4), 4))
		return 0;
	r6 = SC_SX16(sc_r16(m, r5));
	r7 = SC_SX16(sc_r16(m, r5 + 2));
	r5 = sc_r32(m, r5 + 4);
	if ((s32)r6 > 0)
	{
		r0 = (SC_SX16(sc_r16(m, r5 + 12)) << 4 & 0xFFF0u) + r4;
		do
		{
			fr[0] = sc_rf(m, r5);
			fr[1] = sc_rf(m, r5 + 4);
			fr[2] = sc_rf(m, r5 + 8);
			fr[3] = sc_rf(m, r5 + 12);
			r5 += 16;
			r0 += 12;
			sc_ftrv(xf, fr);
			if (!(r0 & 0x1Fu))
				sc_w32(m, r0, r0);  /* movca.l */
			t = --r6 == 0;
			sc_wf(m, r0 - 4, fr[2]);
			sc_wf(m, r0 - 8, fr[1]);
			sc_wf(m, r0 - 12, fr[0]);
			r0 += 4;
		} while (!t);
	}
	t = (s32)r7 > 0;
	if (t)
	{
		do
		{
			fr[0] = sc_rf(m, r5);
			fr[1] = sc_rf(m, r5 + 4);
			fr[2] = sc_rf(m, r5 + 8);
			r0 = sc_r32(m, r5 + 12);
			fr[3] = sc_f(r0);
			r5 += 16;
			r0 = (r0 << 4 & 0xFFF0u) + r4;
			sc_ftrv(xf, fr);
			fr[4] = sc_rf(m, r0);
			fr[5] = sc_rf(m, r0 + 4);
			fr[6] = sc_rf(m, r0 + 8);
			fr[0] = sc_nan(fr[0] + fr[4]);
			fr[1] = sc_nan(fr[1] + fr[5]);
			fr[2] = sc_nan(fr[2] + fr[6]);
			t = --r7 == 0;
			sc_wf(m, r0 + 8, fr[2]);
			sc_wf(m, r0 + 4, fr[1]);
			sc_wf(m, r0, fr[0]);
		} while (!t);
	}
	c->r[0] = r5;
	c->r[1] = 0xFFF0u;
	c->r[2] = 4;
	c->r[5] = r5;
	c->r[6] = r6;
	c->r[7] = r7;
	c->sr.T = (u32)t;
	return 1;
}

/* 0x8C03C998: r4 the table, r5 the count */
static int sc_proj(Sh4Context *c, const sc_mem_t *m)
{
	float *const fr = &c->xffr[16];
	u32 r4 = c->r[4], r5 = c->r[5];
	const u32 k = sc_r32(m, 0x8C03C9BCu);

	if (!r5 || r5 > 0x10000u || !sc_main(r4, 4) || !sc_main(k, 4))
		return 0;
	fr[4] = sc_rf(m, k);
	fr[5] = sc_rf(m, k + 4);
	fr[6] = sc_rf(m, k + 8);
	fr[7] = 0.0f;
	fr[0] = sc_rf(m, r4);
	r4 += 4;
	do
	{
		int t;

		fr[1] = sc_rf(m, r4);
		fr[2] = sc_rf(m, r4 + 4);
		r4 += 8;
		fr[3] = 1.0f;
		t = fr[2] > fr[7];
		fr[3] = sc_nan(fr[3] / fr[2]);
		if (t)
		{
			fr[8] = fr[3];
			fr[0] = sc_nan(fr[0] * fr[3]);
			fr[1] = sc_nan(fr[1] * fr[8]);
			fr[0] = sc_nan(fr[0] + fr[4]);
			fr[1] = sc_nan(fr[1] + fr[5]);
			sc_wf(m, r4 - 4, fr[3]);
		}
		else
		{
			fr[0] = sc_nan(fr[0] * fr[6]);
			fr[1] = sc_nan(fr[1] * fr[6]);
			sc_wf(m, r4 - 4, fr[6]);
		}
		sc_wf(m, r4 - 8, fr[1]);
		sc_wf(m, r4 - 12, fr[0]);
		r4 += 4;
		fr[0] = sc_rf(m, r4);
		r4 += 4;
	} while (--r5);
	c->r[0] = k + 12;
	c->r[4] = r4;
	c->r[5] = 0;
	c->sr.T = 1;
	return 1;
}

/* 0x8C03C9EC: r4 the table, r5 the normals, r6 their count */
static int sc_light(Sh4Context *c, const sc_mem_t *m)
{
	float *const fr = &c->xffr[16];
	const float *const xf = c->xffr;
	u32 r0 = c->r[0], r3 = c->r[3], r4 = c->r[4], r5 = c->r[5], r6 = c->r[6];
	u32 fpul = c->fpul;
	int t, a, b;

	if ((s32)r6 > 0 && (r6 > 0x10000u || !sc_main(r5, 4) || !sc_main(r4, 16)))
		return 0;
	if ((s32)r6 > 0)
	{
		r3 = (sc_r32(m, r5 + 12) << 4 & 0xFFF0u) + r4;
		fr[8] = 0.0f;
		fr[9] = 1.0f;
		for (;;)
		{
			fr[0] = sc_rf(m, r5);
			fr[1] = sc_rf(m, r5 + 4);
			fr[2] = sc_rf(m, r5 + 8);
			r0 = SC_SX16(sc_r16(m, r5 + 12));
			fr[3] = sc_rf(m, r5 + 12);
			r5 += 16;
			fpul = sc_u(fr[2]);
			if ((s32)r0 < 0)
				break;  /* to the shared vertices */
			sc_ftrv(xf, fr);
			if (!(r3 & 31u))
				sc_w32(m, r3, r0);  /* movca.l */
			r3 += 16;
			a = fr[8] > fr[0];
			b = fr[8] > fr[1];
			if (a) fr[0] = 0.0f;
			a = fr[8] > fr[2];
			if (b) fr[1] = 0.0f;
			b = fr[8] > fr[3];
			if (a) fr[2] = 0.0f;
			r0 = fpul;
			if (b) fr[3] = 0.0f;
			sc_wf(m, r3 - 4, fr[3]);
			sc_wf(m, r3 - 8, fr[2]);
			sc_wf(m, r3 - 12, fr[1]);
			sc_wf(m, r3 - 16, fr[0]);
			r3 -= 16;
			t = --r6 == 0;
			sc_w8(m, r3, r0);
			r3 += 16;
			if (t)
				goto done;
		}
		/* each vertex added to the one its index names */
		for (;;)
		{
			r0 = (r0 << 4 & 0xFFF0u) + r4;
			sc_ftrv(xf, fr);
			fr[4] = sc_rf(m, r0);
			fr[5] = sc_rf(m, r0 + 4);
			fr[6] = sc_rf(m, r0 + 8);
			fr[7] = sc_rf(m, r0 + 12);
			a = fr[8] > fr[0];
			b = fr[8] > fr[1];
			if (!a) fr[4] = sc_nan(fr[4] + fr[0]);
			a = fr[8] > fr[2];
			if (!b) fr[5] = sc_nan(fr[5] + fr[1]);
			b = fr[8] > fr[3];
			if (!a) fr[6] = sc_nan(fr[6] + fr[2]);
			r3 = fpul;
			if (!b) fr[7] = sc_nan(fr[7] + fr[3]);
			t = --r6 == 0;
			sc_wf(m, r0 + 12, fr[7]);
			sc_wf(m, r0 + 8, fr[6]);
			sc_wf(m, r0 + 4, fr[5]);
			sc_wf(m, r0, fr[4]);
			sc_w8(m, r0, r3);
			if (t)
				goto done;
			fr[0] = sc_rf(m, r5);
			fr[1] = sc_rf(m, r5 + 4);
			fr[2] = sc_rf(m, r5 + 8);
			r0 = SC_SX16(sc_r16(m, r5 + 12));
			fr[3] = sc_rf(m, r5 + 12);
			r5 += 16;
			fpul = sc_u(fr[2]);
		}
	}
	t = 0;
done:
	c->r[0] = r5;
	c->r[1] = 0xFFF0u;
	c->r[2] = 4;
	c->r[3] = r3;
	c->r[5] = r5;
	c->r[6] = r6;
	c->r[7] = 31;
	c->fpul = fpul;
	c->sr.T = (u32)t;
	return 1;
}

/* a channel of 0x8C03CA9C: the light's part made 0 to 255 and what is
 * over 255 a highlight (*over), MACL as its mulu.w leave it */
static u32 sc_channel(u32 v, u32 shine, u32 *over, u32 *macl)
{
	u32 h;

	if ((s32)v < 255)
		return v;
	h = v - 255;
	*macl = (h & 0xFFFFu) * (h & 0xFFFFu);
	h = *macl >> 8;
	*macl = (shine & 0xFFFFu) * (h & 0xFFFFu);
	h = *macl >> 8;
	*over = (s32)h < 255 ? h : 255;
	return 255;
}

/* 0x8C03CA9C: r4 the lights' table, r5 the count, r6 the colours */
static int sc_colours(Sh4Context *c, const sc_mem_t *m)
{
	float *const fr = &c->xffr[16];
	float *const xf = c->xffr;
	u32 r4 = c->r[4], r5 = c->r[5], r6 = c->r[6], sp = c->r[15], i;
	u32 r0, r1, r2, r3, r7, r8, r9, r10, r11, macl = c->mac.l;
	u32 base0, base1, base2;

	if (!r5 || r5 > 0x10000u || !sc_main(r4, 16) || !sc_main(r6, 4) || !sc_main(sp - 28, 4))
		return 0;
	for (i = 8; i <= 14; i++)
	{
		sp -= 4;
		sc_w32(m, sp, c->r[i]);
	}
	/* (frchg, the matrix into the bank that is XMTRX, frchg) */
	for (i = 0; i < 4; i++)
	{
		xf[i * 4 + 0] = sc_rf(m, r6);
		xf[i * 4 + 1] = sc_rf(m, r6 + 4);
		xf[i * 4 + 2] = sc_rf(m, r6 + 8);
		xf[i * 4 + 3] = 0.0f;
		r6 += 16;
	}
	c->old_fpscr = c->fpscr;
	r0 = sc_r32(m, r6);
	base0 = sc_r32(m, r6 + 4);
	base1 = sc_r32(m, r6 + 8);
	base2 = sc_r32(m, r6 + 12);
	r3 = r0 & 0xFF000000u;
	r11 = r0 << 8 & 0xFF000000u;
	do
	{
		fr[0] = sc_rf(m, r4);
		fr[1] = sc_rf(m, r4 + 4);
		fr[2] = sc_rf(m, r4 + 8);
		fr[3] = sc_rf(m, r4 + 12);
		r8 = r9 = r10 = 0;
		sc_ftrv(xf, fr);
		r7 = sc_r8(m, r4);
		r0 = sc_ftrc(fr[0]);
		r1 = sc_ftrc(fr[1]);
		r2 = sc_ftrc(fr[2]);
		c->fpul = r2;
		r0 = sc_channel(r0 + base0, r7, &r8, &macl);
		r1 = sc_channel(r1 + base1, r7, &r9, &macl);
		r2 = sc_channel(r2 + base2, r7, &r10, &macl);
		r2 |= r0 << 16 | r1 << 8 | r3;
		sc_w32(m, r4, r2);
		r10 |= r8 << 16 | r9 << 8 | r11;
		sc_w32(m, r4 + 4, r10);
		r4 += 16;
	} while (--r5);
	c->r[0] = r0 << 16;
	c->r[1] = r1 << 8;
	c->r[2] = r2;
	c->r[3] = r3;
	c->r[4] = r4;
	c->r[5] = 0;
	c->r[6] = 0xFF;
	c->r[7] = r7;
	c->mac.l = macl;
	c->sr.T = 1;
	return 1;
}

/* How many vertices 0x8C03CC1A's stream at p sends (the strips' ends
 * too), 0 if it reaches past main memory or runs on past SC_STRIPS_MAX */
static u32 sc_strips_count(const sc_mem_t *m, u32 p, u32 groups)
{
	u32 n = 0;

	for (;;)
	{
		if (!sc_main(p, 4))
			return 0;
		if (!(groups & sc_shld(1, SC_SX8(sc_r8(m, p + 2)))))
			p += 4 + (SC_SX8(sc_r8(m, p + 3)) << 3);
		else
			for (p += 4;; p += 8)
			{
				if (++n > SC_STRIPS_MAX || !sc_main(p, 4))
					return 0;
				if (sc_r16(m, p + 2) & 0x8000u)
				{
					p += 8;
					break;
				}
			}
		if (++n > SC_STRIPS_MAX || !sc_main(p, 4))
			return 0;
		if ((s32)SC_SX8(sc_r8(m, p + 3)) <= 0)
			return n;
	}
}

/* 0x8C03CC1A: r4 the store queue to write, r5 where the stream's place
 * is kept, r6 the two tables, r7 the offsets of u and v (+ 8), the
 * groups to draw on the stack */
static int sc_strips(Sh4Context *c, const sc_mem_t *m)
{
	float *const fr = &c->xffr[16];
	u32 r0, r1, r2, r3, r4 = c->r[4], r5, r6, r7 = c->r[7] - 8, r8 = 0, r10;
	u32 r12, r13, sp = c->r[15], i, n;
	int k;

	if (!m->sq || !SC_IS_SQ(r4) || (r4 & 31u) || !sc_main(sp - 28, 4) || !sc_main(c->r[5], 4)
			|| !sc_main(c->r[6], 4) || !sc_main(r7, 4))
		return 0;
	r3 = sc_r32(m, sp);
	/* (its pushes, which the routine makes again if it is left to it) */
	for (i = 8; i <= 14; i++)
	{
		sp -= 4;
		sc_w32(m, sp, c->r[i]);
	}
	r5 = sc_r32(m, c->r[5]);
	r6 = sc_r32(m, c->r[6]);
	r10 = sc_r32(m, c->r[6] + 4);
	n = sc_strips_count(m, r5, r3);
	if (!n || !sc_main(r6, 16) || !sc_main(r10, 16)
			|| (r4 & 0x03FFFFFFu) + 32u * (n + 1) > 0x04000000u)
		return 0;
	fr[8] = sc_rf(m, 0x8C03CD10u);
	fr[9] = sc_rf(m, 0x8C03CD14u);
	for (;;)
	{
		sc_wf(m, r4, fr[8]);
		sc_wf(m, r4 + 32, fr[8]);
		r2 = SC_SX8(sc_r8(m, r5));
		r8 = SC_SX8(sc_r8(m, r5 + 1));
		r1 = SC_SX8(sc_r8(m, r5 + 2));
		r0 = SC_SX8(sc_r8(m, r5 + 3));
		r5 += 4;
		r2 = sc_shld(1, r1);
		if (!(r3 & r2))
			r5 += r0 << 3;
		else if ((s32)r8 <= 0)
		{
			for (;;)
			{
				r0 = SC_SX16(sc_r16(m, r5));
				r1 = SC_SX16(sc_r16(m, r5 + 2));
				r2 = sc_r32(m, r5 + 4);
				r5 += 8;
				k = (s32)r1 >= 0;
				r0 = ((r0 & 0x3FFFu) << 4) + r6;
				r1 = ((r1 & 0x3FFFu) << 4) + r10;
				r12 = sc_r32(m, r0);
				r13 = sc_r32(m, r0 + 4);
				r0 = sc_r32(m, r0 + 8);
				sc_w32(m, r4 + 4, r12);
				sc_w32(m, r4 + 8, r13);
				sc_w32(m, r4 + 12, r0);
				r12 = sc_r32(m, r1);
				r13 = sc_r32(m, r1 + 4);
				sc_w32(m, r4 + 16, r2);
				sc_w32(m, r4 + 24, r12);
				sc_w32(m, r4 + 28, r13);
				r2 <<= 16;
				sc_w32(m, r4 + 20, r2);
				if (!k)
					break;
				sc_pref(m, r4);
				r4 += 32;
			}
		}
		else
		{
			r8 = (r8 << 3) + r7;
			fr[2] = sc_rf(m, r8);
			fr[3] = sc_rf(m, r8 + 4);
			r8 += 8;
			for (;;)
			{
				r0 = SC_SX16(sc_r16(m, r5));
				r1 = SC_SX16(sc_r16(m, r5 + 2));
				r2 = sc_r32(m, r5 + 4);
				fr[0] = sc_f(r2);
				r5 += 8;
				r2 <<= 16;
				k = (s32)r1 >= 0;
				c->fpul = r2;
				r0 = ((r0 & 0x3FFFu) << 4) + r6;
				r1 = ((r1 & 0x3FFFu) << 4) + r10;
				r12 = sc_r32(m, r0);
				r13 = sc_r32(m, r0 + 4);
				r0 = sc_r32(m, r0 + 8);
				sc_w32(m, r4 + 4, r12);
				sc_w32(m, r4 + 8, r13);
				sc_w32(m, r4 + 12, r0);
				r12 = sc_r32(m, r1);
				r13 = sc_r32(m, r1 + 4);
				sc_w32(m, r4 + 24, r12);
				sc_w32(m, r4 + 28, r13);
				fr[1] = sc_f(r2);
				fr[0] = sc_nan(fr[0] + fr[2]);
				fr[1] = sc_nan(fr[1] + fr[3]);
				r0 = 16;
				sc_wf(m, r4 + 16, fr[0]);
				r0 = 20;
				sc_wf(m, r4 + 20, fr[1]);
				if (!k)
					break;
				sc_pref(m, r4);
				r4 += 32;
			}
		}
		/* the strip's end */
		r0 = SC_SX8(sc_r8(m, r5 + 3));
		sc_wf(m, r4, fr[9]);
		k = (s32)r0 > 0;
		sc_pref(m, r4);
		r4 += 32;
		if (!k)
			break;
	}
	r5 += 4;
	sc_w32(m, c->r[5], r5);
	c->r[0] = r4;
	c->r[1] = r1;
	c->r[2] = r2;
	c->r[3] = r3;
	c->r[4] = r4;
	c->r[5] = r5;
	c->r[6] = r6;
	c->r[7] = r7;
	c->sr.T = 0;
	return 1;
}

/* 0x8C046C5C, the motion's reader of bits, as 0x8C046D1C calls it (bsr):
 * r4 its state (the bit, then the byte's address), r5 how many; r0 the
 * bits read, lowest first, as a signed number of that many. s[] the
 * registers (r0 to r14) as it leaves them, its pushes below sp. */
static void sc_bits(const sc_mem_t *m, u32 *s, u32 sp, int *t)
{
	u32 r0, r1 = s[1], r2 = s[2], r3, r4 = s[4], r6, r7, r13, r14;

	sc_w32(m, sp - 4, s[14]);
	sc_w32(m, sp - 8, s[13]);
	sc_w32(m, sp - 12, s[12]);
	sc_w32(m, sp - 16, s[11]);
	sc_w32(m, sp - 20, s[9]);
	r0 = s[5];
	r7 = 0;
	r14 = 0;
	r6 = SC_SX8(sc_r8(m, sc_r32(m, r4 + 4)));
	r13 = sc_r32(m, r4);
	*t = (s32)r0 > 0;
	while (*t)
	{
		r2 = 8 - r13;
		if ((s32)r2 >= (s32)r0)
		{
			r2 = sc_shld(r6 & 0xFFu, 0u - r13);
			r3 = sc_r8(m, r0 + 0x8C1194E9u) & r2;
			r1 = 0u - r13;
			r13 += r0;
			r14 |= sc_shad(r3, r7);
			r7 += r0;
			if ((s32)r13 >= 8)
			{
				r2 = sc_r32(m, r4 + 4) + 1;
				r13 = 0;
				sc_w32(m, r4 + 4, r2);
			}
			r0 = 0;
		}
		else
		{
			r3 = 0u - r13;
			r1 = 8 - r13;
			r14 |= sc_shad(sc_shld(r6 & 0xFFu, r3), r7);
			r6 = sc_r32(m, r4 + 4) + 1;
			r13 = 0;
			sc_w32(m, r4 + 4, r6);
			r0 -= r1;
			r6 = SC_SX8(sc_r8(m, r6));
			r7 += r1;
		}
		*t = (s32)r0 > 0;
	}
	sc_w32(m, r4, r13);
	r4 = 32 - r7;
	r14 = sc_shad(r14, r4);
	r3 = 0u - r4;
	r4 = sc_shad(r14, r3);
	s[0] = r4;
	s[1] = r1;
	s[2] = r2;
	s[3] = r3;
	s[4] = r4;
	s[6] = r6;
	s[7] = r7;
}

/* 0x8C046D1C: r4 the motion, r5 which of its parts, r6 the pose to write
 * (0: the one 0x8C266C5C names), fr4 the frame */
static int sc_motion(Sh4Context *c, const sc_mem_t *m)
{
	const float *const fr = &c->xffr[16];
	u32 s[16], sp = c->r[15], at, key, pose, frame, data, i;
	int t;

	memcpy(s, c->r, sizeof(s));
	if (!sc_main(sp - 64, 4))
		return 0;
	/* (its pushes, which the routine makes again if it is left to it) */
	for (i = 14; i >= 8; i--)
		sc_w32(m, sp - 4 * (15 - i), s[i]);
	sc_w32(m, sp - 32, c->pr);
	at = s[4] + 12 + (s[5] << 2);
	if (!sc_main(at, 4))
		return 0;
	key = sc_r32(m, at);
	pose = s[6] ? s[6] : sc_r32(m, sc_r32(m, 0x8C046E00u));
	frame = sc_ftrc(fr[4]);
	data = key + 14 + (u32)((s32)((s32)frame < 0 ? frame + 7 : frame) >> 3)
		* ((sc_r16(m, key + 2) & 0xFFFFu) + (sc_r16(m, key + 4) & 0xFFFFu));
	if (!sc_main(key, 2) || !sc_main(pose, 2) || !sc_main(data, 2))
		return 0;
	sp -= 40;
	c->fpul = frame;
	t = s[6] == 0;
	s[11] = frame;
	s[13] = s[6];
	if (t)
	{
		s[3] = sc_r32(m, 0x8C046E00u);
		s[6] = sc_r32(m, s[3]);
		s[13] = s[6];
	}
	s[2] = s[4] + 12;
	s[5] = (s[5] << 2) + s[2];
	s[2] = s[11];
	s[4] = sc_r32(m, s[5]);
	s[0] = SC_SX16(sc_r16(m, s[4] + 2));
	s[5] = s[4] + 14;
	s[7] = s[0];
	s[0] = SC_SX16(sc_r16(m, s[4] + 4));
	s[9] = (s[7] & 0xFFFFu) >> 1;
	s[3] = s[7] & 0xFFFFu;
	s[0] &= 0xFFFFu;
	s[4] = s[3] + s[0];
	if ((s32)s[2] < 0)
		s[2] += 7;
	s[2] = (u32)((s32)s[2] >> 3);
	s[0] = s[11];
	c->mac.l = s[4] * s[2];
	s[2] = c->mac.l;
	s[5] += s[2];
	if ((s32)s[0] >= 0)
		s[0] &= 7u;
	else
		s[0] = ~((~s[0] + 1) & 7u) + 1;
	s[4] = s[9];
	s[11] = s[0];
	/* the key's pose */
	while ((s32)s[4] > 0)
	{
		s[3] = SC_SX16(sc_r16(m, s[5]));
		s[5] += 2;
		s[4]--;
		sc_w16(m, s[6], s[3]);
		s[6] += 2;
	}
	s[3] = 0;
	s[4] = sp;
	sc_w32(m, sp, 0);
	sc_w32(m, sp + 4, s[5]);
	s[10] = 3;
	/* the frames after it, a change for each halfword */
	for (;;)
	{
		t = (s32)s[11] > 0;
		s[11]--;
		if (!t)
			break;
		s[14] = s[9];
		s[8] = s[13];
		while ((s32)s[14] > 0)
		{
			s[5] = 2;
			s[4] = sp;
			sc_bits(m, s, sp, &t);
			s[12] = s[0] & s[10];
			s[5] = (s[12] + 1) << 2;
			sp -= 4;
			sc_w32(m, sp, s[8]);
			s[8] += 2;
			s[4] = sp + 4;
			sc_bits(m, s, sp, &t);
			s[2] = sc_r32(m, sp);
			sp += 4;
			s[14]--;
			s[3] = SC_SX16(sc_r16(m, s[2])) + s[0];
			sc_w16(m, s[2], s[3]);
		}
	}
	c->r[0] = s[13];
	for (i = 1; i <= 7; i++)
		c->r[i] = s[i];
	c->sr.T = 0;
	return 1;
}


/* The code table */
static const pdc_patch_write_t sc_code_off[] =
{
	{SC_LZ, SC_LZ_OWN, 16}, {SC_PROJECT, SC_PROJ_OWN, 16}, {SC_STRIPS, SC_STRIPS_OWN, 16},
	{SC_MOTION, SC_PUSH_R14, 16},
	{SC_SKIN, SC_PUSH_R8, 16}, {SC_LIGHT, SC_LIGHT_OWN, 16}, {SC_COLOUR, SC_PUSH_R8, 16}
};
static const pdc_patch_write_t sc_code_on[] =
{
	{SC_LZ, PDC_PATCH_TRAP, 16}, {SC_PROJECT, PDC_PATCH_TRAP, 16}, {SC_STRIPS, PDC_PATCH_TRAP, 16},
	{SC_MOTION, PDC_PATCH_TRAP, 16},
	{SC_SKIN, PDC_PATCH_TRAP, 16}, {SC_LIGHT, PDC_PATCH_TRAP, 16}, {SC_COLOUR, PDC_PATCH_TRAP, 16}
};

static const pdc_patch_write_t *code(int on, size_t *count)
{
	*count = sizeof(sc_code_on) / sizeof(sc_code_on[0]);
	return on ? sc_code_on : sc_code_off;
}

/* ---- Fast I/O Enhancements: a load done at once, from the image ----
 *
 * Everything the game reads but its music goes through one routine of
 * its own, 0x8C0AC9BE (r4 a file of the file system's, open; r5 where in
 * it, in bytes; r6 where to; r7 how many bytes; on the stack a counter
 * and flags): it cuts the read into up to three pieces - the rest of a
 * sector begun, read into a buffer of one sector (the word at
 * 0x8C2909A4 names it) and copied from there, whole sectors straight to
 * where they go, and the part of a last sector through the buffer again
 * - and puts each in a queue (0x8C0ACBC0; two queues of 64, named at
 * 0x8C27D978 and 0x8C27D97C) that the drive's interrupts empty, a piece
 * at a time, a seek and a read each (0x8C0ACD00). The music's stream
 * puts its own pieces in the same queue, and while it plays the others
 * wait their turn, a few sectors between two of the music's. When the
 * last piece is read the counter is made one more, which is what the
 * callers wait for (docs/patch-sc.md, "Fast I/O Enhancements").
 *
 * With the option its first instruction is a trap, and the hook does the
 * whole read inside the call: the same pieces in the same order, each
 * one copy from the image (pdc_patch_fast_io_read()), the buffer left
 * holding what the drive would have left in it, the counter made one
 * more, the queue's and the file's words as the last piece leaves them.
 * Nothing is in flight when it returns, so no state holds half a read.
 * The music's pieces (flag 2, queued by the stream itself) are the
 * drive's as ever.
 *
 * The game's own routine runs instead - the trap doing the instruction
 * it stands for - with the option off, with a real disc, and for any
 * read the hook does not know all about: a file that is not open or not
 * one of the disc's, a read past its end, memory that is not main
 * memory, flags of any kind, a counter asking for a seek alone
 * (negative), a piece of the
 * game's own still in a queue (a state saved in the middle of a load
 * with the option off: that load ends as it began, and the next is the
 * hook's). */
#define SC_FIO          0x8C0AC9BEu
#define SC_FIO_OWN      0x2FE6u       /* mov.l r14,@-r15 */
#define SC_FIO_BASE     0x8C27D90Cu   /* the read layer's words */
#define SC_FIO_BOUNCE   0x8C2909A4u   /* names the buffer of one sector */
#define SC_FIO_QUEUE    0xA1Cu        /* a queue's size */
#define SC_FIO_SPARE    0x8C1F6488u   /* the counter of a piece moved on that has none */
/* main memory in P1 and P2, n bytes of it */
#define SC_FIO_RAM(a, n) (((a) & 0xDF000000u) == 0x8C000000u && (u32)(n) <= 0x01000000u \
		&& ((a) & 0x00FFFFFFu) + (u32)(n) <= 0x01000000u)

static u32 sc_fio_r32(u32 a)
{
	const u8 *b = pdc_patch_ram(a);

	return (u32)b[0] | (u32)b[1] << 8 | (u32)b[2] << 16 | (u32)b[3] << 24;
}

static void sc_fio_w32(u32 a, u32 v)
{
	u8 *b = pdc_patch_ram(a);

	b[0] = (u8)v;
	b[1] = (u8)(v >> 8);
	b[2] = (u8)(v >> 16);
	b[3] = (u8)(v >> 24);
}

/* whether a queue holds a piece that is not the music's */
static int sc_fio_queued(u32 q)
{
	unsigned i;

	if (!SC_FIO_RAM(q, SC_FIO_QUEUE))
		return 1;
	for (i = 0; i < 64; i++)
		if (sc_fio_r32(q + 20 + i * 40) && !(sc_fio_r32(q + 20 + i * 40 + 24) & 2))
			return 1;
	return 0;
}

static int sc_fio(Sh4Context *c)
{
	u32 file = c->r[4], at = c->r[5], to = c->r[6], bytes = c->r[7];
	u32 counter, flags, fad, sectors, buffer, served, head, whole, tail, sector, end, v;
	u32 turn = 0, last, others;
	const pdc_patch_file_t *f;
	size_t n;

	if (!pdc_patch_fast_io() || !SC_FIO_RAM(c->r[15], 8))
		return 0;
	counter = sc_fio_r32(c->r[15]);
	flags   = sc_fio_r32(c->r[15] + 4);
	if (flags || !SC_FIO_RAM(file, 84) || !(sc_fio_r32(file + 76) & 0xFFFFu))
		return 0;
	if ((s32)bytes <= 0 || (s32)at < 0 || !SC_FIO_RAM(to, bytes))
		return 0;
	if (counter && (!SC_FIO_RAM(counter, 4) || (s32)sc_fio_r32(counter) < 0))
		return 0;
	/* the file as the file system has it open, and as the disc has it */
	fad     = sc_fio_r32(file + 8);
	sectors = sc_fio_r32(file + 16);
	f       = pdc_patch_disc_at(fad);
	if (!f || f->dir || f->fad != fad || sectors != (f->size + 0x7FFu) >> 11
			|| ((at + bytes + 0x7FFu) >> 11) > sectors)
		return 0;
	n = strlen(f->name);
	if (n > 4 && f->name[n - 4] == '.' && f->name[n - 3] == 'P' && f->name[n - 2] >= '0' && f->name[n - 2] <= '9')
		return 0;   /* the music's (.P04, .P08, .P16) */
	head = at & 0x7FFu;
	if (head)
		head = bytes > 0x800u ? 0x800u - head : bytes;
	tail   = (bytes - head) & 0x7FFu;
	whole  = bytes - head - tail;
	buffer = sc_fio_r32(SC_FIO_BOUNCE);
	if ((head || tail) && !SC_FIO_RAM(buffer, 0x800u + 0x800u))
		return 0;
	served = sc_fio_r32(SC_FIO_BASE + 108);
	if (sc_fio_queued(served) || sc_fio_queued(sc_fio_r32(SC_FIO_BASE + 112)))
		return 0;
	/* (while the music plays: how many sectors of a waiting piece go on
	 * between two of the music's) */
	v = sc_fio_r32(SC_FIO_BASE + 104);
	if (v != 0xFFFFFFFFu)
	{
		if ((s32)v < 0x800 || (v & 0x7FFu))
			return 0;
		turn = v >> 11;
	}

	sector = at >> 11;
	end    = sector;
	if (head)
	{
		/* (as the game's: the sector into its buffer, the bytes from
		 * there; a read of less than a sector that runs past the
		 * sector's end takes what the buffer's memory has after it) */
		if (!pdc_patch_fast_io_read(buffer, fad + sector, 0, 0x800u))
			return 0;
		memmove(pdc_patch_ram(to), pdc_patch_ram(buffer + (at & 0x7FFu)), head);
		to  += head;
		end  = sector + 1;
		if (bytes > 0x800u)
			sector++;
	}
	if (whole)
	{
		if (!pdc_patch_fast_io_read(to, fad + sector, 0, whole))
			return 0;
		to     += whole;
		sector += whole >> 11;
		end     = sector;
	}
	if (tail)
	{
		if (!pdc_patch_fast_io_read(buffer, fad + sector, 0, 0x800u))
			return 0;
		memmove(pdc_patch_ram(to), pdc_patch_ram(buffer), tail);
		to  += tail;
		end  = sector + 1;
	}
	/* what the routine and the last piece's end leave: the read's size
	 * in bytes and in sectors, the file read up to there, the counter,
	 * and whether the queue's next read seeks first. The counter is
	 * made one more when the last piece is read. While the music plays
	 * a piece waits and is moved on some sectors at a time, each lot
	 * counted: the last piece's in the counter, the others' (and the
	 * last's, without a counter) in a word of the game's own for it. */
	sc_fio_w32(SC_FIO_BASE + 4, bytes);
	v = head ? ((bytes - head + 0x7FFu) >> 11) + ((head + 0x7FFu) >> 11) : (bytes + 0x7FFu) >> 11;
	sc_fio_w32(SC_FIO_BASE + 8, v);
	sc_fio_w32(SC_FIO_BASE + 12, v << 11);
	sc_fio_w32(file + 20, end);
	v      = turn ? ((whole >> 11) + turn - 1) / turn : (whole ? 1u : 0u);
	last   = tail ? 1 : whole ? v : 1;
	others = (head && (whole || tail) ? 1u : 0u) + (whole && tail ? v : 0u);
	if (counter)
		sc_fio_w32(counter, sc_fio_r32(counter) + last);
	else
		others += last;
	if (turn)
		sc_fio_w32(SC_FIO_SPARE, sc_fio_r32(SC_FIO_SPARE) + others);
	sc_fio_w32(served + 0xA14u, (counter || turn) ? 1 : 0);
	c->r[0] = to;
	c->pc   = c->pr;
	return 1;
}

/* The screen before a fight ("VS", scene 17; its routine 0x8C039EE0, run
 * once a turn) goes by the scene's count of turns (0x8C24A588): it
 * stands still for 42 turns, then readies the load at 42, loads the
 * first fighter at 44, the second at 46 and the stage at 48, starts the
 * music at 50 and goes to the fight at 52, each of those in the turn
 * that finds the count there. Those 42 turns are a wait and nothing
 * else: nothing is played (the screen is silent) and nothing moves but
 * the background's scroll. With the option the routine's first
 * instruction is a trap too, and a count from 2 to 40 is made 42, or 41
 * if it is odd: the load begins in the screen's third turn, 40 turns
 * sooner (always an even number: which of a fighter's two copies of its
 * pose a step writes goes by the count of turns, and stays the game's).
 * The game's own numbers stay where they are, so a state saved on this
 * screen at either setting goes on at the other: a count the wait had
 * reached is moved on, a count past it is the game's own. */
#define SC_VS          0x8C039EE0u
#define SC_VS_OWN      0x2FE6u       /* mov.l r14,@-r15 */
#define SC_VS_TURNS    0x8C24A588u   /* the scene's turns */

static void sc_vs(void)
{
	const u32 turns = sc_fio_r32(SC_VS_TURNS);

	if (pdc_patch_fast_io() && turns >= 2 && turns <= 40)
		sc_fio_w32(SC_VS_TURNS, 42u - (turns & 1u));
}

static const pdc_patch_write_t sc_fast_off[] = { {SC_FIO, SC_FIO_OWN, 16}, {SC_VS, SC_VS_OWN, 16} };
static const pdc_patch_write_t sc_fast_on[]  = { {SC_FIO, PDC_PATCH_TRAP, 16}, {SC_VS, PDC_PATCH_TRAP, 16} };

static const pdc_patch_write_t *fast_io(unsigned value, size_t *count)
{
	if (value > 1)
	{
		*count = 0;
		return NULL;
	}
	*count = sizeof(sc_fast_on) / sizeof(sc_fast_on[0]);
	return value ? sc_fast_on : sc_fast_off;
}

/* The instruction a trap stands for, and the routine on from it */
static void sc_own(u32 pc, Sh4Context *cpu)
{
	switch (pc)
	{
		case SC_PROJECT:
			cpu->r[0] = ReadMem32_nommu(0x8C03C9BCu);
			break;
		case SC_LIGHT:
			cpu->r[1] = ReadMem32_nommu(0x8C03CA4Cu);
			break;
		case SC_STRIPS:
			cpu->r[3] = ReadMem32_nommu(cpu->r[15]);
			break;
		case SC_MOTION:
			cpu->r[15] -= 4;
			WriteMem32_nommu(cpu->r[15], cpu->r[14]);
			break;
		default:    /* mov.l r8,@-r15 */
			cpu->r[15] -= 4;
			WriteMem32_nommu(cpu->r[15], cpu->r[8]);
			break;
	}
	cpu->pc = pc + 2;
}

static int sc_trap(unsigned fps, u32 pc, Sh4Context *cpu)
{
	sc_mem_t m;
	int done = 0;

	(void)fps;
	if (pc == SC_FIO || pc == SC_VS)
	{
		if (pc == SC_VS)
			sc_vs();
		if (pc == SC_VS || !sc_fio(cpu))
		{
			cpu->r[15] -= 4;
			WriteMem32_nommu(cpu->r[15], cpu->r[14]);
			cpu->pc = pc + 2;
		}
		return 1;
	}
	if (pc != SC_LZ && pc != SC_PROJECT && pc != SC_STRIPS && pc != SC_MOTION
			&& pc != SC_SKIN && pc != SC_LIGHT && pc != SC_COLOUR)
		return 0;
	if (pdc_patch_manager_code() && !cpu->fpscr.PR && !cpu->fpscr.SZ)
	{
		m.ram  = pdc_patch_ram(0x8C000000u);
		m.sq   = pdc_patch_sq ? pdc_patch_sq() : NULL;
		m.send = pdc_patch_sq_send;
		switch (pc)
		{
			case SC_LZ:
				if (SC_LZ_TAKEN(cpu->r[4]) && SC_LZ_TAKEN(cpu->r[5]) && SC_LZ_TAKEN(cpu->r[15] - 20))
				{
					sc_lz(cpu);
					return 1;
				}
				break;
			case SC_PROJECT: done = sc_proj(cpu, &m); break;
			case SC_STRIPS:  done = sc_strips(cpu, &m);  break;
			case SC_MOTION:  done = sc_motion(cpu, &m);  break;
			case SC_SKIN:    done = sc_skin(cpu, &m);    break;
			case SC_LIGHT:   done = sc_light(cpu, &m);   break;
			case SC_COLOUR:  done = sc_colours(cpu, &m);  break;
		}
		if (done)
		{
			cpu->pc = cpu->pr;
			return 1;
		}
	}
	sc_own(pc, cpu);
	return 1;
}

static unsigned cpu_percent(unsigned fps)
{
	return fps > 60 ? fps * 100 / 60 : 100;
}

/* ---- Widescreen: the game's view as wide as the picture ----
 *
 * The core's widescreen draws the game's 640x480 in the middle of a
 * wider picture (16:9, 21:9 or 32:9), and what the game draws past its
 * sides shows there: the 3D is the game's own projection, seen wider.
 * What the table writes (docs/patch-sc.md, "Widescreen"):
 *
 * - The models' cull (0x8C03A9CC, which projects a model's vertices and
 *   counts those less than 320 from the middle of the screen, for nine
 *   callers that leave the model out at 0): its 320 is the middle and
 *   the limit at once. The function is written again in its place with
 *   the limit apart, in fr11 from a fourth word of its table, and without
 *   the cache's allocate (movca.l) that took the room.
 * - The sprites' limits: the scenery far off left out past -100 and 740
 *   (0x8C070476), the sprites of 0x8C070778 past -80 and 720, the sparks
 *   of 0x8C08D90E past -100 and 740 (its -100 is the top's as well).
 * - The fade (0x8C02014C), a rectangle 0, 0, 640, 480 at 0x8C020388: its
 *   corner and size from a table of its own, in the padding after the
 *   function (0x8C020408), as wide as the picture.
 * - Every rectangle of colour the game draws as wide as its screen
 *   (0x8C0632BE, w of 639 or more: the options' green and help band, the
 *   character select's band, the band behind NEW CHALLENGER!!, the grounds
 *   of the opening): as wide as the picture, by a routine in the padding
 *   the function is sent to. The black bars of a scene shown as a film
 *   (0x8C126970, 0x8C126984, drawn by 0x8C0631D0) have their left and width
 *   written. The menus that draw a picture or a pattern of tiles in 4:3
 *   are left in 4:3.
 *
 * Each limit is as far from the middle (320) as it was, times the
 * picture's width in widths of 4:3 (4/3, 7/4, 8/3); each rectangle a
 * unit past the picture's sides. */
#define SC_WIDE_SHAPES 3u

typedef struct sc_wide_word
{
	u32 address;
	u32 own;                    /* the game's word */
	u32 wide[SC_WIDE_SHAPES];   /* at 16:9, 21:9, 32:9 */
} sc_wide_word_t;

static const sc_wide_word_t sc_wide_words[] =
{
	/* the models' cull, 0x8C03A9CC:
	 *   cmp/pl r6; bf ret; mova table,r0; fldi0 fr7
	 *   fmov @r0+,fr8 (320); fr9 (240); fr10 (inf); fr11 (the limit)
	 *   mov #0,r2; mov #0,r7
	 * loop:
	 *   fmov @r5+,fr0; fr1; fr2; fldi1 fr3; mov.l @r5+,r3; ftrv xmtrx,fv0
	 *   fldi1 fr6; mov.l r3,@(12,r4); fcmp/gt fr7,fr2; fdiv fr2,fr6
	 *   bf.s behind; add #12,r4
	 *   fmul fr6,fr0; fmul fr6,fr1; fmul fr4,fr6; fmov fr0,fr3; fabs fr3
	 *   fadd fr8,fr0; fcmp/gt fr3,fr11; fadd fr9,fr1; addc r2,r7
	 *   fmov fr6,@-r4; fmov fr1,@-r4; fmov fr0,@-r4
	 * next:
	 *   dt r6; bf.s loop; add #16,r4
	 * ret:
	 *   rts; mov r7,r0
	 * behind:
	 *   fmul fr10,fr0; fmul fr10,fr1; fmov fr10,@-r4; fmov fr1,@-r4
	 *   bra next; fmov fr0,@-r4; nop
	 * table: 320, 240, inf, the limit (426.67, 560, 853.33) */
	{ 0x8C03A9CCu, 0x8B254615u, { 0x8B224615u, 0x8B224615u, 0x8B224615u } },
	{ 0x8C03A9D0u, 0xF78DD013u, { 0xF78DC715u, 0xF78DC715u, 0xF78DC715u } },
	{ 0x8C03A9D4u, 0xF909F809u, { 0xF909F809u, 0xF909F809u, 0xF909F809u } },
	{ 0x8C03A9D8u, 0xE200FA09u, { 0xFB09FA09u, 0xFB09FA09u, 0xFB09FA09u } },
	{ 0x8C03A9DCu, 0xE01FE700u, { 0xE700E200u, 0xE700E200u, 0xE700E200u } },
	{ 0x8C03A9E0u, 0xF159F059u, { 0xF159F059u, 0xF159F059u, 0xF159F059u } },
	{ 0x8C03A9E4u, 0xF39DF259u, { 0xF39DF259u, 0xF39DF259u, 0xF39DF259u } },
	{ 0x8C03A9E8u, 0xF1FD6356u, { 0xF1FD6356u, 0xF1FD6356u, 0xF1FD6356u } },
	{ 0x8C03A9ECu, 0x8F012048u, { 0x1433F69Du, 0x1433F69Du, 0x1433F69Du } },
	{ 0x8C03A9F0u, 0x04C3F69Du, { 0xF623F275u, 0xF623F275u, 0xF623F275u } },
	{ 0x8C03A9F4u, 0xF2751433u, { 0x740C8F11u, 0x740C8F11u, 0x740C8F11u } },
	{ 0x8C03A9F8u, 0x8F13F623u, { 0xF162F062u, 0xF162F062u, 0xF162F062u } },
	{ 0x8C03A9FCu, 0xF062740Cu, { 0xF30CF642u, 0xF30CF642u, 0xF30CF642u } },
	{ 0x8C03AA00u, 0xF642F162u, { 0xF080F35Du, 0xF080F35Du, 0xF080F35Du } },
	{ 0x8C03AA04u, 0xF35DF30Cu, { 0xF190FB35u, 0xF190FB35u, 0xF190FB35u } },
	{ 0x8C03AA08u, 0xF835F080u, { 0xF46B372Eu, 0xF46B372Eu, 0xF46B372Eu } },
	{ 0x8C03AA0Cu, 0x372EF190u, { 0xF40BF41Bu, 0xF40BF41Bu, 0xF40BF41Bu } },
	{ 0x8C03AA10u, 0xF41BF46Bu, { 0x8FE54610u, 0x8FE54610u, 0x8FE54610u } },
	{ 0x8C03AA14u, 0x4610F40Bu, { 0x000B7410u, 0x000B7410u, 0x000B7410u } },
	{ 0x8C03AA18u, 0x74108FE2u, { 0xF0A26073u, 0xF0A26073u, 0xF0A26073u } },
	{ 0x8C03AA1Cu, 0x6073000Bu, { 0xF4ABF1A2u, 0xF4ABF1A2u, 0xF4ABF1A2u } },
	{ 0x8C03AA20u, 0x8C03AA30u, { 0xAFF5F41Bu, 0xAFF5F41Bu, 0xAFF5F41Bu } },
	{ 0x8C03AA24u, 0xF1A2F0A2u, { 0x0009F40Bu, 0x0009F40Bu, 0x0009F40Bu } },
	{ 0x8C03AA28u, 0xF41BF4ABu, { 0x43A00000u, 0x43A00000u, 0x43A00000u } },
	{ 0x8C03AA2Cu, 0xF40BAFF3u, { 0x43700000u, 0x43700000u, 0x43700000u } },
	{ 0x8C03AA30u, 0x43A00000u, { 0x7F800000u, 0x7F800000u, 0x7F800000u } },
	{ 0x8C03AA34u, 0x43700000u, { 0x43D55555u, 0x440C0000u, 0x44555555u } },
	/* the sprites' limits: -100, 740 (-240, 880; -415, 1055; -800, 1440),
	 * -80, 720 (-213.33, 853.33; -380, 1020; -746.67, 1386.67) */
	{ 0x8C070528u, 0xC2C80000u, { 0xC3700000u, 0xC3CF8000u, 0xC4480000u } },
	{ 0x8C07052Cu, 0x44390000u, { 0x445C0000u, 0x4483E000u, 0x44B40000u } },
	{ 0x8C070854u, 0xC2A00000u, { 0xC3555555u, 0xC3BE0000u, 0xC43AAAABu } },
	{ 0x8C070858u, 0x44340000u, { 0x44555555u, 0x447F0000u, 0x44AD5555u } },
	{ 0x8C08D97Cu, 0xC2C80000u, { 0xC3700000u, 0xC3CF8000u, 0xC4480000u } },
	{ 0x8C08D980u, 0x44390000u, { 0x445C0000u, 0x4483E000u, 0x44B40000u } },
	/* the fade's rectangle, 0x8C020388:
	 *   mova rect,r0; mov.l (0x8C01BEA0),r3
	 *   fmov @r0+,fr0 (x); fr1 (w); fr2 (h); fr3 (z); fldi0 fr4 (y)
	 *   mov r15,r2; add #20,r2
	 *   fmov fr3,@-r2; fr2; fr1; fr4; fr0; nop; nop; nop
	 * and the rectangle (0x8C020408): x -107.67, -241, -534.33; w 855.33,
	 * 1122, 1708.67; h 480; z 3333 */
	{ 0x8C020388u, 0xF48DE004u, { 0xD329C71Fu, 0xD329C71Fu, 0xD329C71Fu } },
	{ 0x8C02038Cu, 0xFF4AD328u, { 0xF109F009u, 0xF109F009u, 0xF109F009u } },
	{ 0x8C020390u, 0xC724FF47u, { 0xF309F209u, 0xF309F209u, 0xF309F209u } },
	{ 0x8C020394u, 0xE008F308u, { 0x62F3F48Du, 0x62F3F48Du, 0x62F3F48Du } },
	{ 0x8C020398u, 0xC723FF37u, { 0xF23B7214u, 0xF23B7214u, 0xF23B7214u } },
	{ 0x8C02039Cu, 0xE00CF308u, { 0xF21BF22Bu, 0xF21BF22Bu, 0xF21BF22Bu } },
	{ 0x8C0203A0u, 0xC722FF37u, { 0xF20BF24Bu, 0xF20BF24Bu, 0xF20BF24Bu } },
	{ 0x8C0203A4u, 0xE010F308u, { 0x00090009u, 0x00090009u, 0x00090009u } },
	{ 0x8C0203A8u, 0x85B2FF37u, { 0x85B20009u, 0x85B20009u, 0x85B20009u } },
	{ 0x8C020408u, 0x00090009u, { 0xC2D75555u, 0xC3710000u, 0xC4059555u } },
	{ 0x8C02040Cu, 0x00090009u, { 0x4455D555u, 0x448C4000u, 0x44D59555u } },
	{ 0x8C020410u, 0x00090009u, { 0x43F00000u, 0x43F00000u, 0x43F00000u } },
	{ 0x8C020414u, 0x00090009u, { 0x45505000u, 0x45505000u, 0x45505000u } },
	/* the black bars above and below a scene shown as a film: x, w */
	{ 0x8C126970u, 0x00000000u, { 0xC2D75555u, 0xC3710000u, 0xC4059555u } },
	{ 0x8C126978u, 0x44200000u, { 0x4455D555u, 0x448C4000u, 0x44D59555u } },
	{ 0x8C126984u, 0x00000000u, { 0xC2D75555u, 0xC3710000u, 0xC4059555u } },
	{ 0x8C12698Cu, 0x44200000u, { 0x4455D555u, 0x448C4000u, 0x44D59555u } },
	/* every rectangle of colour the game draws as wide as its screen
	 * (0x8C0632BE: x, y, w, h, z; w of 639 or more), as wide as the
	 * picture: the hook (0x8C063336, a bra whose delay slot is the copy of
	 * y) goes to a routine in the padding at 0x8C0630E4 that puts the
	 * left in fr5 and takes it from x + w; its literals are at
	 * 0x8C0631B0: 639.0 as an integer, x (-107.67, -241, -534.33)
	 *   fmov @(r0,r4),fr3 (the height); mov.l @(8,r4),r2; mova l1,r0; mov.l @r0,r1
	 *   cmp/hs r1,r2; bf out; mova l2,r0; fmov @r0,fr5
	 *   bra back; fsub fr5,fr6 (x + w less x)
	 * out: bra back; nop */
	{ 0x8C063334u, 0xF346F630u, { 0xAED5F630u, 0xAED5F630u, 0xAED5F630u } },
	{ 0x8C0630E4u, 0x00090009u, { 0x5242F346u, 0x5242F346u, 0x5242F346u } },
	{ 0x8C0630E8u, 0x00090009u, { 0x6102C731u, 0x6102C731u, 0x6102C731u } },
	{ 0x8C0630ECu, 0x00090009u, { 0x8B033212u, 0x8B033212u, 0x8B033212u } },
	{ 0x8C0630F0u, 0x00090009u, { 0xF508C730u, 0xF508C730u, 0xF508C730u } },
	{ 0x8C0630F4u, 0x00090009u, { 0xF651A121u, 0xF651A121u, 0xF651A121u } },
	{ 0x8C0630F8u, 0x00090009u, { 0x0009A11Fu, 0x0009A11Fu, 0x0009A11Fu } },
	{ 0x8C0631B0u, 0x00090009u, { 0x441FC000u, 0x441FC000u, 0x441FC000u } },
	{ 0x8C0631B4u, 0x00090009u, { 0xC2D75555u, 0xC3710000u, 0xC4059555u } }
};
#define SC_WIDE_COUNT (sizeof(sc_wide_words) / sizeof(sc_wide_words[0]))

static pdc_patch_write_t sc_wide_tables[SC_WIDE_SHAPES + 1][SC_WIDE_COUNT];
static int sc_wide_made;

static const pdc_patch_write_t *wide(unsigned value, size_t *count)
{
	size_t v, i;

	if (!sc_wide_made)
	{
		for (v = 0; v <= SC_WIDE_SHAPES; v++)
			for (i = 0; i < SC_WIDE_COUNT; i++)
			{
				sc_wide_tables[v][i].address = sc_wide_words[i].address;
				sc_wide_tables[v][i].value   = !v ? sc_wide_words[i].own : sc_wide_words[i].wide[v - 1];
				sc_wide_tables[v][i].bits    = 32;
			}
		sc_wide_made = 1;
	}
	if (value > SC_WIDE_SHAPES)
	{
		*count = 0;
		return NULL;
	}
	*count = SC_WIDE_COUNT;
	return sc_wide_tables[value];
}

/* The game's program, and not the film player the disc runs first
 * (SIMPLE PLAYER VER. 1.00, from 0x8C010000, its code where FPS Unlock's
 * turn goes and its memory where the other tables write, until the
 * game's program is loaded): a word of it no table writes, next to each
 * place one writes. Every table, the game's own words too, waits for it. */
static int ready(void)
{
	static const struct { u32 address, word; } own[] =
	{
		{ 0x8C03A9A0u, 0x8B114615u }, { 0x8C070460u, 0x64F2DE2Fu }, { 0x8C08D8F0u, 0xF129F029u },
		{ 0x8C0203B0u, 0x430B6503u }, { 0x8C1366DCu, 0x43480000u }, { 0x8C13C744u, 0x44F06277u },
		{ 0x8C031440u, 0xDB31DA30u }, { 0x8C031510u, 0x8C24A494u }, { 0x8C2247F8u, 0x6232D321u },
		{ 0x8C229F8Cu, 0xD212890Bu }, { 0x8C0EE770u, 0x2FB62FA6u },
		{ 0x8C03C924u, 0x65526755u }, { 0x8C03C99Cu, 0xF609F509u }, { 0x8C03C9F0u, 0x4615E71Fu },
		{ 0x8C03CAA0u, 0x2FB62FA6u }, { 0x8C03CC1Cu, 0x2F962F86u }, { 0x8C046D20u, 0x2FB62FC6u },
		{ 0x8C0AC9C0u, 0x2FC62FD6u }, { 0x8C039EE4u, 0x2FB62FC6u }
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

const pdc_patch_title_t pdc_patch_title_sc =
{
	"T1401N", "V1.000", "patch_sc_fps_unlock",
	fps_unlock, cpu_percent, idle_loops, "patch_sc_code_opt", sc_vblank, sc_call, sc_trap,
	sc_saved, sc_loaded, ready, NULL, NULL, "patch_sc_widescreen", wide, NULL, NULL, NULL, code,
	NULL, "patch_sc_fast_io", fast_io
};
