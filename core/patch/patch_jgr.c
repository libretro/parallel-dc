#include <stdlib.h>
#include <string.h>

#include "patch_manager.h"
#include "hw/sh4/sh4_if.h"
#include "hw/sh4/sh4_mem.h"
#include "hw/sh4/sh4_fmac.h"
#include "patch_ninja.h"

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
 *
 * What the game's drawing advances for itself (a count, an angle, a
 * trail's places) would go 2, 3 or 4 times as fast: the stores that do
 * it are traps (jgr_sites), which note the word as it was in the turn's
 * journal, and the turn puts those back after a draw between two steps.
 *
 * Nothing the game's logic reads depends on what is kept here: a state
 * is saved with the picture's words put back (settle()), and what is
 * kept is dropped when one is saved or loaded (the pictures are the
 * steps' own until two steps have been seen again).
 */

/* The turn's code, its control block, the journal of the draw's own
 * stores and the two lists of words to put back */
#define JGR_CAVE       0x8C004000u
#define JGR_TRAP_LEFT  0x8C0040C2u
#define JGR_TEXT       0x8C0C0D60u
#define JGR_PADS       0x8C004128u
#define JGR_MODE       0x8C0041F8u
#define JGR_CTL        0x8C004200u
#define JGR_JOURNAL    0x8C004240u
#define JGR_JOURNAL_ROOM 480u
#define JGR_LIST       0x8C005140u
#define JGR_LIST_ROOM  1496u
#define JGR_LIST2      0x8C008400u
#define JGR_LIST_MAX   (JGR_LIST_ROOM + 1664u)
/* (TURN: 1 while the turn runs, 2 once it is over, 3 once the next is
 * prepared here; PHASE: turns since the last step; STEPS: steps so far;
 * UNDO, UNDO2: pairs in the two lists; TURNS: turns to a step; LEAVE:
 * the option is off, the next turn is the last of this code; DRAW: a
 * draw runs, 1 between two steps, 2 the last before a step; JOURNAL:
 * pairs in the journal, of the last draw; LOST: stores it had no room
 * for, ever; TAINT: this draw is not to be taken back; ALIEN: draws
 * that were not for the allocator's caller, ever) */
#define CTL_TURN    0
#define CTL_PHASE   4
#define CTL_STEPS   8
#define CTL_UNDO    12
#define CTL_UNDO2   16
#define CTL_TURNS   20
#define CTL_LEAVE   24
#define CTL_DRAW    28
#define CTL_JOURNAL 32
#define CTL_LOST    36
#define CTL_TAINT   40
#define CTL_ALIEN   44
#define CTL_TEXT    48
/* (what JGR_MODE is with the option on, and while its code is left) */
#define JGR_MODE_ON    0x4A475202u
#define JGR_MODE_LEAVE 0x4A475203u
#define JGR_ENTRY      0x8C014378u
#define JGR_DRAWS      0x8C2E9D04u

/* The game's state: its own variables, and its heap below the display
 * lists. (The libraries' variables lie between the two.) */
#define JGR_VARS       0x8C2B9000u
#define JGR_VARS_END   0x8C2FE000u
#define JGR_HEAP       0x8C35C000u
#define JGR_HEAP_END   0x8C5E0000u
#define JGR_VARS_WORDS ((JGR_VARS_END - JGR_VARS) / 4)
#define JGR_WORDS      (JGR_VARS_WORDS + (JGR_HEAP_END - JGR_HEAP) / 4)
#define JGR_CHANGES    8192u

/* The turn (its source is in the document) */
#define JGR_CAVE_WORDS 96u
static const u32 jgr_cave[JGR_CAVE_WORDS] =
{
	0xD8522F86u, 0x20085086u, 0x61828B49u, 0x2802E001u, 0x89312118u, 0x6002D055u,
	0x89212008u, 0x70015081u, 0x30125185u, 0x70010029u, 0xE0001807u, 0x180A1808u,
	0x0009B049u, 0x40105087u, 0x508A8B10u, 0x8B0D2008u, 0x21185188u, 0xD242890Au,
	0x40086013u, 0x320C4000u, 0x632272F8u, 0x23025021u, 0x8BF94110u, 0x1807E000u,
	0x0009B04Au, 0x6002D041u, 0x89052008u, 0x70015081u, 0x51851801u, 0x8B0A3012u,
	0x1801E000u, 0x400BD039u, 0xD0390009u, 0x0009400Bu, 0x70015082u, 0xB0271802u,
	0xE0020009u, 0x68F62802u, 0x000B4F26u, 0x6182E000u, 0x89052118u, 0x6002D031u,
	0x89012008u, 0x0009B00Bu, 0x0009B022u, 0x2802E000u, 0x18061801u, 0xB00F1807u,
	0x085B0009u, 0x4F220009u, 0x400BD029u, 0xD0290009u, 0x0009400Bu, 0x400BD028u,
	0x4F260009u, 0x0009000Bu, 0xD01E4F22u, 0x0009400Bu, 0x89022008u, 0x400BD01Cu,
	0x4F260009u, 0x0009000Bu, 0xD2165183u, 0x1803E000u, 0x89042118u, 0x60266326u,
	0x41102302u, 0x51848BFAu, 0xE000D211u, 0x21181804u, 0x63268904u, 0x23026026u,
	0x8BFA4110u, 0x0009000Bu, 0x6012D108u, 0x890A2008u, 0x6002D00Eu, 0x89062008u,
	0x70015011u, 0x30225215u, 0x000B8901u, 0xD00D0009u, 0x0009402Bu, 0x8C004200u,
	0x8C004240u, 0x8C005140u, 0x8C008400u, 0x8C0C5384u, 0x8C0C5254u, 0x8C0B2828u,
	0x8C0B2A60u, 0x8C2E9D04u, 0x8C0FC8DCu, 0x8C0B2F18u, 0x8C0FC914u, 0x8C289416u
};

/* The stores of the game's drawing that advance a word of its own (found
 * by a census of every store the drawing makes: the document). Each is a
 * trap; op is the game's own word there, and slot, when op is a branch,
 * the store in its delay slot. In order of pc. */
typedef struct jgr_site
{
	u32 pc;
	u16 op, slot;
} jgr_site_t;

static const jgr_site_t jgr_sites[] =
{
	{0x8C013A54u, 0x2432u, 0x0000u},
	{0x8C02226Eu, 0xF31Au, 0x0000u},
	{0x8C022292u, 0xF00Au, 0x0000u},
	{0x8C0226F0u, 0xA004u, 0x0B26u},
	{0x8C0226FAu, 0x0B26u, 0x0000u},
	{0x8C022704u, 0xF00Au, 0x0000u},
	{0x8C02528Cu, 0xA02Au, 0xF00Au},
	{0x8C025C4Au, 0xA054u, 0xF01Au},
	{0x8C025CF4u, 0xF00Au, 0x0000u},
	{0x8C025E12u, 0xA013u, 0x0926u},
	{0x8C025E3Au, 0x0926u, 0x0000u},
	{0x8C025E44u, 0xA03Cu, 0xF00Au},
	{0x8C0260B2u, 0xA02Fu, 0x0B26u},
	{0x8C026112u, 0x0B26u, 0x0000u},
	{0x8C02611Cu, 0xF00Au, 0x0000u},
	{0x8C026436u, 0xA03Au, 0xF01Au},
	{0x8C0264ACu, 0xF00Au, 0x0000u},
	{0x8C04E474u, 0x0E26u, 0x0000u},
	{0x8C0B0036u, 0x0E26u, 0x0000u},
	{0x8C0B0054u, 0x0E36u, 0x0000u},
	{0x8C0B0066u, 0x0E26u, 0x0000u},
	{0x8C0BDF36u, 0x8F27u, 0xF50Au},
	{0x8C0BDF4Au, 0xF51Au, 0x0000u},
	{0x8C0BDF5Eu, 0xF51Au, 0x0000u},
	{0x8C0BDF70u, 0xF50Au, 0x0000u},
	{0x8C0BDF84u, 0xA011u, 0xF50Au},
	{0x8C0BDF98u, 0xF50Au, 0x0000u},
	{0x8C0BDFA4u, 0xF50Au, 0x0000u},
	{0x8C0C3586u, 0x400Bu, 0x2532u},
	{0x8C0C36A4u, 0x2E72u, 0x0000u},
	{0x8C0C36A6u, 0x400Bu, 0x2532u},
	{0x8C0C3E20u, 0x8F12u, 0xF82Au},
	{0x8C0C3E34u, 0xF20Au, 0x0000u},
	{0x8C0C3E36u, 0xF80Au, 0x0000u},
	{0x8C0C3E38u, 0xF70Au, 0x0000u},
	{0x8C0C3E3Au, 0xF60Au, 0x0000u},
	{0x8C0C3E3Cu, 0xF50Au, 0x0000u},
	{0x8C0C3E3Eu, 0xF40Au, 0x0000u},
	{0x8C0C3E40u, 0xF30Au, 0x0000u},
	{0x8C0C3E44u, 0xF00Au, 0x0000u},
	{0x8C0C3E46u, 0xF20Au, 0x0000u},
	{0x8C0C3E7Au, 0xF51Au, 0x0000u},
	{0x8C0C3E7Cu, 0xF93Au, 0x0000u},
	{0x8C0C3E86u, 0xFB2Au, 0x0000u},
	{0x8C0C3E90u, 0xFC1Au, 0x0000u},
	{0x8C0C3E9Cu, 0xFD2Au, 0x0000u},
	{0x8C0C3EA2u, 0xFE1Au, 0x0000u},
	{0x8C0C3EAAu, 0xF31Au, 0x0000u},
	{0x8C0C3EB2u, 0x490Bu, 0xF01Au},
	{0x8C0C3ED2u, 0x8F14u, 0xF92Au},
	{0x8C0C3EE8u, 0xF20Au, 0x0000u},
	{0x8C0C3EEAu, 0xF90Au, 0x0000u},
	{0x8C0C3EECu, 0xF80Au, 0x0000u},
	{0x8C0C3EEEu, 0xF70Au, 0x0000u},
	{0x8C0C3EF0u, 0xF60Au, 0x0000u},
	{0x8C0C3EF2u, 0xF50Au, 0x0000u},
	{0x8C0C3EF4u, 0xF40Au, 0x0000u},
	{0x8C0C3EF6u, 0xF30Au, 0x0000u},
	{0x8C0C3EFAu, 0xF00Au, 0x0000u},
	{0x8C0C3EFCu, 0xF20Au, 0x0000u},
	{0x8C0C3F28u, 0xF41Au, 0x0000u},
	{0x8C0C3F34u, 0xFD2Au, 0x0000u},
	{0x8C0C3F38u, 0xFB1Au, 0x0000u},
	{0x8C0C3F42u, 0xF92Au, 0x0000u},
	{0x8C0C3F4Cu, 0xF71Au, 0x0000u},
	{0x8C0C3F54u, 0xF62Au, 0x0000u},
	{0x8C0C3F5Cu, 0xF51Au, 0x0000u},
	{0x8C0C3F64u, 0xF21Au, 0x0000u},
	{0x8C0C3F6Cu, 0xF41Au, 0x0000u},
	{0x8C0D93B4u, 0xA01Cu, 0xF00Au},
	{0x8C0D93DAu, 0xF20Au, 0x0000u},
	{0x8C0D93E2u, 0xA005u, 0xF01Au},
	{0x8C0D93EEu, 0xF00Au, 0x0000u},
	{0x8C0D9414u, 0x0B26u, 0x0000u},
	{0x8C0D9444u, 0x2762u, 0x0000u},
	{0x8C0D9446u, 0x1751u, 0x0000u},
	{0x8C0D944Au, 0x1752u, 0x0000u},
	{0x8C0D945Eu, 0x2762u, 0x0000u},
	{0x8C0D9460u, 0x1751u, 0x0000u},
	{0x8C0D9464u, 0x8FE5u, 0x1752u},
	{0x8C0D947Au, 0xF60Au, 0x0000u},
	{0x8C0D9488u, 0xF70Au, 0x0000u},
	{0x8C0D949Au, 0xF70Au, 0x0000u},
	{0x8C0D94A2u, 0xF70Au, 0x0000u},
	{0x8C0D94ACu, 0xF70Au, 0x0000u},
	{0x8C0D94B4u, 0xF20Au, 0x0000u},
	{0x8C0D94C4u, 0xA016u, 0x0426u},
	{0x8C0D94F2u, 0x0B26u, 0x0000u},
	{0x8C0D9542u, 0x0436u, 0x0000u},
	{0x8C0D954Eu, 0x0436u, 0x0000u},
	{0x8C0D959Cu, 0xF81Au, 0x0000u},
	{0x8C0D95AAu, 0xF81Au, 0x0000u},
	{0x8C0D95B8u, 0xF81Au, 0x0000u},
	{0x8C0D95C8u, 0xF81Au, 0x0000u},
	{0x8C0D963Cu, 0xF91Au, 0x0000u},
	{0x8C0D964Au, 0xF91Au, 0x0000u},
	{0x8C0D9658u, 0xF91Au, 0x0000u},
	{0x8C0D9666u, 0xF91Au, 0x0000u},
	{0x8C0D9674u, 0xF91Au, 0x0000u},
	{0x8C0D9682u, 0xF91Au, 0x0000u},
	{0x8C0D9690u, 0xF91Au, 0x0000u},
	{0x8C0D96A0u, 0xF91Au, 0x0000u},
	{0x8C0D9E38u, 0x0326u, 0x0000u},
	{0x8C0D9E44u, 0xA00Au, 0x0326u},
	{0x8C0D9E4Eu, 0x2322u, 0x0000u},
	{0x8C0D9E5Au, 0x0326u, 0x0000u},
	{0x8C0D9EB2u, 0x0246u, 0x0000u},
	{0x8C0D9EBCu, 0x0436u, 0x0000u},
	{0x8C0D9EC0u, 0x0426u, 0x0000u},
	{0x8C0D9EC2u, 0x000Bu, 0x2542u},
	{0x8C0E901Cu, 0xFC0Au, 0x0000u},
	{0x8C28D6A8u, 0xA018u, 0x2622u},
	{0x8C28D6D4u, 0x1411u, 0x0000u},
	{0x8C28D6DAu, 0x1451u, 0x0000u},
	{0x8C28D6E4u, 0x2E62u, 0x0000u},
	{0x8C28D78Cu, 0x1521u, 0x0000u},
	{0x8C28D792u, 0xA002u, 0x2532u},
	{0x8C28D798u, 0x2512u, 0x0000u},
	{0x8C28D7AEu, 0x1421u, 0x0000u},
	{0x8C28D7B2u, 0xA001u, 0x2412u},
	{0x8C28D7B6u, 0x2452u, 0x0000u},
	{0x8C28D7BAu, 0x2242u, 0x0000u}
};

/* The game's variables its drawing stores to (the same census), which
 * are never moved for a picture. In order. */
typedef struct jgr_range
{
	u32 begin, end;
} jgr_range_t;

static const jgr_range_t jgr_drawn[] =
{
	{0x8C2B91DCu, 0x8C2B91E4u},
	{0x8C2BA2A8u, 0x8C2BA2E8u},
	{0x8C2C55ACu, 0x8C2C55B0u},
	{0x8C2C571Cu, 0x8C2C5720u},
	{0x8C2C5B60u, 0x8C2C5B78u},
	{0x8C2C9E1Cu, 0x8C2C9E20u},
	{0x8C2E2CFCu, 0x8C2E2DC0u},
	{0x8C2E2E18u, 0x8C2E2E1Cu},
	{0x8C2E2E78u, 0x8C2E2E90u},
	{0x8C2E2EC4u, 0x8C2E2EDCu},
	{0x8C2E9930u, 0x8C2E9970u},
	{0x8C2F5EB8u, 0x8C2F5EBCu},
	{0x8C2F6824u, 0x8C2F6B38u},
	{0x8C2FAC40u, 0x8C2FAC48u},
	{0x8C2FACB8u, 0x8C2FAD60u},
	{0x8C2FAD88u, 0x8C2FAD90u},
	{0x8C2FCE40u, 0x8C2FD140u}
};

/* Words of the game's program that the tables do not write, by which it
 * is known to be in memory (the tables write places that are not the
 * game's before the BIOS has loaded it): of the turn, of the trails'
 * draw and of the allocator. */
static const struct { u32 address, word; } jgr_program[] =
{
	{0x8C014340u, 0x400BD00Eu},
	{0x8C0D9378u, 0x6002D00Fu},
	{0x8C28D66Cu, 0x00027FFCu},
	/* (and of Code Optimizations' routines, next to their traps) */
	{0x8C2336C0u, 0x67466346u},
	{0x8C2337B8u, 0xFFCBFFDBu},
	{0x8C232150u, 0x63632F86u},
	{0x8C235DFCu, 0x03836746u},
	{0x8C235D20u, 0x6E732FD6u},
	{0x8C2956E4u, 0xFFCBFFDBu},
	{0x8C2944ECu, 0x2FC62FD6u},
	{0x8C294370u, 0x2FA62FB6u},
	{0x8C232D64u, 0xFFDBFFEBu},
	{0x8C232F88u, 0x2FB62FC6u},
	{0x8C2335D8u, 0x67466346u},
	{0x8C233938u, 0x67466346u}
};

/* The game's allocator (malloc at 0x8C28D66A, free at 0x8C28D738: all
 * their stores are among the traps), and the code whose every store to
 * the game's memory is one too, so that what it allocates in a draw
 * between two steps is taken back whole. */
#define JGR_ALLOC      0x8C28D66Au
#define JGR_ALLOC_END  0x8C28D7D0u
static const jgr_range_t jgr_owned[] =
{
	{0x8C0D9378u, 0x8C0D9ED8u}
};

/* The places of the game's program the option writes besides the turn's
 * code and the traps: the loop's call of its turn goes to the turn's
 * code, the display driver takes a new picture at every vertical
 * blank, where it counted two, and the pads' server is called once a
 * step. */
typedef struct jgr_word
{
	u32 address;
	u32 on, own;
	u8  bits;
} jgr_word_t;

static const jgr_word_t jgr_words[] =
{
	{JGR_ENTRY,   JGR_CAVE,    0x8C0B2828u, 32},
	{0x8C01433Cu, 0x0000402Bu, 0x0000400Bu, 16},
	{0x8C223416u, 0x00000008u, 0x00004211u, 16},
	/* the loop's call of the pads' server goes through the turn's code
	 * (JGR_PADS), which makes it before the turns that step; and the nop
	 * after that call is another word that does nothing, so that the
	 * recompiler's check of the loop's code sees the change */
	{0x8C014178u, JGR_PADS,    0x8C289416u, 32},
	{0x8C0140D4u, 0x00006003u, 0x00000009u, 16},
	/* the text's first word (jgr_text_trap) */
	{JGR_TEXT,    PDC_PATCH_TRAP, 0x00004F22u, 16}
};

#define JGR_SITES      (sizeof(jgr_sites) / sizeof(jgr_sites[0]))
#define JGR_OWN_WORDS  (sizeof(jgr_words) / sizeof(jgr_words[0]))
#define JGR_WRITES     (JGR_CAVE_WORDS + 1 + JGR_OWN_WORDS + JGR_SITES)

/* The tables: with the option on; and with it off, which is the game's
 * own words, or, from a state saved with the option on until its last
 * turn in the turn's code is over (jgr_leaving), the words of the option
 * on. */
static pdc_patch_write_t jgr_on[JGR_WRITES];
static pdc_patch_write_t jgr_off[JGR_WRITES];
static int jgr_made;
static int jgr_leaving;

static void jgr_table(pdc_patch_write_t *t, int on, u32 mode)
{
	size_t i, n = 0;

	for (i = 0; i < JGR_CAVE_WORDS; i++, n++)
	{
		t[n].address = JGR_CAVE + (u32)i * 4;
		t[n].value   = on ? jgr_cave[i] : 0;
		t[n].bits    = 32;
	}
	t[n].address = JGR_MODE;
	t[n].value   = mode;
	t[n].bits    = 32;
	n++;
	for (i = 0; i < JGR_OWN_WORDS; i++, n++)
	{
		t[n].address = jgr_words[i].address;
		t[n].value   = on ? jgr_words[i].on : jgr_words[i].own;
		t[n].bits    = jgr_words[i].bits;
	}
	for (i = 0; i < JGR_SITES; i++, n++)
	{
		t[n].address = jgr_sites[i].pc;
		t[n].value   = on ? PDC_PATCH_TRAP : jgr_sites[i].op;
		t[n].bits    = 16;
	}
}

static void jgr_tables(void)
{
	if (jgr_made)
		return;
	jgr_table(jgr_on, 1, JGR_MODE_ON);
	jgr_table(jgr_off, 0, 0);
	jgr_made = 1;
}

/* With the option off: the turn's code stays for a state that is in it */
static void jgr_leave(int leaving)
{
	jgr_tables();
	jgr_leaving = leaving;
	if (leaving)
		jgr_table(jgr_off, 1, JGR_MODE_LEAVE);
	else
		jgr_table(jgr_off, 0, 0);
}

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

/* The game's program is in memory */
static int ready(void)
{
	size_t i;

	for (i = 0; i < sizeof(jgr_program) / sizeof(jgr_program[0]); i++)
		if (ReadMem32_nommu(jgr_program[i].address) != jgr_program[i].word)
			return 0;
	return 1;
}

static const pdc_patch_write_t *fps_unlock(unsigned fps, size_t *count)
{
	jgr_tables();
	if (fps == 0)
	{
		*count = JGR_WRITES;
		return jgr_off;
	}
	if (fps == 60 || fps == 90 || fps == 120)
	{
		*count = JGR_WRITES;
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
static u8 jgr_denied[JGR_CHANGES];
/* What the last step's change is, for every picture between it and the
 * next: JGR_KNOWN once worked out, with JGR_JOINT or JGR_THIRD, and in
 * jgr_before the previous step's change of the word (JGR_NONE: none) */
static u8 jgr_kind[JGR_CHANGES];
static u16 jgr_before[JGR_CHANGES];
static int jgr_kinds;          /* jgr_kind is of the last step's changes */
#define JGR_KNOWN 1u
#define JGR_JOINT 2u
#define JGR_THIRD 4u
#define JGR_MAT   8u
#define JGR_MOVE  16u
#define JGR_NUM   32u    /* a number's way is worked out: JGR_MOVE if moved */
#define JGR_HALF  64u    /* a number moved in its upper half alone */
#define JGR_NONE  0xFFFFu
static unsigned jgr_count[2];
static unsigned jgr_now;       /* which of the two is the last step's */
static u32 jgr_steps;          /* steps the state kept is the state after */
/* 0: nothing is kept; 1: nor yet, a vertical blank has gone by since;
 * 2: the state after step jgr_steps is */
static int jgr_known;

static u32 rd32(const u8 *p)
{
	return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static void wr16(u8 *p, u32 v)
{
	p[0] = (u8)v;
	p[1] = (u8)(v >> 8);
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

/* Which word of the state is at @address; JGR_WORDS for none of it */
static u32 jgr_index(u32 address)
{
	if (address >= JGR_VARS && address < JGR_VARS_END)
		return (address - JGR_VARS) / 4;
	if (address >= JGR_HEAP && address < JGR_HEAP_END)
		return JGR_VARS_WORDS + (address - JGR_HEAP) / 4;
	return JGR_WORDS;
}

/* The game's drawing stores to this variable: never one to move */
static int jgr_draws_to(u32 address)
{
	size_t lo = 0, hi = sizeof(jgr_drawn) / sizeof(jgr_drawn[0]);

	while (lo < hi)
	{
		const size_t mid = (lo + hi) / 2;

		if (jgr_drawn[mid].end <= address)
			lo = mid + 1;
		else
			hi = mid;
	}
	return lo < sizeof(jgr_drawn) / sizeof(jgr_drawn[0]) && jgr_drawn[lo].begin <= address;
}

/* A number the game could be drawing with: zero, or of a size between a
 * millionth and some millions */
static int is_number(u32 v)
{
	const u32 e = (v >> 23) & 0xFF;

	return (v << 1) == 0 || (e >= 0x68 && e <= 0x98);
}

/* Words compared at once: a step changes a few thousand of the state's
 * 730,112, so most blocks are passed over by one memcmp */
#define JGR_BLOCK 256u

/* The words of one part of the state that the step changed */
static unsigned jgr_note_part(const u8 *part, u32 first, u32 words,
		jgr_change_t *out, unsigned n)
{
	u32 b;

	for (b = 0; b < words; b += JGR_BLOCK)
	{
		const u32 end = words - b < JGR_BLOCK ? words : b + JGR_BLOCK;
		u32 i;

		if (memcmp(part + b * 4, &jgr_snap[first + b], (end - b) * 4) == 0)
			continue;
		for (i = b; i < end; i++)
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
	jgr_kinds      = 0;
}

/* The first of @c (by index, rising) at word @index or after it */
static unsigned jgr_lower(const jgr_change_t *c, unsigned n, u32 index)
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
	return lo;
}

/* The change of word @index among @c, NULL for none */
static const jgr_change_t *jgr_find(const jgr_change_t *c, unsigned n, u32 index)
{
	const unsigned lo = jgr_lower(c, n, index);

	return lo < n && c[lo].index == index ? &c[lo] : NULL;
}

/* Words @index and @index + 1 could be a joint's: neither an address, the
 * second of 16 bits, and the six words after them as they were. @changed:
 * one of the two changed in the step, and the first is more than a small
 * count; otherwise one of them is not zero. (A joint whose third angle
 * stays, or whose first two do, is one too.) */
static int jgr_pair(const jgr_change_t *all, unsigned n, u32 index, int changed)
{
	u32 from, to, from2, to2;
	unsigned at;

	if (index + 8 > JGR_WORDS)
		return 0;
	/* (one search: the changes are in rising order, one a word) */
	at = jgr_lower(all, n, index);
	if (at < n && all[at].index == index)
	{
		from = all[at].from;
		to   = all[at++].to;
	}
	else
		from = to = rd32((const u8 *)&jgr_snap[index]);
	if (at < n && all[at].index == index + 1)
	{
		from2 = all[at].from;
		to2   = all[at++].to;
	}
	else
		from2 = to2 = rd32((const u8 *)&jgr_snap[index + 1]);
	if ((from2 | to2) > 0xFFFFu || (from >> 24) == 0x8C || (to >> 24) == 0x8C)
		return 0;
	if (changed ? (from == to && from2 == to2) || (from | to) <= 0xFFFFu : !(to | to2))
		return 0;
	/* (none of the six words after them changed in the step) */
	return at >= n || all[at].index >= index + 8;
}

/* A joint of a figure's pose: three 16-bit angles in a word and the half
 * of the next, every 32 bytes. Words @i and @i + 1 are one, changed in the
 * step, if they are such a pair in a row of three, 32 bytes apart, of
 * which another changed too. */
static int jgr_is_joint(const jgr_change_t *all, unsigned n, u32 i)
{
	int b1, b2, a1, a2;

	if (!jgr_pair(all, n, i, 1))
		return 0;
	b1 = i >= 8 && jgr_pair(all, n, i - 8, 0);
	b2 = b1 && i >= 16 && jgr_pair(all, n, i - 16, 0);
	a1 = jgr_pair(all, n, i + 8, 0);
	a2 = a1 && jgr_pair(all, n, i + 16, 0);
	return (b1 && a1 && (jgr_pair(all, n, i - 8, 1) || jgr_pair(all, n, i + 8, 1)))
		|| (b2 && (jgr_pair(all, n, i - 8, 1) || jgr_pair(all, n, i - 16, 1)))
		|| (a2 && (jgr_pair(all, n, i + 8, 1) || jgr_pair(all, n, i + 16, 1)));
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

/* Word @index of the state before the step (*@from) and after it (*@to) */
static void jgr_at(const jgr_change_t *all, unsigned n, u32 index, u32 *from, u32 *to)
{
	const unsigned at = jgr_lower(all, n, index);

	if (at < n && all[at].index == index)
	{
		*from = all[at].from;
		*to   = all[at].to;
	}
	else
		*from = *to = rd32((const u8 *)&jgr_snap[index]);
}

/* Three rows of three numbers at word @start, four words a row, that are
 * a rotation: each row of length 1 and the rows square to each other.
 * @w: the nine words as they are (@from 0, before the step; 1, after) */
static int jgr_is_rotation(const u32 *w)
{
	float m[9], d;
	unsigned r, k;

	for (k = 0; k < 9; k++)
	{
		if (!is_number(w[k]))
			return 0;
		m[k] = as_float(w[k]);
		if (m[k] > 1.001f || m[k] < -1.001f)
			return 0;
	}
	for (r = 0; r < 3; r++)
	{
		d = m[r * 3] * m[r * 3] + m[r * 3 + 1] * m[r * 3 + 1] + m[r * 3 + 2] * m[r * 3 + 2];
		if (d < 0.98f || d > 1.02f)
			return 0;
		k = (r + 1) % 3;
		d = m[r * 3] * m[k * 3] + m[r * 3 + 1] * m[k * 3 + 1] + m[r * 3 + 2] * m[k * 3 + 2];
		if (d < -0.02f || d > 0.02f)
			return 0;
	}
	return 1;
}

/* A figure's or an object's rotation (three rows of a matrix, four words
 * a row) that word @index is in, changed in the step: moved all together
 * or not at all, so that it stays a rotation. Every word of it that
 * changed is given its kind here; 0 when @index is in none. */
static int jgr_rotation(const jgr_change_t *c, unsigned n, const jgr_change_t *p,
		unsigned pn, u32 index, u8 *kinds)
{
	unsigned r, k, j;

	for (r = 0; r < 3; r++)
		for (k = 0; k < 3; k++)
		{
			u32 start, w[2][9];
			unsigned move = 1, back = 1;

			if (index < r * 4 + k)
				continue;
			start = index - r * 4 - k;
			if (start + 11 >= JGR_WORDS)
				continue;
			/* (after the step first: a read of the state kept) */
			for (j = 0; j < 9; j++)
				w[1][j] = rd32((const u8 *)&jgr_snap[start + (j / 3) * 4 + j % 3]);
			if (!jgr_is_rotation(w[1]))
				continue;
			for (j = 0; j < 9; j++)
			{
				u32 to;

				jgr_at(c, n, start + (j / 3) * 4 + j % 3, &w[0][j], &to);
			}
			if (!jgr_is_rotation(w[0]))
				continue;
			/* Moved if no row turned by more than about 30 degrees, and it
			 * is not going back and forth between two rotations */
			for (j = 0; j < 9; j++)
			{
				const float d = as_float(w[1][j]) - as_float(w[0][j]);
				const jgr_change_t *b = jgr_find(p, pn, start + (j / 3) * 4 + j % 3);

				if (d > 0.5f || d < -0.5f)
					move = 0;
				if (w[0][j] != w[1][j] && (!b || b->to != w[0][j] || b->from != w[1][j]))
					back = 0;
			}
			if (back)
				move = 0;
			for (j = 0; j < 9; j++)
			{
				const unsigned at = jgr_lower(c, n, start + (j / 3) * 4 + j % 3);

				if (at < n && c[at].index == start + (j / 3) * 4 + j % 3)
					kinds[at] = (u8)(JGR_KNOWN | JGR_MAT | (move ? JGR_MOVE : 0));
			}
			return 1;
		}
	return 0;
}

/* How far the number at word @index went in the step (@c) and in the one
 * before it (@p): 0 if it is not a number that went on from there */
static void jgr_steps_of(const jgr_change_t *c, unsigned n, const jgr_change_t *p,
		unsigned pn, u32 index, float *step, float *last)
{
	const jgr_change_t *now = jgr_find(c, n, index);
	const jgr_change_t *before;

	*step = *last = 0.0f;
	if (!now || !is_number(now->from) || !is_number(now->to))
		return;
	*step = as_float(now->to) - as_float(now->from);
	if (*step < 0.0f)
		*step = -*step;
	before = jgr_find(p, pn, index);
	if (before && before->to == now->from && is_number(before->from))
	{
		*last = as_float(now->from) - as_float(before->from);
		if (*last < 0.0f)
			*last = -*last;
	}
}

/* Change @i of the step is a number that went on as it was going: by
 * between a third of its step before and three times it, alone or with
 * the words beside it taken as one with it (a place's coordinates: a
 * skater who turns round speeds up from nothing on one axis while the
 * place as a whole goes on as it was going; taken alone, that axis was
 * drawn as after the step and the rest moved, and the camera that follows
 * her jumped on one in-between picture and stood on the others), and not
 * back and forth between two values */
static int jgr_number(const jgr_change_t *c, unsigned n, const jgr_change_t *p,
		unsigned pn, unsigned i, const u16 *befores)
{
	const jgr_change_t *before = befores[i] != JGR_NONE ? &p[befores[i]] : NULL;
	float step, last, s, l, own;
	unsigned k, off = 0;
	int alone;

	/* (not a number: words that keep their lower half, as colours and
	 * packed fields do) */
	if (!before || before->to != c[i].from
			|| !is_number(c[i].from) || !is_number(c[i].to) || !is_number(before->from)
			|| !(((c[i].from ^ c[i].to) & 0xFFFFu) || !(c[i].to & 0xFFFFu)))
		return 0;
	/* (a word that goes back and forth between two values, a step each
	 * way, is drawn as the game has it, not halfway) */
	if (c[i].to == before->from)
		return 0;
	jgr_steps_of(c, n, p, pn, c[i].index, &step, &last);
	own   = step;
	alone = step <= 3.0f * last && last <= 3.0f * step;
	/* the two words on either side of it (the other two numbers of a
	 * place, wherever it is in them), as one with it; and how many of
	 * them did not go on as they were going, by more than it went */
	for (k = 0; k < 4; k++)
	{
		const u32 index = k < 2 ? c[i].index - 1 - k : c[i].index + k - 1;

		if ((k < 2 && c[i].index < k + 1) || index >= JGR_WORDS)
			continue;
		jgr_steps_of(c, n, p, pn, index, &s, &l);
		if (s > 0.0f && !(s <= 3.0f * l && l <= 3.0f * s) && (s > own || l > own))
			off++;
		if (s > step)
			step = s;
		if (l > last)
			last = l;
	}
	/* Two of them did not: its place jumped (a cut of the camera, whose
	 * x went on by chance while y and z jumped, or the step after it):
	 * as after the step with them. Moved alone, the camera was moved
	 * across the cut on one axis and stood on the others. */
	if (alone)
		return off < 2;
	return step <= 3.0f * last && last <= 3.0f * step;
}

/* What word @i of the step's changes is for a picture @num / @den of the
 * way from before the step to after it. A number is moved if it went on
 * as it had been going (jgr_number); a rotation's nine numbers are moved
 * together or not at all; a pose's angles are moved the short way round;
 * anything else is as it is after the step. *@pair: the word after it is
 * the rest of a joint, changed too, and *@second what that one is. @kinds
 * and @befores: what each change is, worked out once (zero: not yet). */
static u32 jgr_word(const jgr_change_t *c, unsigned n, const jgr_change_t *p,
		unsigned pn, unsigned i, unsigned num, unsigned den, int *pair, u32 *second,
		u8 *kinds, u16 *befores)
{
	const jgr_change_t *before;
	unsigned kind = kinds[i];

	/* (the same for every picture until the next step: worked out once) */
	if (!(kind & JGR_KNOWN))
	{
		kind = JGR_KNOWN;
		if (jgr_is_joint(c, n, c[i].index))
			kind |= JGR_JOINT;
		else if (c[i].index > 0 && jgr_is_joint(c, n, c[i].index - 1))
			kind |= JGR_THIRD;
		else if (is_number(c[i].to) && as_float(c[i].to) <= 1.001f && as_float(c[i].to) >= -1.001f
				&& jgr_rotation(c, n, p, pn, c[i].index, kinds))
			kind = kinds[i];
		else
		{
			before = jgr_find(p, pn, c[i].index);
			befores[i] = (u16)(before ? (unsigned)(before - p) : JGR_NONE);
		}
		kinds[i] = (u8)kind;
	}
	*pair = 0;
	/* A word that is zero after the step is as it is: zero is a null
	 * address, an empty count or a cleared flag as much as a number. A
	 * block of the heap given out again for something else (a node of a
	 * list where an object's numbers were) has its links zero where the
	 * numbers had been going on: moved, a null link was a float, and the
	 * draw followed it out of memory. (A rotation's zeros are numbers,
	 * and a half word's are angles: neither was an address before.) */
	if (c[i].to == 0 && !(kind & (JGR_MAT | JGR_THIRD)))
		return 0;
	if (kind & JGR_JOINT)
	{
		/* (its third angle, when it changed too) */
		if (i + 1 < n && c[i + 1].index == c[i].index + 1)
		{
			*pair   = 1;
			*second = jgr_angle(c[i + 1].from, c[i + 1].to, num, den);
		}
		return jgr_angle(c[i].from, c[i].to, num, den)
			| (jgr_angle(c[i].from >> 16, c[i].to >> 16, num, den) << 16);
	}
	/* the third angle of a joint whose first two stayed */
	if (kind & JGR_THIRD)
		return jgr_angle(c[i].from, c[i].to, num, den);
	if (kind & JGR_MAT)
		return kind & JGR_MOVE ? as_word(as_float(c[i].from)
				+ (as_float(c[i].to) - as_float(c[i].from)) * (float)num / (float)den) : c[i].to;
	if (!(kind & JGR_NUM))
	{
		const jgr_change_t *b = befores[i] != JGR_NONE ? &p[befores[i]] : NULL;
		unsigned k2 = kind | JGR_NUM;

		if (jgr_number(c, n, p, pn, i, befores))
		{
			k2 |= JGR_MOVE;
			/* Its lower half zero in the last three states: two halves (a
			 * 16-bit value in the upper, another that stays zero in the
			 * lower), or a number of few digits (a count of frames,
			 * 51.0). Moved, it keeps the lower half zero: moved as a
			 * float, the lower half was another value, and a skater
			 * drawn from it lay on the ground or was not drawn at all. */
			if (b && !((b->from | c[i].from | c[i].to) & 0xFFFFu))
				k2 |= JGR_HALF;
		}
		kinds[i] = (u8)k2;
		kind = k2;
	}
	if (!(kind & JGR_MOVE))
		return c[i].to;
	{
		const u32 v = as_word(as_float(c[i].from)
				+ (as_float(c[i].to) - as_float(c[i].from)) * (float)num / (float)den);

		/* (the nearest word whose lower half is zero) */
		return kind & JGR_HALF ? (v + 0x8000u) & 0xFFFF0000u : v;
	}
}

/* The list's pair @undo */
static u8 *jgr_pair_at(unsigned undo)
{
	return undo < JGR_LIST_ROOM ? pdc_patch_ram(JGR_LIST + undo * 8)
		: pdc_patch_ram(JGR_LIST2 + (undo - JGR_LIST_ROOM) * 8);
}

/* The list's pair @undo: word @address is put back as @value */
static unsigned jgr_pair_put(unsigned undo, u32 address, u32 value)
{
	u8 *pair = jgr_pair_at(undo);

	wr32(pair, address);
	wr32(pair + 4, value);
	return undo + 1;
}

/* Which of the step's changes are never moved: the variables the drawing
 * stores to, and the words the last draw advanced for itself (the
 * journal's) */
static void jgr_deny(const jgr_change_t *c, unsigned n)
{
	const u8 *ctl = pdc_patch_ram(JGR_CTL);
	u32 entries = rd32(ctl + CTL_JOURNAL);
	unsigned i;
	u32 j;

	for (i = 0; i < n; i++)
		jgr_denied[i] = c[i].index < JGR_VARS_WORDS
			&& jgr_draws_to(jgr_address(c[i].index));
	if (entries > JGR_JOURNAL_ROOM)
		entries = JGR_JOURNAL_ROOM;
	for (j = 0; j < entries; j++)
	{
		const jgr_change_t *at = jgr_find(c, n,
				jgr_index(rd32(pdc_patch_ram(JGR_JOURNAL + j * 8))));

		if (at)
			jgr_denied[at - c] = 1;
	}
}

/* Changes @c (@n of them, @p and @pn the step's before) written as they
 * are for a picture @num / @den of the way, but those @skip says not to;
 * the list from pair @undo on has what the turn puts back. */
static unsigned jgr_move(const jgr_change_t *c, unsigned n, const jgr_change_t *p,
		unsigned pn, const u8 *skip, u8 *kinds, u16 *befores,
		unsigned num, unsigned den, unsigned undo)
{
	unsigned i;
	u32 value, second;
	int pair;

	for (i = 0; i < n && undo + 1 < JGR_LIST_MAX; i++)
	{
		if (skip[i])
			continue;
		value = jgr_word(c, n, p, pn, i, num, den, &pair, &second, kinds, befores);
		if (pair)
		{
			/* (a joint is two words: both, or neither) */
			if (skip[i + 1])
			{
				i++;
				continue;
			}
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

/* The game's replay (a trick shown again, letterboxed, from a camera of
 * its own): while the word at JGR_REPLAY_ON is set, the drawing takes its
 * camera from the table of nodes at JGR_REPLAY_CAMS and what it draws
 * from the table of lists at JGR_REPLAY_LISTS, both at the index at
 * JGR_REPLAY_AT, which the logic steps by one a step. What is drawn are
 * blocks recorded when the trick was made (each 31 words of the game's
 * pool of 128-byte blocks: a function, a link, the next of the list, a
 * matrix, words of its own), which never change while they are shown:
 * the step's changes have nothing of them, and the replay was drawn 30
 * times a second at every rate. For a picture between two steps of it,
 * the blocks of the index after the step are moved from those of the
 * index before it, by the rules of a step's changes (the index before
 * that is the step before), with the blocks they point to: the pool's
 * (the camera's eye and target) and a figure's pose as the game copies
 * it for the replay (0x8C0BDE90: a byte of its kind, a byte of its count
 * of joints, the joints), which is the figure's own word for word. */
#define JGR_REPLAY_ON      0x8C2E9994u
#define JGR_REPLAY_AT      0x8C2E99A0u
#define JGR_REPLAY_CAMS    0x8C2E99A8u
#define JGR_REPLAY_LISTS   0x8C2E9B10u
#define JGR_REPLAY_INDEXES 90u
#define JGR_POOL_AT        0x8C2E9D08u    /* the pool's place, from the game's malloc */
#define JGR_POOL_BLOCKS    0x2800u
#define JGR_POOL_WORDS     31u            /* a block's words after its link */
#define JGR_POSE_KINDS     0x8C1CCF2Cu    /* the kinds of pose, by a pose's first byte */
#define JGR_REPLAY_ENTRIES 64u            /* of a list */
#define JGR_REPLAY_BLOCKS  128u
#define JGR_REPLAY_CHANGES 8192u
/* A block after the step (to), before it (from) and the step before that
 * (older, 0 for none) */
typedef struct jgr_trio
{
	u32 to, from, older;
	u32 words;
} jgr_trio_t;
static jgr_trio_t jgr_trios[JGR_REPLAY_BLOCKS];
static jgr_change_t jgr_replay_c[JGR_REPLAY_CHANGES];
static jgr_change_t jgr_replay_p[JGR_REPLAY_CHANGES];
static u8 jgr_replay_kind[JGR_REPLAY_CHANGES];
static u16 jgr_replay_before[JGR_REPLAY_CHANGES];
static u8 jgr_replay_skip[JGR_REPLAY_CHANGES];

/* @address is a block of the game's pool wholly in the state */
static int jgr_pool_block(u32 address)
{
	const u32 base = rd32(pdc_patch_ram(JGR_POOL_AT));
	u32 off;

	if (address < base + 4 || address >= base + JGR_POOL_BLOCKS * 128u)
		return 0;
	off = address - base - 4;
	return !(off & 127u) && jgr_index(address) < JGR_WORDS
		&& jgr_index(address + JGR_POOL_WORDS * 4 - 4) < JGR_WORDS
		&& address >= JGR_HEAP;
}

/* The words of a pose the game copied at @address (0 for none): the same
 * kind and count of joints as the pose at @like, wholly in the heap and
 * not in the pool */
static u32 jgr_pose_words(u32 address, u32 like)
{
	const u32 base = rd32(pdc_patch_ram(JGR_POOL_AT));
	u32 head, kind, joints, bytes;

	if (address < JGR_HEAP || address >= JGR_HEAP_END || (address & 3)
			|| like < JGR_HEAP || like >= JGR_HEAP_END || (like & 3))
		return 0;
	head = rd32(pdc_patch_ram(address));
	if (((head ^ rd32(pdc_patch_ram(like))) & 0xFFFFu) || (head & 0xFFu) >= 0x80u
			|| !(joints = (head >> 8) & 0xFFu))
		return 0;
	kind  = rd32(pdc_patch_ram(JGR_POSE_KINDS + (head & 0xFFu) * 4));
	bytes = 8 + joints * (kind == 2 ? 48u : kind == 0 ? 52u : 56u);
	if (address + bytes > JGR_HEAP_END || like + bytes > JGR_HEAP_END
			|| (address + bytes > base && address < base + JGR_POOL_BLOCKS * 128u)
			|| (like + bytes > base && like < base + JGR_POOL_BLOCKS * 128u))
		return 0;
	return bytes / 4;
}

/* Blocks @to, @from and @older (0: none) of the replay, noted once: of
 * the pool, or (@pose) poses; nothing when there is no room or they are
 * not */
static unsigned jgr_trio(unsigned n, u32 to, u32 from, u32 older, int pose)
{
	unsigned k;
	u32 words = JGR_POOL_WORDS;

	if (to == from)
		return n;
	if (pose)
	{
		if (!(words = jgr_pose_words(to, from)))
			return n;
		if (older && jgr_pose_words(older, to) != words)
			older = 0;
	}
	else
	{
		if (!jgr_pool_block(to) || !jgr_pool_block(from))
			return n;
		if (older && !jgr_pool_block(older))
			older = 0;
	}
	for (k = 0; k < n; k++)
		if (jgr_trios[k].to == to)
			return n;
	if (n == JGR_REPLAY_BLOCKS)
		return n;
	jgr_trios[n].to    = to;
	jgr_trios[n].from  = from;
	jgr_trios[n].older = older;
	jgr_trios[n].words = words;
	return n + 1;
}

/* The blocks of the pool and the poses @to, @from and @older point to, at
 * the same word of each */
static unsigned jgr_trio_links(unsigned n, u32 to, u32 from, u32 older)
{
	unsigned k;

	for (k = 0; k < JGR_POOL_WORDS; k++)
	{
		const u32 t = rd32(pdc_patch_ram(to + k * 4));
		const u32 f = rd32(pdc_patch_ram(from + k * 4));

		const u32 o = older ? rd32(pdc_patch_ram(older + k * 4)) : 0;

		if (t == f)
			continue;
		if (jgr_pool_block(t) && jgr_pool_block(f))
			n = jgr_trio(n, t, f, o, 0);
		else
			n = jgr_trio(n, t, f, o, 1);
	}
	return n;
}

/* The replay's index @at's table entries of @table, 0 for none */
static u32 jgr_replay_entry(u32 table, u32 at)
{
	return at < JGR_REPLAY_INDEXES ? rd32(pdc_patch_ram(table + at * 4)) : 0;
}

/* The replay's blocks moved for a picture @num / @den of the way through
 * the last step, from pair @undo of the list on */
static unsigned jgr_replay(const jgr_change_t *c, unsigned cn, unsigned num,
		unsigned den, unsigned undo)
{
	const jgr_change_t *at = jgr_find(c, cn, jgr_index(JGR_REPLAY_AT));
	const jgr_change_t *on = jgr_find(c, cn, jgr_index(JGR_REPLAY_ON));
	u32 to, from, older, t, f, o;
	unsigned blocks = 0, n = 0, pn = 0, k, j, e;

	/* (shown before the step and after it, one index on) */
	if (!at || on || !rd32(pdc_patch_ram(JGR_REPLAY_ON)))
		return undo;
	to   = at->to;
	from = at->from;
	if (to >= JGR_REPLAY_INDEXES || from >= JGR_REPLAY_INDEXES
			|| (to != from + 1 && from != to + 1))
		return undo;
	older = from + from - to;

	/* the camera's node, its eye and target */
	t = jgr_replay_entry(JGR_REPLAY_CAMS, to);
	f = jgr_replay_entry(JGR_REPLAY_CAMS, from);
	o = jgr_replay_entry(JGR_REPLAY_CAMS, older);
	if (t && f && rd32(pdc_patch_ram(t)) == rd32(pdc_patch_ram(f)))
	{
		if (o && rd32(pdc_patch_ram(o)) != rd32(pdc_patch_ram(t)))
			o = 0;
		blocks = jgr_trio(blocks, t, f, o, 0);
		if (blocks)
			blocks = jgr_trio_links(blocks, t, f, o);
	}
	/* what is drawn: the two lists, entry by entry, where they draw with
	 * the same function */
	t = jgr_replay_entry(JGR_REPLAY_LISTS, to);
	f = jgr_replay_entry(JGR_REPLAY_LISTS, from);
	o = jgr_replay_entry(JGR_REPLAY_LISTS, older);
	for (e = 0; e < JGR_REPLAY_ENTRIES && jgr_pool_block(t) && jgr_pool_block(f); e++)
	{
		const u32 fn = rd32(pdc_patch_ram(t));
		const u32 ob = o && jgr_pool_block(o) && rd32(pdc_patch_ram(o)) == fn ? o : 0;

		if (rd32(pdc_patch_ram(f)) == fn)
		{
			const unsigned had = blocks;

			blocks = jgr_trio(blocks, t, f, ob, 0);
			if (blocks != had)
				blocks = jgr_trio_links(blocks, t, f, ob);
		}
		t = rd32(pdc_patch_ram(t + 8));
		f = rd32(pdc_patch_ram(f + 8));
		o = ob ? rd32(pdc_patch_ram(o + 8)) : 0;
	}

	/* (in rising order of the blocks, so that the changes are) */
	for (k = 1; k < blocks; k++)
	{
		const jgr_trio_t x = jgr_trios[k];

		for (j = k; j > 0 && jgr_trios[j - 1].to > x.to; j--)
			jgr_trios[j] = jgr_trios[j - 1];
		jgr_trios[j] = x;
	}
	for (k = 0; k < blocks; k++)
	{
		const jgr_trio_t *x = &jgr_trios[k];

		/* (blocks do not overlap: one that does is not one) */
		if ((k + 1 < blocks && x->to + x->words * 4 > jgr_trios[k + 1].to)
				|| n + x->words > JGR_REPLAY_CHANGES)
			continue;
		for (j = 0; j < x->words; j++)
		{
			const u32 index = jgr_index(x->to + j * 4);
			const u32 wt = rd32(pdc_patch_ram(x->to + j * 4));
			const u32 wf = rd32(pdc_patch_ram(x->from + j * 4));
			const u32 wo = x->older ? rd32(pdc_patch_ram(x->older + j * 4)) : wf;

			if (wf != wt)
			{
				jgr_replay_c[n].index = index;
				jgr_replay_c[n].from  = wf;
				jgr_replay_c[n].to    = wt;
				/* (a word the step changed, or the drawing stores to,
				 * is the step's own) */
				jgr_replay_skip[n]    = jgr_find(c, cn, index) != NULL;
				n++;
			}
			if (wo != wf)
			{
				jgr_replay_p[pn].index = index;
				jgr_replay_p[pn].from  = wo;
				jgr_replay_p[pn].to    = wf;
				pn++;
			}
		}
	}
	memset(jgr_replay_kind, 0, n);
	return jgr_move(jgr_replay_c, n, jgr_replay_p, pn, jgr_replay_skip,
			jgr_replay_kind, jgr_replay_before, num, den, undo);
}

/* The state put between the last two steps for a picture; the list has
 * what the turn puts back after it: the words moved. */
static unsigned jgr_between(unsigned num, unsigned den)
{
	const jgr_change_t *c = jgr_changes[jgr_now];
	const jgr_change_t *p = jgr_changes[jgr_now ^ 1];
	const unsigned n  = jgr_count[jgr_now];
	const unsigned pn = jgr_count[jgr_now ^ 1];

	jgr_deny(c, n);
	if (!jgr_kinds)
	{
		memset(jgr_kind, 0, n);
		jgr_kinds = 1;
	}
	return jgr_replay(c, n, num, den,
			jgr_move(c, n, p, pn, jgr_denied, jgr_kind, jgr_before, num, den, 0));
}

/* The turn's code of this file is in memory, and the loop goes to it */
static int jgr_there(void)
{
	return rd32(pdc_patch_ram(JGR_ENTRY)) == JGR_CAVE
		&& rd32(pdc_patch_ram(JGR_CAVE)) == jgr_cave[0];
}

static void jgr_forget(void)
{
	jgr_known    = 0;
	jgr_count[0] = 0;
	jgr_count[1] = 0;
	jgr_kinds    = 0;
}

/* (Expansion RAM Enhancements' sections, below) */
static int jgr_sec_on(void);
static int jgr_cache_on(void);
static void jgr_sec_vblank(void);
static void jgr_sec_settle(void);

static void vblank(unsigned fps)
{
	u8 *ctl = pdc_patch_ram(JGR_CTL);
	const unsigned turns = fps / 30;
	unsigned undo = 0;
	u32 steps, phase;

	if (jgr_sec_on() || jgr_cache_on())
		jgr_sec_vblank();
	/* (the turn's code is there, and no turn is running) */
	if (!fps || !jgr_there())
		return;
	wr32(ctl + CTL_TURNS, turns);
	if (rd32(ctl + CTL_TURN) != 2)
		return;
	steps = rd32(ctl + CTL_STEPS);
	phase = rd32(ctl + CTL_PHASE);
	if (jgr_known == 2 && steps == jgr_steps + 1)
		jgr_note_step();
	else if (jgr_known == 0)
		/* (a frontend that saves or loads a state every frame never gets
		 * further: nothing is copied for it) */
		jgr_known = 1;
	else if (jgr_known == 1 || steps != jgr_steps)
	{
		/* From here: nothing is known of the steps before */
		memcpy(jgr_snap, pdc_patch_ram(JGR_VARS), JGR_VARS_WORDS * 4);
		memcpy(jgr_snap + JGR_VARS_WORDS, pdc_patch_ram(JGR_HEAP),
				(JGR_WORDS - JGR_VARS_WORDS) * 4);
		jgr_count[0] = jgr_count[1] = 0;
		jgr_kinds    = 0;
		jgr_known    = 2;
	}
	jgr_steps = steps;

	/* The turn to come draws, then steps if it is the last before one */
	if (jgr_known == 2 && rd32(pdc_patch_ram(JGR_DRAWS)) != 0 && phase + 1 < turns
			&& rd32(ctl + CTL_TEXT) != steps)
		undo = jgr_between(phase + 1, turns);
	wr32(ctl + CTL_UNDO, undo < JGR_LIST_ROOM ? undo : JGR_LIST_ROOM);
	wr32(ctl + CTL_UNDO2, undo < JGR_LIST_ROOM ? 0 : undo - JGR_LIST_ROOM);
	wr32(ctl + CTL_TURN, 3);
}

/* The words moved for a picture are put back now, whatever the turn is
 * at: the lists' own, and in the journal, where a draw that runs has
 * noted one as it was moved. The turn's code clears a list's count
 * before it reads the list, so a count that is there is of a list
 * nothing is reading. */
static void jgr_put_back(void)
{
	u8 *ctl = pdc_patch_ram(JGR_CTL);
	u32 n = rd32(ctl + CTL_UNDO), n2 = rd32(ctl + CTL_UNDO2);
	u32 entries = rd32(ctl + CTL_JOURNAL);
	u32 i, j;

	if (n > JGR_LIST_ROOM || n2 > JGR_LIST_MAX - JGR_LIST_ROOM)
		return;
	if (n < JGR_LIST_ROOM)
		n2 = 0;
	if (entries > JGR_JOURNAL_ROOM || rd32(ctl + CTL_DRAW) == 0)
		entries = 0;
	for (i = 0; i < n + n2; i++)
	{
		const u8 *pair = jgr_pair_at(i);
		const u32 address = rd32(pair), value = rd32(pair + 4);

		if (jgr_index(address) == JGR_WORDS)
			continue;
		wr32(pdc_patch_ram(address), value);
		for (j = 0; j < entries; j++)
		{
			u8 *entry = pdc_patch_ram(JGR_JOURNAL + j * 8);

			if (rd32(entry) == address)
				wr32(entry + 4, value);
		}
	}
	wr32(ctl + CTL_UNDO, 0);
	wr32(ctl + CTL_UNDO2, 0);
}

static void settle(void)
{
	if (jgr_there())
		jgr_put_back();
	jgr_forget();
	jgr_sec_settle();
}

/* The first version of the turn's code (its control block was at
 * 0x8C004180, its first list at 0x8C0041A0): a state saved with it
 * between two turns is made one of this version's. One saved in the
 * middle of a turn of that code cannot be. */
#define JGR_V1_FIRST 0xD8252F86u
#define JGR_V1_CTL   0x8C004180u
#define JGR_V1_LIST  0x8C0041A0u
#define JGR_V1_ROOM  1996u

static void jgr_from_v1(void)
{
	const u8 *old = pdc_patch_ram(JGR_V1_CTL);
	const u32 turn = rd32(old), phase = rd32(old + 4), steps = rd32(old + 8);
	u32 n = rd32(old + 12), n2 = rd32(old + 16), turns = rd32(old + 20), i;
	u8 *ctl = pdc_patch_ram(JGR_CTL);

	if (rd32(pdc_patch_ram(JGR_ENTRY)) != JGR_CAVE
			|| rd32(pdc_patch_ram(JGR_CAVE)) != JGR_V1_FIRST || turn == 1)
		return;
	if (n > JGR_V1_ROOM)
		n = JGR_V1_ROOM;
	if (n2 > JGR_LIST_MAX - JGR_LIST_ROOM)
		n2 = 0;
	for (i = 0; i < n + n2; i++)
	{
		const u8 *pair = i < n ? pdc_patch_ram(JGR_V1_LIST + i * 8)
			: pdc_patch_ram(JGR_LIST2 + (i - n) * 8);

		if (jgr_index(rd32(pair)) != JGR_WORDS)
			wr32(pdc_patch_ram(rd32(pair)), rd32(pair + 4));
	}
	/* (the tables write this version's code before the next turn) */
	memset(pdc_patch_ram(JGR_CAVE), 0, 0x4000);
	wr32(ctl + CTL_TURN, turn ? 2 : 0);
	wr32(ctl + CTL_PHASE, phase);
	wr32(ctl + CTL_STEPS, steps);
	wr32(ctl + CTL_TURNS, turns);
}

/* A state has been loaded. What is kept here is of another time. With
 * the option off and the state in the turn's code (saved with the option
 * on), that code stays until it has drawn the picture the state's step
 * has not had yet (the game draws after each step; the turn's code
 * before the next): its next turn is that draw alone, and tells trap()
 * when it is over. */
static void loaded(unsigned fps)
{
	const int in_code = rd32(pdc_patch_ram(JGR_ENTRY)) == JGR_CAVE;

	jgr_forget();
	jgr_sec_settle();
	jgr_from_v1();
	if (jgr_there())
		jgr_put_back();
	if (in_code)
		wr32(pdc_patch_ram(JGR_CTL + CTL_LEAVE), fps ? 0 : 1);
	if (!fps)
		jgr_leave(in_code);
}

/* ---- the traps ---- */

/* Main memory at @address, whichever way the SH4 names it; NULL for
 * anything else */
static u8 *jgr_ram(u32 address)
{
	if ((address & 0x1C000000u) != 0x0C000000u || (address >> 29) >= 6
			|| ((address >> 29) != 0 && (address >> 29) < 4))
		return NULL;
	return pdc_patch_ram(0x8C000000u | (address & 0x00FFFFFFu));
}

/* The words @size bytes at @address are in, as they are, to the journal
 * while a draw runs */
static void jgr_journal(u32 address, u32 size)
{
	u8 *ctl = pdc_patch_ram(JGR_CTL);
	u32 a;

	if (rd32(ctl + CTL_DRAW) == 0)
		return;
	address = 0x8C000000u | (address & 0x00FFFFFFu);
	for (a = address & ~3u; a < address + size; a += 4)
	{
		const u32 n = rd32(ctl + CTL_JOURNAL);
		u8 *entry;

		if (n >= JGR_JOURNAL_ROOM)
		{
			/* (no room: this draw keeps all it did) */
			wr32(ctl + CTL_TAINT, 1);
			wr32(ctl + CTL_LOST, rd32(ctl + CTL_LOST) + 1);
			return;
		}
		entry = pdc_patch_ram(JGR_JOURNAL + n * 8);
		wr32(entry, a);
		wr32(entry + 4, rd32(pdc_patch_ram(a)));
		wr32(ctl + CTL_JOURNAL, n + 1);
	}
}

/* Whether @op is a store this file can make, and to where, how wide and
 * of what */
static int jgr_store_of(const Sh4Context *cpu, u16 op, u32 *address, u32 *size, u32 value[2])
{
	const u32 n = (op >> 8) & 15, m = (op >> 4) & 15, d = op & 15;

	switch (op >> 12)
	{
		case 0x0:   /* mov.b/w/l Rm,@(R0,Rn) */
			if (d < 4 || d > 6)
				return 0;
			*address = cpu->r[n] + cpu->r[0];
			*size    = 1u << (d - 4);
			value[0] = cpu->r[m];
			return 1;
		case 0x1:   /* mov.l Rm,@(disp,Rn) */
			*address = cpu->r[n] + d * 4;
			*size    = 4;
			value[0] = cpu->r[m];
			return 1;
		case 0x2:   /* mov.b/w/l Rm,@Rn */
			if (d > 2)
				return 0;
			*address = cpu->r[n];
			*size    = 1u << d;
			value[0] = cpu->r[m];
			return 1;
		case 0x8:   /* mov.b/w R0,@(disp,Rn) */
			if (n > 1)
				return 0;
			*address = cpu->r[m] + d * (n + 1);
			*size    = n + 1;
			value[0] = cpu->r[0];
			return 1;
		case 0xF:   /* fmov FRm,@Rn and @(R0,Rn); a pair of them (DRm, or
		             * XDm for odd m) while moves are of pairs */
			if (d != 0xA && d != 7)
				return 0;
			*address = cpu->r[n] + (d == 7 ? cpu->r[0] : 0);
			if (cpu->fpscr.SZ)
			{
				*size = 8;
				memcpy(value, &cpu->xffr[(m & 1) ? (m & 14) : 16 + m], 8);
			}
			else
			{
				*size = 4;
				memcpy(value, &cpu->xffr[16 + m], 4);
			}
			return 1;
		default:
			return 0;
	}
}

static int jgr_store(Sh4Context *cpu, u16 op)
{
	u32 address, size, value[2];
	u8 *to;

	if (!jgr_store_of(cpu, op, &address, &size, value))
		return 0;
	to = jgr_ram(address);
	if (to && jgr_ram(address + size - 1))
	{
		jgr_journal(address, size);
		if (size >= 4)
		{
			wr32(to, value[0]);
			if (size == 8)
				wr32(to + 4, value[1]);
		}
		else
		{
			to[0] = (u8)value[0];
			if (size == 2)
				to[1] = (u8)(value[0] >> 8);
		}
	}
	else if (size == 8)
	{
		WriteMem32_nommu(address, value[0]);
		WriteMem32_nommu(address + 4, value[1]);
	}
	else if (size == 4)
		WriteMem32_nommu(address, value[0]);
	else if (size == 2)
		WriteMem16_nommu(address, (u16)value[0]);
	else
		WriteMem8_nommu(address, (u8)value[0]);
	return 1;
}

/* Where the branch @op at @pc goes (its delay slot comes first), 0 if it
 * is not one this file can make; *@link: it is a call */
static u32 jgr_branch_of(const Sh4Context *cpu, u16 op, u32 pc, int *link)
{
	const u32 n = (op >> 8) & 15;

	*link = 0;
	if ((op & 0xF0FFu) == 0x400Bu)   /* jsr @Rn */
	{
		*link = 1;
		return cpu->r[n];
	}
	if ((op & 0xF0FFu) == 0x402Bu)   /* jmp @Rn */
		return cpu->r[n];
	if (op == 0x000Bu)               /* rts */
		return cpu->pr;
	if ((op & 0xE000u) == 0xA000u)   /* bra, bsr */
	{
		const u32 disp = (op & 0x800u) ? (op | 0xFFFFF000u) : (op & 0xFFFu);

		*link = (op & 0x1000u) != 0;
		return pc + 4 + disp * 2;
	}
	if ((op & 0xFD00u) == 0x8D00u)   /* bt/s, bf/s */
	{
		const u32 disp = (op & 0x80u) ? (op | 0xFFFFFF00u) : (op & 0xFFu);
		const int taken = (op & 0x0200u) ? !cpu->sr.T : cpu->sr.T;

		return taken ? pc + 4 + disp * 2 : pc + 4;
	}
	return 0;
}

/* @pr is in code whose every store to the game's memory is a trap */
static int jgr_owns(u32 pr)
{
	size_t i;

	for (i = 0; i < sizeof(jgr_owned) / sizeof(jgr_owned[0]); i++)
		if (pr >= jgr_owned[i].begin && pr < jgr_owned[i].end)
			return 1;
	return 0;
}

static const jgr_site_t *jgr_site(u32 pc)
{
	size_t lo = 0, hi = JGR_SITES;

	while (lo < hi)
	{
		const size_t mid = (lo + hi) / 2;

		if (jgr_sites[mid].pc < pc)
			lo = mid + 1;
		else
			hi = mid;
	}
	return lo < JGR_SITES && jgr_sites[lo].pc == pc ? &jgr_sites[lo] : NULL;
}

/* ---- Expansion RAM Enhancements: the disc's sectors kept ----
 *
 * The game reads the disc through the BIOS's GD-ROM calls, each by a
 * wrapper of its own (0x8C282808 gdGdcReqCmd, 0x8C28281C gdGdcGetCmdStat,
 * jumping through the vector at 0x8C0000BC): a file is read by one
 * command, 0x11 (DMA read: its first sector, how many, where to; the BIOS
 * gives an id), and polled with GetCmdStat until it says 2 (done: the
 * status 0, 0, the bytes moved, 0; 1 and the bytes so far while it goes).
 * With the option ReqCmd's wrapper's first instruction (mov #0,r6) is a
 * trap, and GetCmdStat's wrapper jumps to code of the cache's in place of
 * the BIOS, which calls the BIOS and goes on as the wrapper would (a trap
 * on every poll would cost the SH4 100 cycles a poll, and the game's turn
 * would come out otherwise):
 *  - a read whose sectors are all kept is done at once: they are copied
 *    to where the game wants them, and the game is given an id of the
 *    cache's (0x7FFF0000 and up), which GetCmdStat reports done, as the
 *    BIOS does, the next time it is asked; the drive is not used;
 *  - any other read goes to the BIOS, with the place the wrapper returns
 *    to pushed on the game's stack and the wrapper made to return through
 *    a trap of the cache's (0x8C170060), which notes the BIOS's id and the
 *    read; when GetCmdStat says a noted read is done, a trap in its code
 *    (0x8C170096) keeps the read's sectors, as the BIOS left them.
 * What is kept is in memory the game never uses, in sectors: a ring of
 * the files' (main memory past the graphics library's polygons, 0x0D810000
 * to 0x0E000000; 3.5 MB of video memory from 8 MB; sound memory from 2 MB
 * to 6 MB: 15.4 MB), a ring of the music's (the .ADX files the game
 * streams: sound memory from 6 MB, 2 MB), each filled in turn and the
 * oldest given up first, a read served from the older half of its ring
 * kept again at the head, a read that goes on from the last one kept the
 * same entry; and the cities'
 * units (below: the top 4.5 MB of video memory), each in a place of its
 * own. The list of what is where at 0x0D800000. Which files are music
 * the disc's own directory says (JGR_DISC_HEAD). All of it is in a
 * state: a state with nothing kept (one of the machine without the
 * memory) starts with nothing. The disc does not change, so a sector
 * kept is the sector. */
#define JGR_GD_REQ       0x8C282808u
#define JGR_GD_VECTOR    0x8C0000BCu
#define JGR_GD_OWN       0xE600u
#define JGR_GD_REQ_RET   0x8C170060u
/* gdGdcGetCmdStat's word with the BIOS's vector's place, and the code it
 * is sent to (in place of the vector): what it is for an id of the
 * cache's (a trap), and the trap it comes to when the BIOS says a read
 * is done */
#define JGR_GD_STAT_VEC  0x8C28282Cu
#define JGR_GD_STAT_CODE 0x8C170080u
#define JGR_GD_STAT_WORDS 12u
#define JGR_GD_STAT_DONE 0x8C170096u
#define JGR_GD_STAT_FAKE 0x8C1700A0u
#define JGR_GD_STAT_PTR  0x8C1700ACu
#define JGR_GD_DMAREAD   0x11u
/* (cave_stat: mov.l l_fake,r0 / cmp/hs r0,r4 / bt fake / sts.l pr,@-r15 /
 * mov.l r4,@-r15 / mov.l l_vec,r0 / mov.l @r0,r0 / jsr @r0 / nop /
 * cmp/eq #2,r0 / bf out / trap (done) / out: mov.l @r15+,r4 /
 * lds.l @r15+,pr / rts / nop / fake: trap; l_fake 0x7FFF0000, l_vec
 * 0x8C0000BC, and its own address, which the wrapper's word points at) */
static const u32 jgr_gd_stat[JGR_GD_STAT_WORDS] =
{
	0x3402D008u, 0x4F22890Cu, 0xD0072F46u, 0x400B6002u, 0x88020009u, 0x085B8B00u,
	0x4F2664F6u, 0x0009000Bu, 0x0009085Bu, 0x7FFF0000u, 0x8C0000BCu, 0x8C170080u
};
#define JGR_GD_DONE      2u
#define JGR_GD_FAKE      0x7FFF0000u

#define JGR_KEEP_HEAD    0x8D800000u
/* (the third layout: files, music and the cities' units in rings of
 * their own; a list of another layout is dropped) */
#define JGR_KEEP_MAGIC   0x4A47524Eu
#define JGR_KEEP_PENDING 8u
#define JGR_KEEP_FAKES   8u
#define JGR_KEEP_ENTRIES 2048u
/* the list: +0 the magic (anything else: nothing kept), +4 the next
 * sector of the files' ring to fill, +8 the next id of the cache's, +12
 * the next entry to fill; +16 the reads at the BIOS (id, first sector,
 * how many, where to); +144 the cache's ids not yet reported done (id,
 * bytes); +208 the next sector of the music's ring; +212 1 once the
 * cities' units are in the list; +240 counts: reads done from what is
 * kept, their sectors, reads kept, their sectors; +256 the entries
 * (first sector, how many, where kept, 1 in a ring, 2 a city's unit) */
#define KEEP_COUNTS      240u
#define KEEP_NEXT        4u
#define KEEP_ID          8u
#define KEEP_ENTRY       12u
#define KEEP_PENDING     16u
#define KEEP_FAKES       144u
#define KEEP_MUSIC_NEXT  208u
#define KEEP_PINNED      212u
#define KEEP_ENTRIES     256u
/* The slots, 2048 bytes each: the files' ring (main memory past the
 * polygons, video memory from 8 MB to the units, sound memory from 2 MB
 * to 6 MB), the music's (sound memory from 6 MB) and the cities' units
 * (the top 4.5 MB of video memory) */
#define JGR_KEEP_RAM     0x8D810000u
#define JGR_KEEP_RAM_SLOTS ((0x8E000000u - JGR_KEEP_RAM) / 2048u)
#define JGR_KEEP_VRAM    0x00800000u
#define JGR_KEEP_VRAM_SLOTS (0x00380000u / 2048u)
#define JGR_KEEP_ARAM    0x00200000u
#define JGR_KEEP_ARAM_SLOTS (0x00400000u / 2048u)
#define JGR_KEEP_SLOTS   (JGR_KEEP_RAM_SLOTS + JGR_KEEP_VRAM_SLOTS + JGR_KEEP_ARAM_SLOTS)
#define JGR_KEEP_MUSIC   0x00600000u
#define JGR_KEEP_MUSIC_SLOTS (0x00200000u / 2048u)
#define JGR_KEEP_UNIT0   (JGR_KEEP_SLOTS + JGR_KEEP_MUSIC_SLOTS)
#define JGR_SEC_VRAM      0x00B80000u
#define JGR_SEC_VRAM_SIZE 0x00480000u
#define JGR_KEEP_UNIT_SLOTS (JGR_SEC_VRAM_SIZE / 2048u)

/* What the title keeps of the disc, from the list of its files the core
 * makes when a disc is put in (patch_disc.c): +0 magic, +4 the step (0
 * the list not looked at yet, 3 the archives' tables being read, 4 done),
 * +20 the game's directory's first sector and size, +28 sectors read
 * from the disc by the core, +32 sectors of the game's reads sent to the
 * BIOS (the drive), +36 the archives found (bits), +40 the .ADX files
 * found, +44 sectors of music sent to the BIOS, +48 the archives (first
 * sector, bytes, 8 each), +128 the .ADX files (first sector, past the
 * last, 256 of them); step 5: the directory not found (a disc with no
 * list). (A state of before the core's list has steps 1 and 2, of the
 * title's own walk of the directory: nothing more is found for it.) */
#define JGR_DISC_HEAD    0x8D80F000u
#define JGR_DISC_MAGIC   0x4A475244u
#define DISC_STEP        4u
#define DISC_DIR         20u
#define DISC_READ        28u
#define DISC_BIOS        32u
#define DISC_FOUND       36u
#define DISC_ADX_N       40u
#define DISC_MUSIC       44u
#define DISC_FILES       48u
#define DISC_ADX         128u
#define JGR_DISC_ADX_MAX 256u
/* the game's archives of the cities' units, by the game's number for
 * each (its lists of files have them so): the directory's names */
static const struct { u32 id; const char *name; } jgr_disc_files[] =
{
	{0x08u, "STAGE1TXP_AREA2.AFS"}, {0x09u, "STAGE1TXP_AREA3.AFS"}, {0x0Au, "STAGE1TXP_AREA4.AFS"},
	{0x0Du, "STAGE2TXP_AREA1.AFS"}, {0x0Fu, "STAGE2TXP_AREA3.AFS"}, {0x13u, "STAGE3TXP_ZONE1.AFS"},
	{0x14u, "STAGE3TXP_ZONE2.AFS"}
};
#define JGR_DISC_FILES (sizeof(jgr_disc_files) / sizeof(jgr_disc_files[0]))
static u8 jgr_sec_sector[2048];

static u8 *jgr_disc_head(void)
{
	u8 *d = pdc_patch_ram(JGR_DISC_HEAD);

	if (rd32(d) != JGR_DISC_MAGIC)
	{
		memset(d, 0, 0x1000);
		wr32(d, JGR_DISC_MAGIC);
	}
	return d;
}

/* Whether [fad, fad + n) begins in an .ADX file (streamed music) */
static int jgr_keep_music(u32 fad, u32 n)
{
	const u8 *d = pdc_patch_ram(JGR_DISC_HEAD);
	u32 i, k;

	(void)n;
	if (rd32(d) != JGR_DISC_MAGIC)
		return 0;
	k = rd32(d + DISC_ADX_N);
	for (i = 0; i < k && i < JGR_DISC_ADX_MAX; i++)
		if (fad >= rd32(d + DISC_ADX + i * 8) && fad < rd32(d + DISC_ADX + i * 8 + 4))
			return 1;
	return 0;
}

/* where kept sector @slot is, NULL for none */
static u8 *jgr_keep_slot(u32 slot)
{
	if (slot < JGR_KEEP_RAM_SLOTS)
		return pdc_patch_ram(JGR_KEEP_RAM + slot * 2048u);
	slot -= JGR_KEEP_RAM_SLOTS;
	if (slot < JGR_KEEP_VRAM_SLOTS)
		return pdc_patch_vram(JGR_KEEP_VRAM + slot * 2048u, 2048u);
	slot -= JGR_KEEP_VRAM_SLOTS;
	if (slot < JGR_KEEP_ARAM_SLOTS)
		return pdc_patch_aram(JGR_KEEP_ARAM + slot * 2048u, 2048u);
	slot -= JGR_KEEP_ARAM_SLOTS;
	if (slot < JGR_KEEP_MUSIC_SLOTS)
		return pdc_patch_aram(JGR_KEEP_MUSIC + slot * 2048u, 2048u);
	slot -= JGR_KEEP_MUSIC_SLOTS;
	if (slot < JGR_KEEP_UNIT_SLOTS)
		return pdc_patch_vram(JGR_SEC_VRAM + slot * 2048u, 2048u);
	return NULL;
}

/* the game's memory a read of @n sectors goes to, NULL for other memory */
static u8 *jgr_keep_buffer(u32 buf, u32 n)
{
	const u32 at = buf & 0x1FFFFFFFu;

	if (at < 0x0C000000u || at >= 0x0C000000u + RAM_SIZE || n > (0x0C000000u + RAM_SIZE - at) / 2048u)
		return NULL;
	return pdc_patch_ram(at | 0x80000000u);
}

/* the list, made empty if it is not one */
static u8 *jgr_keep_list(void)
{
	u8 *h = pdc_patch_ram(JGR_KEEP_HEAD);

	if (rd32(h) != JGR_KEEP_MAGIC)
	{
		memset(h, 0, KEEP_ENTRIES + JGR_KEEP_ENTRIES * 16u);
		wr32(h, JGR_KEEP_MAGIC);
		wr32(h + KEEP_ID, JGR_GD_FAKE);
	}
	return h;
}

/* the entry that has all of [fad, fad + n), NULL for none */
static u8 *jgr_keep_find(u8 *h, u32 fad, u32 n)
{
	u32 i;

	for (i = 0; i < JGR_KEEP_ENTRIES; i++)
	{
		u8 *e = h + KEEP_ENTRIES + i * 16u;

		if (rd32(e + 12) && fad >= rd32(e) && fad + n <= rd32(e) + rd32(e + 4))
			return e;
	}
	return NULL;
}

/* A new entry: one not in use, else the oldest given up (never a city's
 * unit's) */
static u8 *jgr_keep_entry(u8 *h)
{
	u32 i = rd32(h + KEEP_ENTRY), k;
	u8 *e = NULL;

	for (k = 0; k < JGR_KEEP_ENTRIES; k++)
	{
		e = h + KEEP_ENTRIES + ((i + k) % JGR_KEEP_ENTRIES) * 16u;
		if (rd32(e + 12) == 0)
		{
			wr32(h + KEEP_ENTRY, (i + k + 1) % JGR_KEEP_ENTRIES);
			return e;
		}
	}
	for (k = 0; k < JGR_KEEP_ENTRIES; k++, i++)
	{
		e = h + KEEP_ENTRIES + (i % JGR_KEEP_ENTRIES) * 16u;
		if (rd32(e + 12) != 2)
			break;
	}
	wr32(h + KEEP_ENTRY, (i + 1) % JGR_KEEP_ENTRIES);
	return e;
}

/* (a city's unit the read is, read whole by the game: section kept) */
static int jgr_sec_took(u32 fad, u32 n, const u8 *from);

/* [fad, fad + n) from what is kept (in one entry or more) to @to, NULL
 * to ask only: whether it was all kept */
static int jgr_keep_copy(u8 *h, u32 fad, u32 n, u8 *to)
{
	u32 pass, i, k, run;

	if (n == 0)
		return 0;
	for (pass = to ? 0 : 1; pass < 2; pass++)
		for (i = 0; i < n; i += run)
		{
			const u8 *e = jgr_keep_find(h, fad + i, 1);
			u32 first;

			if (!e)
				return 0;
			first = rd32(e + 8) + (fad + i - rd32(e));
			run   = rd32(e) + rd32(e + 4) - (fad + i);
			if (run > n - i)
				run = n - i;
			for (k = 0; k < run; k++)
			{
				const u8 *slot = jgr_keep_slot(first + k);

				if (!slot)
					return 0;
				if (pass == 1 && to && to + (i + k) * 2048u != slot)
					memcpy(to + (i + k) * 2048u, slot, 2048u);
			}
		}
	return 1;
}

/* [fad, fad + n) from @from kept in its ring (music's or the files'),
 * at the ring's head */
static void jgr_keep_store(u8 *h, u32 fad, u32 n, const u8 *from)
{
	const int music = jgr_keep_music(fad, n);
	const u32 base = music ? JGR_KEEP_SLOTS : 0, size = music ? JGR_KEEP_MUSIC_SLOTS : JGR_KEEP_SLOTS;
	const u32 next = music ? KEEP_MUSIC_NEXT : KEEP_NEXT;
	u32 head, i;
	u8 *e;

	if (n == 0 || n > size)
		return;
	head = rd32(h + next);
	if (head >= size)
		head = 0;
	/* (to the ring's end, and the rest from its start) */
	if (head + n > size)
	{
		const u32 k = size - head;

		jgr_keep_store(h, fad, k, from);
		jgr_keep_store(h, fad + k, n - k, from + k * 2048u);
		return;
	}
	/* (what the sectors are to go over is given up) */
	for (i = 0; i < JGR_KEEP_ENTRIES; i++)
	{
		e = h + KEEP_ENTRIES + i * 16u;
		if (rd32(e + 12) == 1 && rd32(e + 8) < base + head + n && rd32(e + 8) + rd32(e + 4) > base + head)
			wr32(e + 12, 0);
	}
	for (i = 0; i < n; i++)
	{
		u8 *slot = jgr_keep_slot(base + head + i);

		if (!slot)
			return;
		memcpy(slot, from + i * 2048u, 2048u);
	}
	/* (a read that goes on from the last one kept, there: the same entry) */
	e = h + KEEP_ENTRIES + ((rd32(h + KEEP_ENTRY) + JGR_KEEP_ENTRIES - 1) % JGR_KEEP_ENTRIES) * 16u;
	if (rd32(e + 12) == 1 && rd32(e) + rd32(e + 4) == fad && rd32(e + 8) + rd32(e + 4) == base + head)
		wr32(e + 4, rd32(e + 4) + n);
	else
	{
		e = jgr_keep_entry(h);
		wr32(e, fad);
		wr32(e + 4, n);
		wr32(e + 8, base + head);
		wr32(e + 12, 1);
	}
	wr32(h + next, head + n);
}

/* the sectors a read put at @buf kept: a city's unit's to its place,
 * music in its ring, the rest in the files' */
static void jgr_keep_put(u8 *h, u32 fad, u32 n, u32 buf)
{
	u8 *to = jgr_keep_buffer(buf, n);

	if (!to || n == 0 || jgr_keep_copy(h, fad, n, NULL) || jgr_sec_took(fad, n, to))
		return;
	jgr_keep_store(h, fad, n, to);
	wr32(h + KEEP_COUNTS + 8, rd32(h + KEEP_COUNTS + 8) + 1);
	wr32(h + KEEP_COUNTS + 12, rd32(h + KEEP_COUNTS + 12) + n);
}

/* A read served from what is kept: if it is in the older half of its
 * ring, kept again at the head (from where it was served to), its old
 * place given up - what is read again stays, what is not goes first */
static void jgr_keep_fresh(u8 *h, u32 fad, u32 n, const u8 *from)
{
	u8 *e = jgr_keep_find(h, fad, n);
	u32 base, size, head, at;

	if (!e || rd32(e + 12) != 1)
		return;
	at = rd32(e + 8);
	if (at >= JGR_KEEP_SLOTS)
	{
		base = JGR_KEEP_SLOTS;
		size = JGR_KEEP_MUSIC_SLOTS;
		head = rd32(h + KEEP_MUSIC_NEXT);
	}
	else
	{
		base = 0;
		size = JGR_KEEP_SLOTS;
		head = rd32(h + KEEP_NEXT);
	}
	if (n > size / 4u || (base + head + size - at) % size < size / 2u)
		return;
	/* (the old place: the entry less what was served - its first or last
	 * sectors, or its middle, the entry then two) */
	if (rd32(e) == fad && rd32(e + 4) == n)
		wr32(e + 12, 0);
	else if (rd32(e) == fad)
	{
		wr32(e, fad + n);
		wr32(e + 4, rd32(e + 4) - n);
		wr32(e + 8, at + n);
	}
	else if (rd32(e) + rd32(e + 4) == fad + n)
		wr32(e + 4, rd32(e + 4) - n);
	else
	{
		/* (its middle: what is after it an entry of its own) */
		const u32 end = rd32(e) + rd32(e + 4);
		u8 *f;

		wr32(e + 4, fad - rd32(e));
		f = jgr_keep_entry(h);
		wr32(f, fad + n);
		wr32(f + 4, end - (fad + n));
		wr32(f + 8, at + (fad + n - rd32(e)));
		wr32(f + 12, 1);
	}
	jgr_keep_store(h, fad, n, from);
}

static int jgr_keep_get(u8 *h, u32 fad, u32 n, u32 buf)
{
	u8 *to = jgr_keep_buffer(buf, n);

	if (!jgr_keep_copy(h, fad, n, to))
		return 0;
	jgr_keep_fresh(h, fad, n, to);
	wr32(h + KEEP_COUNTS, rd32(h + KEEP_COUNTS) + 1);
	wr32(h + KEEP_COUNTS + 4, rd32(h + KEEP_COUNTS + 4) + n);
	return 1;
}

static void jgr_push(Sh4Context *cpu, u32 v)
{
	cpu->r[15] -= 4;
	wr32(pdc_patch_ram(cpu->r[15]), v);
}

static u32 jgr_pop(Sh4Context *cpu)
{
	const u32 v = rd32(pdc_patch_ram(cpu->r[15]));

	cpu->r[15] += 4;
	return v;
}

/* The wrapper's call of the BIOS, returning through @back */
static void jgr_gd_bios(Sh4Context *cpu, u32 function, u32 back)
{
	cpu->r[6] = 0;
	cpu->r[7] = function;
	cpu->pr   = back;
	cpu->pc   = rd32(pdc_patch_ram(JGR_GD_VECTOR));
}

static int jgr_gd_trap(u32 pc, Sh4Context *cpu)
{
	u8 *h = jgr_keep_list();
	u32 i;

	if (pc == JGR_GD_REQ)
	{
		const u32 cmd = cpu->r[4], par = cpu->r[5];
		u32 fad = 0, n = 0, buf = 0;

		if (cmd == JGR_GD_DMAREAD && (par & 0xFC000000u) == 0x8C000000u)
		{
			fad = rd32(pdc_patch_ram(par));
			n   = rd32(pdc_patch_ram(par + 4));
			buf = rd32(pdc_patch_ram(par + 8));
		}
		if (n && jgr_keep_get(h, fad, n, buf))
		{
			/* done: an id of the cache's, reported done when asked */
			u8 *f = h + KEEP_FAKES;
			const u32 id = rd32(h + KEEP_ID);

			for (i = 0; i + 1 < JGR_KEEP_FAKES && rd32(f + i * 8u) != 0; i++)
				;
			wr32(f + i * 8u, id);
			wr32(f + i * 8u + 4, n * 2048u);
			wr32(h + KEEP_ID, id + 1 >= 0x80000000u ? JGR_GD_FAKE : id + 1);
			cpu->r[0] = id;
			cpu->pc   = cpu->pr;
			return 1;
		}
		/* to the BIOS, the read noted (0 sectors: none), and counted */
		if (n)
		{
			u8 *d = jgr_disc_head();

			wr32(d + DISC_BIOS, rd32(d + DISC_BIOS) + n);
			if (jgr_keep_music(fad, n))
				wr32(d + DISC_MUSIC, rd32(d + DISC_MUSIC) + n);
		}
		jgr_push(cpu, cpu->pr);
		jgr_push(cpu, buf);
		jgr_push(cpu, n);
		jgr_push(cpu, fad);
		jgr_gd_bios(cpu, 0, JGR_GD_REQ_RET);
		return 1;
	}
	if (pc == JGR_GD_REQ_RET)
	{
		const u32 fad = jgr_pop(cpu), n = jgr_pop(cpu), buf = jgr_pop(cpu);
		u8 *p = h + KEEP_PENDING;

		cpu->pr = jgr_pop(cpu);
		cpu->pc = cpu->pr;
		if (n && cpu->r[0] != 0 && cpu->r[0] != 0xFFFFFFFFu)
		{
			/* (the oldest noted given up for it, if all are taken) */
			for (i = 0; i < JGR_KEEP_PENDING && rd32(p + i * 16u + 8) != 0; i++)
				;
			if (i == JGR_KEEP_PENDING)
			{
				memmove(p, p + 16, (JGR_KEEP_PENDING - 1) * 16u);
				i = JGR_KEEP_PENDING - 1;
			}
			wr32(p + i * 16u, cpu->r[0]);
			wr32(p + i * 16u + 4, fad);
			wr32(p + i * 16u + 8, n);
			wr32(p + i * 16u + 12, buf);
		}
		return 1;
	}
	if (pc == JGR_GD_STAT_FAKE)
	{
		/* an id of the cache's: done, and forgotten; another, no request */
		u8 *f = h + KEEP_FAKES;

		cpu->r[0] = 0;
		for (i = 0; i < JGR_KEEP_FAKES; i++)
			if (rd32(f + i * 8u) != 0 && rd32(f + i * 8u) == cpu->r[4])
			{
				u8 *st = (cpu->r[5] & 0xFC000000u) == 0x8C000000u ? pdc_patch_ram(cpu->r[5]) : NULL;

				if (st)
				{
					wr32(st, 0);
					wr32(st + 4, 0);
					wr32(st + 8, rd32(f + i * 8u + 4));
					wr32(st + 12, 0);
				}
				memmove(f + i * 8u, f + i * 8u + 8, (JGR_KEEP_FAKES - 1 - i) * 8u);
				memset(f + (JGR_KEEP_FAKES - 1) * 8u, 0, 8);
				cpu->r[0] = JGR_GD_DONE;
				break;
			}
		cpu->pc = cpu->pr;
		return 1;
	}
	if (pc == JGR_GD_STAT_DONE)
	{
		/* the BIOS says read @r15 is done: kept, if it is noted */
		const u32 id = rd32(pdc_patch_ram(cpu->r[15]));
		u8 *p = h + KEEP_PENDING;

		for (i = 0; i < JGR_KEEP_PENDING; i++)
			if (rd32(p + i * 16u + 8) != 0 && rd32(p + i * 16u) == id)
			{
				jgr_keep_put(h, rd32(p + i * 16u + 4), rd32(p + i * 16u + 8), rd32(p + i * 16u + 12));
				memmove(p + i * 16u, p + i * 16u + 16, (JGR_KEEP_PENDING - 1 - i) * 16u);
				memset(p + (JGR_KEEP_PENDING - 1) * 16u, 0, 16);
				break;
			}
		cpu->pc = pc + 2;
		return 1;
	}
	return 0;
}


/* whether a file of that name is an ADX stream */
static int jgr_disc_adx(const char *name)
{
	const size_t len = strlen(name);

	return len > 4 && memcmp(name + len - 4, ".ADX", 4) == 0;
}

/* ---- Fast I/O Enhancements: a file's read done at once ----
 *
 * The game's files are read by the file library's gdFsReqRd32
 * (0x8C2851F8: a handle, how many sectors, where to), which CRI's file
 * server calls from the vertical blank's interrupt: it asks the drive
 * for the sectors (the handle's file's first sector and its place in
 * it), notes the request's id in the handle and returns; the library's
 * own server, a vertical blank later and every one after, asks the BIOS
 * how the request goes, and when it is done moves the handle on (its
 * place, the bytes read, its status done). With the option the
 * instruction that takes the drive's read from the library's table
 * (0x8C28527E, mov.l @(4,r3),r1) is a trap: a read that does not begin
 * in a stream is done in the call, one copy from the image to where the
 * game wants it (pdc_patch_fast_io_read(); from what Expansion RAM
 * Enhancements keeps, where it keeps it), and the handle is left as the
 * library's server leaves it when the drive has done: nothing is under
 * way when gdFsReqRd32 returns, and no state can be saved in the middle
 * of a read. The rest runs as ever: the library's purge of the SH4's
 * cache over the buffer, which the drive's read ends with, then the
 * routine from past its request (the BIOS's server called once, the
 * interrupts' mask put back, the sectors asked for returned). Left to the game's own routine, and so to the drive: the
 * streams (the .ADX files and the ADX pieces of the sound archives, whose
 * sectors are listed when the content starts - jgr_streams, from the
 * disc's list of files and the archives' tables: the same for the same
 * disc, and not in a state), a handle with a function to call at the
 * end, a read that is not by DMA, memory that is not main memory,
 * sectors the volume does not have, and a disc that is not an image.
 * Counts, for the tests, in memory the game never uses (JGR_FAST_HEAD):
 * +0 magic, +4 reads done at once, +8 their sectors, +12 reads left to
 * the drive, +16 their sectors, +20 reads checked against the drive
 * (the tests' own value, below), +24 those that were not the same. */
#define JGR_FAST_SITE    0x8C28527Eu
#define JGR_FAST_OWN     0x5131u   /* mov.l @(4,r3),r1 */
#define JGR_FAST_DONE    0x8C2852A2u
/* the library's purge of the cache over a buffer (r4, and r5 bytes): of
 * one that begins on a line of the cache, and of any other */
#define JGR_FAST_PURGE     0x8C28BB32u
#define JGR_FAST_PURGE_ANY 0x8C28BD8Eu
/* (the tests' own value: the read is made at once and then by the drive
 * as well, and when the library's server finds the drive has done -
 * 0x8C2836CC, mov.l @r10,r3 - what the drive left is compared with what
 * was there) */
#define JGR_FAST_CHECK   0x8C2836CCu
#define JGR_FAST_CHECK_OWN 0x63A2u /* mov.l @r10,r3 */
/* CRI's file library above it (ADXF): a read begun (0x8C298C16) is taken
 * a step at each vertical blank by its server (0x8C298DA4, a handle) and
 * the one below (0x8C29A174, a handle: the request, then what it read),
 * and the game's loader looks once a turn. The instruction of the read
 * past its start, the interrupts still masked (0x8C298CE4, mov.l
 * 0x8C298DEC,r3), is a trap: the servers' own steps for that handle are
 * called from there, in the vertical blank's order, each coming back to
 * it, until the handle reads done or a step leaves the read to the drive.
 * ADXF's handle: +1 its status (2 reading), +2 a queue of the caller's,
 * +4 the handle below, +8 the queue. The one below: +1 its status, +2 a
 * request under way, +8 the file library's handle. */
/* (a read is ended in the call only while the load is all that goes on:
 * the loading screen up, object 11 of the table at 0x8C2E7114, where the
 * game's loader, 0x8C0166F4, takes twenty steps a turn and not one, and
 * no stage being built, object 28, whose builder makes the stage's
 * figures by the clock while its files load. Anywhere else a load ended
 * sooner would come before what the game does by the clock meanwhile,
 * and leave the game's memory laid out as no drive leaves it) */
#define JGR_LOAD_SCREEN    0x8C2E7140u
#define JGR_LOAD_BUILDER   0x8C2E7184u
#define JGR_FAST_READ      0x8C298CE4u
#define JGR_FAST_READ_OWN  0xD341u
#define JGR_FAST_READ_R3   0x8C298DECu
#define JGR_ADXF_STEP      0x8C298DA4u
#define JGR_GDCI_STEP      0x8C29A174u
/* The notice of no memory card, at the start (0x8C0245F0, its state 1
 * at 0x8C02464A, mov.l 0x8C024744,r0): shown when neither card answers,
 * and a card being read into the library's tables (its drive's word at
 * 0x8C33C738 + 64 a drive + 4) does not answer. The drive's pace always
 * had that over before the game asked: asked sooner, it waits a turn. */
#define JGR_FAST_CARD      0x8C02464Au
#define JGR_FAST_CARD_OWN  0xD03Eu
#define JGR_FAST_CARD_R0   0x8C024744u
#define JGR_FAST_CARD_WAIT 0x8C02473Au
#define JGR_CARD_BUSY      0x8C33C73Cu
#define JGR_FAST_HEAD    0x8C171000u
#define JGR_FAST_MAGIC   0x4A475246u
#define FAST_DONE        4u
#define FAST_LEFT        12u
#define FAST_CHECKED     20u
#define FAST_NOTE        32u       /* the read being checked: where, bytes, sum */
#define FAST_STEPS       44u       /* the servers' steps called for the read under way */
#define FAST_ENDED       48u       /* reads ended in the call */
#define FAST_STEPS_MOST  64u
/* the file library's handle: +8 its file's first sector, +20 its place
 * (sectors), +24 the bytes last read, +28 the sectors last asked for,
 * +36 a function to call at the end, +60 the request's id, and 16 bits
 * each: +72 what is under way (1 a read), +74 1 reading and 2 read, +78
 * 1 by DMA, +80 the request's status (2 under way, 1 done) */
#define GDFS_PLACE       20u
#define GDFS_BYTES       24u
#define GDFS_SECTORS     28u
#define GDFS_END         36u
#define GDFS_ID          60u
#define GDFS_DOING       72u
#define GDFS_READ        74u
#define GDFS_STATUS      80u
#define JGR_STREAMS      1024u
static struct { u32 first, end; } jgr_streams[JGR_STREAMS];
static u32 jgr_stream_count;
/* the archives with ADX pieces the game plays from the disc */
static const char *const jgr_stream_archives[] =
{
	"JETRADIO/SND_DJTALK.AFS", "JETRADIO/SND_MUSEN.AFS", "JETRADIO/E_SND_MUSEN.AFS",
	"JETRADIO/SND_SE.AFS", "JETRADIO/E_SND_SE.AFS"
};

static void jgr_stream_add(u32 first, u32 end)
{
	u32 i = jgr_stream_count;

	if (end <= first || i == JGR_STREAMS)
		return;
	/* (kept in order) */
	for (; i > 0 && jgr_streams[i - 1].first > first; i--)
		jgr_streams[i] = jgr_streams[i - 1];
	jgr_streams[i].first = first;
	jgr_streams[i].end   = end;
	jgr_stream_count++;
}

/* The streams' sectors listed, when the content starts */
static void jgr_streams_make(void)
{
	const pdc_patch_file_t *f;
	size_t i;
	u32 k;

	jgr_stream_count = 0;
	for (i = 0; (f = pdc_patch_disc_file(i)) != NULL; i++)
		if (!f->dir && jgr_disc_adx(f->name))
			jgr_stream_add(f->fad, f->fad + (f->size + 2047u) / 2048u);
	for (k = 0; k < sizeof(jgr_stream_archives) / sizeof(jgr_stream_archives[0]); k++)
	{
		u32 n, e;

		f = pdc_patch_disc_find(jgr_stream_archives[k]);
		if (!f || f->dir || !pdc_patch_disc_sector(jgr_sec_sector, f->fad)
				|| memcmp(jgr_sec_sector, "AFS", 4) != 0)
			continue;
		n = rd32(jgr_sec_sector + 4);
		for (e = 0; e < n && e < JGR_STREAMS; e++)
		{
			/* (the table's sector, then the piece's first) */
			const u32 at = 8u + e * 8u;
			u32 off, size;

			if (!pdc_patch_disc_sector(jgr_sec_sector, f->fad + at / 2048u))
				break;
			off  = rd32(jgr_sec_sector + at % 2048u);
			size = rd32(jgr_sec_sector + at % 2048u + 4);
			if ((off & 2047u) || !size || off / 2048u >= (f->size + 2047u) / 2048u
					|| !pdc_patch_disc_sector(jgr_sec_sector, f->fad + off / 2048u))
				continue;
			if (jgr_sec_sector[0] == 0x80 && jgr_sec_sector[1] == 0x00)
				jgr_stream_add(f->fad + off / 2048u, f->fad + off / 2048u + (size + 2047u) / 2048u);
		}
	}
}

/* Whether a read from @fad on begins in a stream */
static int jgr_stream(u32 fad)
{
	u32 lo = 0, hi = jgr_stream_count;

	while (lo < hi)
	{
		const u32 mid = lo + (hi - lo) / 2;

		if (jgr_streams[mid].first <= fad)
			lo = mid + 1;
		else
			hi = mid;
	}
	return lo > 0 && fad < jgr_streams[lo - 1].end;
}

static u8 *jgr_fast_head(void)
{
	u8 *h = pdc_patch_ram(JGR_FAST_HEAD);

	if (rd32(h) != JGR_FAST_MAGIC)
	{
		memset(h, 0, 64);
		wr32(h, JGR_FAST_MAGIC);
	}
	return h;
}

static void jgr_fast_count(u32 at, u32 sectors)
{
	u8 *h = jgr_fast_head();

	wr32(h + at, rd32(h + at) + 1);
	wr32(h + at + 4, rd32(h + at + 4) + sectors);
}

static u32 jgr_fast_sum(const u8 *p, u32 bytes)
{
	u32 sum = 0, i;

	for (i = 0; i + 4 <= bytes; i += 4)
		sum = (sum << 1 | sum >> 31) ^ rd32(p + i);
	return sum;
}

/* A handle of the libraries', all of it in main memory */
static u8 *jgr_fast_handle(u32 address, u32 bytes)
{
	return (address & 0x00FFFFFFu) + bytes <= 0x01000000u ? jgr_ram(address) : NULL;
}

static int jgr_fast_trap(u32 pc, Sh4Context *cpu)
{
	if (pc == JGR_FAST_SITE)
	{
		const u32 handle = cpu->r[14], fad = cpu->r[12], n = cpu->r[13], buf = cpu->r[6];
		u8 *h = jgr_ram(handle), *to;

		if (pdc_patch_fast_io() && h && jgr_ram(handle + 83) && cpu->r[7] == 1 && n && n <= 0x4000u
				&& rd32(h + GDFS_END) == 0 && !jgr_stream(fad)
				&& (to = jgr_keep_buffer(buf, n)) != NULL)
		{
			const unsigned check = pdc_patch_manager_fast_io() == 2;
			int done;

			/* what Expansion RAM Enhancements keeps is read from where
			 * it is kept; anything else from the image, and not kept (a
			 * city's unit alone, in its place, for the drawing) */
			done = jgr_cache_on() && jgr_keep_copy(jgr_keep_list(), fad, n, to);
			if (!done)
			{
				done = pdc_patch_fast_io_read(buf, fad, 0, n * 2048u);
				if (done && !check && jgr_cache_on())
					jgr_sec_took(fad, n, to);
			}
			if (done && check)
			{
				/* (the tests' own: and now by the drive, to compare) */
				u8 *f = jgr_fast_head();

				wr32(f + FAST_NOTE, buf);
				wr32(f + FAST_NOTE + 4, n * 2048u);
				wr32(f + FAST_NOTE + 8, jgr_fast_sum(to, n * 2048u));
			}
			else if (done)
			{
				/* the handle as the library's server leaves it when the
				 * drive has done; the routine goes on past its request */
				wr32(h + GDFS_ID, 0);
				wr32(h + GDFS_SECTORS, n);
				wr32(h + GDFS_BYTES, n * 2048u);
				wr32(h + GDFS_PLACE, rd32(h + GDFS_PLACE) + n);
				wr16(h + GDFS_STATUS, 1);
				wr16(h + GDFS_READ, 2);
				wr16(h + GDFS_DOING, 0);
				jgr_fast_count(FAST_DONE, n);
				cpu->r[12] = 1;
				cpu->pc    = JGR_FAST_DONE;
				/* (and the SH4's cache purged of the buffer, as the
				 * drive's read has the library do after its request:
				 * the game's own routine, which comes back to the rest) */
				if ((buf >> 28 & 0xEu) != 0xAu)
				{
					cpu->r[4] = buf;
					cpu->r[5] = n * 2048u;
					cpu->pr   = JGR_FAST_DONE;
					cpu->pc   = (buf & 31u) ? JGR_FAST_PURGE_ANY : JGR_FAST_PURGE;
				}
				return 1;
			}
		}
		if (pdc_patch_fast_io())
			jgr_fast_count(FAST_LEFT, n);
		/* the game's own: mov.l @(4,r3),r1 */
		cpu->r[1] = jgr_ram(cpu->r[3] + 4) && jgr_ram(cpu->r[3] + 7) ? rd32(jgr_ram(cpu->r[3] + 4)) : 0;
		cpu->pc   = pc + 2;
		return 1;
	}
	if (pc == JGR_FAST_READ)
	{
		const u32 adxf = cpu->r[14];
		u8 *a = jgr_fast_handle(adxf, 48);

		if (pdc_patch_fast_io())
		{
			u8 *f = jgr_fast_head();
			const u32 steps = rd32(f + FAST_STEPS);

			if (a && a[1] == 2 && a[2] == 0 && rd32(a + 8) && steps < FAST_STEPS_MOST
					&& rd32(pdc_patch_ram(JGR_LOAD_SCREEN)) && !rd32(pdc_patch_ram(JGR_LOAD_BUILDER)))
			{
				const u32 gdci = rd32(a + 4);
				u8 *g = jgr_fast_handle(gdci, 100), *h = g ? jgr_fast_handle(rd32(g + 8), 84) : NULL;

				if (h && (g[1] != 2 || g[2] == 0 || (h[GDFS_STATUS] | h[GDFS_STATUS + 1] << 8) == 1))
				{
					/* (the one below while it reads, then ADXF's, which
					 * ends it) */
					wr32(f + FAST_STEPS, steps + 1);
					cpu->r[4] = g[1] == 2 ? gdci : adxf;
					cpu->pr   = pc;
					cpu->pc   = g[1] == 2 ? JGR_GDCI_STEP : JGR_ADXF_STEP;
					return 1;
				}
			}
			if (steps)
			{
				if (a && a[1] != 2)
					wr32(f + FAST_ENDED, rd32(f + FAST_ENDED) + 1);
				wr32(f + FAST_STEPS, 0);
			}
		}
		/* the game's own: mov.l 0x8C298DEC,r3 */
		cpu->r[3] = rd32(pdc_patch_ram(JGR_FAST_READ_R3));
		cpu->pc   = pc + 2;
		return 1;
	}
	if (pc == JGR_FAST_CARD)
	{
		if (pdc_patch_fast_io()
				&& (rd32(pdc_patch_ram(JGR_CARD_BUSY)) || rd32(pdc_patch_ram(JGR_CARD_BUSY + 64u))))
		{
			cpu->pc = JGR_FAST_CARD_WAIT;
			return 1;
		}
		/* the game's own: mov.l 0x8C024744,r0 */
		cpu->r[0] = rd32(pdc_patch_ram(JGR_FAST_CARD_R0));
		cpu->pc   = pc + 2;
		return 1;
	}
	if (pc == JGR_FAST_CHECK)
	{
		u8 *f = jgr_fast_head();
		const u32 buf = rd32(f + FAST_NOTE), bytes = rd32(f + FAST_NOTE + 4);
		const u8 *at = bytes ? jgr_keep_buffer(buf, bytes / 2048u) : NULL;

		if (at)
		{
			wr32(f + FAST_CHECKED, rd32(f + FAST_CHECKED) + 1);
			if (jgr_fast_sum(at, bytes) != rd32(f + FAST_NOTE + 8))
				wr32(f + FAST_CHECKED + 4, rd32(f + FAST_CHECKED + 4) + 1);
		}
		memset(f + FAST_NOTE, 0, 12);
		/* the game's own: mov.l @r10,r3 */
		cpu->r[3] = jgr_ram(cpu->r[10]) && jgr_ram(cpu->r[10] + 3) ? rd32(jgr_ram(cpu->r[10])) : 0;
		cpu->pc   = pc + 2;
		return 1;
	}
	return 0;
}

/* ---- Expansion RAM Enhancements: a city's sections kept ----
 *
 * Three cities are drawn in parts whose textures the game swaps in video
 * memory, one section of them in at a time (docs/patch-jgr.md, "A city's
 * sections"): Shibuya-cho, Kogane-cho and Benten-cho. Their table of
 * sections (0x8C2C52B8 while 0x8C2C5280 is 1) lists each section's units,
 * a file of a STAGEnTXP_*.AFS each: its textures, read to 0x8CF00000,
 * put in video memory and set in the texture lists by the game's loader;
 * the models are always there. 0x8C2C52A0: each section's status (2
 * loaded, 1 loading, 0 not); the registry at 0x8C2C2A44, the units in
 * video memory. A block of a part whose section is not loaded is left
 * out by the drawing's test of its part.
 *
 * With the option every unit of the three cities is kept, once, in the
 * top 4.5 MB of video memory, where the disc cache finds it for the
 * game's own loads: taken from the game's read of it, or from what the
 * cache kept, else read from the disc by the core, a slice of 16 sectors
 * a vertical blank (where the disc's directory says the archive is), and
 * never for a section the game is loading. The graphics library's
 * entries (NJS_TEXMEMLIST) for its textures are made once, at 0x8D809000.
 * The game loads and frees its sections as ever, and its logic sees its
 * own status words. A section that is not loaded has the texture lists'
 * entries no unit in video memory has set to the kept ones, and the five
 * calls of the cities' tests in the drawing go to traps that say its
 * blocks are loaded. Where two sections' units set one entry to two
 * textures (Shibuya-cho), the entry is set for a block of the section
 * drawn and put back at the end of the loop of blocks, at a vertical
 * blank and before a state is saved. */
#define JGR_SEC_FLAG      0x8C2C5280u
#define JGR_SEC_STATUS    0x8C2C52A0u
#define JGR_SEC_TABLE     0x8C2C52B8u
#define JGR_SEC_REG       0x8C2C2A44u
#define JGR_SEC_REGS      20u
#define JGR_SEC_END       82u
/* (what is kept, in a state with the rest: the header, the entries, the
 * entries' words put back; the units) */
#define JGR_SEC_HEAD      0x8D808800u
#define JGR_SEC_MAGIC     0x4A475255u
#define JGR_SEC_ENTRY     0x8D809000u
#define JGR_SEC_ENTRIES   330u
#define JGR_SEC_ENTRY_SIZE 68u
#define JGR_SEC_SAVED     (JGR_SEC_ENTRY + JGR_SEC_ENTRIES * JGR_SEC_ENTRY_SIZE)
#define JGR_SEC_SAVES     128u
#define JGR_SEC_UNITS     24u
#define JGR_SEC_SLICE     16u
/* the header: +0 magic, +4 units, +8 sectors of the units' place used,
 * +12 bytes of small VQ textures' codebooks (from the place's end), +16
 * the city whose sections are looked at, +20 sections set, +24 sections
 * seen loading since, +28 the section an entry shared with other
 * textures is set for (+1; 0 the game's), +32 entries put back, +36
 * blocks kept left out for want of room, +40 entries, +44 and +48 the
 * blocks kept that were drawn when last asked (bit a block), +64 the units (64
 * bytes: the list, the file, its piece, a word unused, the city, its
 * sections, first sector, sectors, where (a sector of the place), sectors
 * there, state - 0 not found, 1 found, 2 kept, 3 none -, first entry,
 * entries) */
#define SEC_MAGIC   0u
#define SEC_UNITS   4u
#define SEC_USED    8u
#define SEC_BOOKS   12u
#define SEC_CITY    16u
#define SEC_SET     20u
#define SEC_SEEN    24u
#define SEC_OWNER   28u
#define SEC_SAVES   32u
#define SEC_SHORT   36u
#define SEC_MADE    40u
#define SEC_DRAWN   44u
#define SEC_UNIT    64u
#define U_LIST      0u
#define U_FILE      4u
#define U_PIECE     8u
#define U_CITY      16u
#define U_SECTIONS  20u
#define U_FAD       24u
#define U_SECTORS   28u
#define U_AT        32u
#define U_FILLED    36u
#define U_STATE     40u
#define U_FIRST     44u
#define U_COUNT     48u
#define U_FOUND     1u
#define U_KEPT      2u
#define U_NONE      3u

/* The cities: their table of sections, how many */
static const struct { u32 table; unsigned sections; } jgr_sec_cities[3] =
{
	{0x8C1A4B08u, 4u},   /* Shibuya-cho: STAGE1TXP_AREA2 to 4 */
	{0x8C1B4048u, 4u},   /* Kogane-cho: STAGE2TXP_AREA1 and 3 */
	{0x8C1C73F0u, 2u}    /* Benten-cho: STAGE3TXP_ZONE1 and 2 */
};
#define JGR_SEC_CITIES 3u
/* The drawing's calls of the cities' tests: their literals, the game's
 * test, the city, whether a block is drawn after it (else an object);
 * each sent to a trap of its own, a word from JGR_SEC_STUB */
#define JGR_SEC_STUB      0x8C1700C0u
static const struct { u32 literal, test; unsigned city; int block; } jgr_sec_sites[] =
{
	{0x8C030F60u, 0x8C05DA64u, 0u, 1},
	{0x8C0392D8u, 0x8C05DB8Cu, 1u, 1},
	{0x8C04833Cu, 0x8C096374u, 2u, 1},
	{0x8C05C25Cu, 0x8C05DA64u, 0u, 0},
	{0x8C05C410u, 0x8C05DA64u, 0u, 0}
};
#define JGR_SEC_SITES (sizeof(jgr_sec_sites) / sizeof(jgr_sec_sites[0]))
/* Shibuya-cho's loop of blocks, its end (add #12,r15): a trap */
#define JGR_SEC_LOOP_END  0x8C030EDAu
#define JGR_SEC_LOOP_OWN  0x7F0Cu

/* Every entry of the city's units' textures: the word of the texture
 * list it is (texname.texaddr), the kept entry, the sections that have
 * it; JGR_SEC_GAME: a unit in video memory has it, with this texture;
 * JGR_SEC_CLASH: another texture has it too (another section's, or the
 * game's). Made again when the registry or what is kept changes; kept
 * nowhere else, so nothing of it outlives a state's load. */
#define JGR_SEC_SLOTS     1024u
#define JGR_SEC_GAME      1u
#define JGR_SEC_CLASH     2u
typedef struct
{
	u32 slot;
	u16 entry;
	u8  sections;
	u8  flags;
} jgr_sec_slot_t;
static jgr_sec_slot_t jgr_sec_slots[JGR_SEC_SLOTS];
static u32 jgr_sec_nslots;
static u32 jgr_sec_seen[JGR_SEC_REGS * 3 + 4];
static int jgr_sec_valid;
/* the sections with an entry of JGR_SEC_CLASH */
static u32 jgr_sec_clash;

static int jgr_sec_on(void)
{
	const unsigned v = pdc_patch_manager_xram();

	return v == 1;
}

/* the units kept (and served by the cache): with the sections, and the
 * tests' value without their drawing */
static int jgr_units_on(void)
{
	const unsigned v = pdc_patch_manager_xram();

	return v == 1 || v == 3;
}

static int jgr_cache_on(void)
{
	const unsigned v = pdc_patch_manager_xram();

	return v == 1 || v == 3;
}

static u8 *jgr_sec_head(void)
{
	return pdc_patch_ram(JGR_SEC_HEAD);
}

static u8 *jgr_sec_unit(u8 *h, u32 u)
{
	return h + SEC_UNIT + u * 64u;
}

static u32 jgr_sec_entry_at(u32 e)
{
	return JGR_SEC_ENTRY + e * JGR_SEC_ENTRY_SIZE;
}

/* the city @table is, -1 for none */
static int jgr_sec_city(u32 table)
{
	unsigned c;

	for (c = 0; c < JGR_SEC_CITIES; c++)
		if (jgr_sec_cities[c].table == table)
			return (int)c;
	return -1;
}

/* the city whose sections are in use, -1 for none */
static int jgr_sec_current(void)
{
	if (rd32(pdc_patch_ram(JGR_SEC_FLAG)) != 1)
		return -1;
	return jgr_sec_city(rd32(pdc_patch_ram(JGR_SEC_TABLE)));
}

/* a word of the game's, 0 where it names no main memory */
static u32 jgr_sec_rd(u32 address)
{
	const u8 *p = jgr_ram(address);

	return p && jgr_ram(address + 3) ? rd32(p) : 0;
}

/* The section's status as the game reads it */
static u32 jgr_sec_status(u32 section)
{
	return jgr_sec_rd(JGR_SEC_STATUS + (section << 2));
}

/* The three cities' units, from their tables in the program: each once
 * (Kogane-cho's sections share theirs), its entries placed */
static void jgr_sec_units(u8 *h)
{
	u32 c, s, n = 0, made = 0;

	memset(h, 0, 0x800);
	wr32(h + SEC_MAGIC, JGR_SEC_MAGIC);
	/* (the units' places are given again: none in the cache's list) */
	if (jgr_cache_on())
	{
		u8 *k = jgr_keep_list();

		for (c = 0; c < JGR_KEEP_ENTRIES; c++)
			if (rd32(k + KEEP_ENTRIES + c * 16u + 12) == 2)
				wr32(k + KEEP_ENTRIES + c * 16u + 12, 0);
		wr32(k + KEEP_PINNED, 0);
	}
	for (c = 0; c < JGR_SEC_CITIES; c++)
		for (s = 0; s < jgr_sec_cities[c].sections; s++)
		{
			u32 e = jgr_sec_rd(jgr_sec_cities[c].table + s * 4);
			unsigned k;

			/* (a section its city always has: none of its own) */
			if (!e || jgr_sec_rd(e) == JGR_SEC_END)
				continue;
			for (k = 0; k < 16 && jgr_sec_rd(e) != JGR_SEC_END; k++, e += 32)
			{
				const u32 list = jgr_sec_rd(e + 12);
				u32 u, pairs, l;
				u8 *p;

				for (u = 0; u < n; u++)
					if (rd32(jgr_sec_unit(h, u) + U_LIST) == list)
						break;
				if (u == n)
				{
					if (n == JGR_SEC_UNITS)
						break;
					p = jgr_sec_unit(h, n++);
					for (l = list, pairs = 0; jgr_sec_rd(l) != 0 && pairs < 64; l += 8)
						pairs++;
					wr32(p + U_LIST, list);
					wr32(p + U_FILE, jgr_sec_rd(e));
					wr32(p + U_PIECE, jgr_sec_rd(e + 4));
					wr32(p + U_CITY, c);
					wr32(p + U_FIRST, made);
					wr32(p + U_COUNT, pairs);
					if (made + pairs > JGR_SEC_ENTRIES)
						wr32(p + U_STATE, U_NONE);
					else
						made += pairs;
				}
				wr32(jgr_sec_unit(h, u) + U_SECTIONS, rd32(jgr_sec_unit(h, u) + U_SECTIONS) | 1u << s);
			}
		}
	wr32(h + SEC_UNITS, n);
}

/* log2 of a texture's side (8 to 1024), -1 for another */
static int jgr_sec_side(u32 v)
{
	int k;

	for (k = 3; k <= 10; k++)
		if (v == 1u << k)
			return k;
	return -1;
}

/* A small VQ texture's codebook, in bytes (PowerVR's table) */
static u32 jgr_sec_small_book(u32 w, int mip)
{
	if (mip)
		return w <= 16 ? 16u * 8u : w <= 32 ? 64u * 8u : 256u * 8u;
	return w <= 16 ? 16u * 8u : w <= 32 ? 32u * 8u : w <= 64 ? 128u * 8u : 256u * 8u;
}

/* The unit's textures' entries made, from its sectors in their place:
 * whether they could be */
static int jgr_sec_entries(u8 *h, u8 *p)
{
	const u32 list = rd32(p + U_LIST);
	const u32 size = rd32(p + U_SECTORS) * 2048u, at = JGR_SEC_VRAM + rd32(p + U_AT) * 2048u;
	const u8 *data = pdc_patch_vram(at, size);
	u32 l, i, made = rd32(p + U_FIRST), base = 0xFFFFFFFFu;

	if (!data)
		return 0;
	/* (the list's words are where the game last read the unit to; its
	 * first texture is at the file's start) */
	for (l = list; jgr_sec_rd(l) != 0 && l < list + 64u * 8u; l += 8)
		if (jgr_sec_rd(l + 4) < base)
			base = jgr_sec_rd(l + 4);
	for (l = list; jgr_sec_rd(l) != 0 && made < rd32(p + U_FIRST) + rd32(p + U_COUNT); l += 8, made++)
	{
		const u32 o = jgr_sec_rd(l + 4) - base;
		u32 next = size, w, hgt, pf, df, tcw, addr, words[17];
		int lw, lh, mip, vq, small;
		u32 m;
		u8 *e;

		if ((o & 31u) || o + 32u > size
				|| memcmp(data + o, "GBIX", 4) != 0 || memcmp(data + o + 16, "PVRT", 4) != 0)
			return 0;
		/* (its data: to the next texture of the list, or the file's end) */
		for (m = list; jgr_sec_rd(m) != 0 && m < list + 64u * 8u; m += 8)
		{
			const u32 q = jgr_sec_rd(m + 4) - base;

			if (q > o && q < next)
				next = q;
		}
		/* (and no further than its PVRT chunk) */
		if (rd32(data + o + 20) >= 8u && rd32(data + o + 20) <= next - o - 24u)
			next = o + 24u + rd32(data + o + 20);
		pf  = data[o + 24];
		df  = data[o + 25];
		w   = (u32)data[o + 28] | (u32)data[o + 29] << 8;
		hgt = (u32)data[o + 30] | (u32)data[o + 31] << 8;
		lw  = jgr_sec_side(w);
		lh  = jgr_sec_side(hgt);
		mip = df == 2 || df == 4 || df == 0x11;
		vq  = df == 3 || df == 4 || df == 0x10 || df == 0x11;
		small = df == 0x10 || df == 0x11;
		if (lw < 0 || lh < 0 || pf > 2 || !(df == 2 || vq) || next < o + 32u)
			return 0;
		addr = at + o + 32u;
		if (small)
		{
			/* (its codebook, then its indices 2 KB on, as the chip reads
			 * a codebook: a block of its own from the place's end down) */
			const u32 book = jgr_sec_small_book(w, mip), len = next - o - 32u;
			const u32 block = (2048u + len - book + 31u) & ~31u, books = rd32(h + SEC_BOOKS) + block;
			u8 *to;

			if (len <= book || books > JGR_SEC_VRAM_SIZE - rd32(h + SEC_USED) * 2048u)
				return 0;
			addr = JGR_SEC_VRAM + JGR_SEC_VRAM_SIZE - books;
			to = pdc_patch_vram(addr, block);
			if (!to)
				return 0;
			if (pdc_patch_vram_write)
				pdc_patch_vram_write(addr, block);
			memset(to, 0, block);
			memcpy(to, data + o + 32u, book);
			memcpy(to + 2048u, data + o + 32u + book, len - book);
			wr32(h + SEC_BOOKS, books);
		}
		tcw = (mip ? 0x80000000u : 0) | (vq ? 0x40000000u : 0) | pf << 27 | (addr >> 3 & 0x1FFFFFu);
		words[0]  = rd32(data + o + 8);
		words[1]  = 0xFFFFFFFFu;
		words[2]  = (u32)(lw - 3) << 3 | (u32)(lh - 3);
		words[3]  = tcw;
		words[4]  = 2;
		words[5]  = 0;
		words[6]  = df << 24 | pf << 16 | (small ? 3u : 2u);
		words[7]  = 1;
		words[8]  = pf << 27;
		words[9]  = w;
		words[10] = hgt;
		words[11] = next - o - 32u;
		words[12] = mip ? 0xDu : 0xCu;
		words[13] = addr;
		words[14] = 0;
		words[15] = 0;
		words[16] = 1;
		e = pdc_patch_ram(jgr_sec_entry_at(made));
		for (i = 0; i < 17; i++)
			wr32(e + i * 4, words[i]);
	}
	wr32(h + SEC_MADE, rd32(h + SEC_MADE) + rd32(p + U_COUNT));
	return 1;
}

/* The unit's sectors in the disc cache's list, where they are */
static void jgr_sec_pin(u8 *p)
{
	u8 *k, *e;

	if (!jgr_cache_on())
		return;
	k = jgr_keep_list();
	e = jgr_keep_entry(k);
	wr32(e, rd32(p + U_FAD));
	wr32(e + 4, rd32(p + U_SECTORS));
	wr32(e + 8, JGR_KEEP_UNIT0 + rd32(p + U_AT));
	wr32(e + 12, 2);
}

/* The unit's sectors all there: its entries, and the cache's list */
static void jgr_sec_kept(u8 *h, u8 *p)
{
	if (!jgr_sec_entries(h, p))
	{
		wr32(p + U_STATE, U_NONE);
		return;
	}
	wr32(p + U_STATE, U_KEPT);
	jgr_sec_pin(p);
}

static int jgr_sec_took(u32 fad, u32 n, const u8 *from)
{
	u8 *h = jgr_sec_head();
	u32 u;

	if (!jgr_units_on() || rd32(h + SEC_MAGIC) != JGR_SEC_MAGIC)
		return 0;
	for (u = 0; u < rd32(h + SEC_UNITS) && u < JGR_SEC_UNITS; u++)
	{
		u8 *p = jgr_sec_unit(h, u), *to;

		if (rd32(p + U_FAD) != fad || rd32(p + U_SECTORS) != n || rd32(p + U_STATE) == U_NONE)
			continue;
		if (rd32(p + U_STATE) == U_KEPT)
		{
			/* (kept, and not in a list made since: in it again) */
			jgr_sec_pin(p);
			return 1;
		}
		if (rd32(p + U_STATE) != U_FOUND)
			return 0;
		to = pdc_patch_vram(JGR_SEC_VRAM + rd32(p + U_AT) * 2048u, n * 2048u);
		if (!to)
			return 0;
		if (pdc_patch_vram_write)
			pdc_patch_vram_write(JGR_SEC_VRAM + rd32(p + U_AT) * 2048u, n * 2048u);
		memcpy(to, from, n * 2048u);
		wr32(p + U_FILLED, n);
		jgr_sec_kept(h, p);
		return 1;
	}
	return 0;
}

/* One sector of the disc to jgr_sec_sector: from what the cache kept,
 * else read (and counted) */
static int jgr_disc_sector(u32 fad)
{
	u8 *d = jgr_disc_head();

	if (jgr_cache_on() && jgr_keep_copy(jgr_keep_list(), fad, 1, jgr_sec_sector))
		return 1;
	if (!pdc_patch_disc_read || !pdc_patch_disc_read(jgr_sec_sector, fad, 1))
		return 0;
	wr32(d + DISC_READ, rd32(d + DISC_READ) + 1);
	return 1;
}

/* The disc's directory, from the list the core made of it when the disc
 * was put in (pdc_patch_disc_find()): the archives of the cities' units
 * and the .ADX files. Whether there was something to take. (A disc with
 * no list, a real one in a drive: nothing is found, no unit is kept and
 * no read is known to be music.) */
static int jgr_disc_step(void)
{
	u8 *d = jgr_disc_head();
	const pdc_patch_file_t *dir, *f;
	char path[64];
	size_t i;
	u32 k;

	/* (1 and 2: a state of before the core's list, in the title's own
	 * walk of the directory: taken from the list, from the start) */
	if (rd32(d + DISC_STEP) > 2)
		return 0;
	wr32(d + DISC_FOUND, 0);
	wr32(d + DISC_ADX_N, 0);
	dir = pdc_patch_disc_find("JETRADIO");
	if (!dir || !dir->dir)
	{
		wr32(d + DISC_STEP, 5);
		return 1;
	}
	wr32(d + DISC_DIR, dir->fad);
	wr32(d + DISC_DIR + 4, dir->size);
	for (k = 0; k < JGR_DISC_FILES; k++)
	{
		strcpy(path, "JETRADIO/");
		strcat(path, jgr_disc_files[k].name);
		f = pdc_patch_disc_find(path);
		if (f && !f->dir)
		{
			wr32(d + DISC_FILES + k * 8, f->fad);
			wr32(d + DISC_FILES + k * 8 + 4, f->size);
			wr32(d + DISC_FOUND, rd32(d + DISC_FOUND) | 1u << k);
		}
	}
	for (i = 0; (f = pdc_patch_disc_file(i)) != NULL; i++)
		if (!f->dir && f->parent != PDC_PATCH_FILE_ROOT && pdc_patch_disc_file(f->parent) == dir
				&& jgr_disc_adx(f->name))
		{
			k = rd32(d + DISC_ADX_N);
			if (k < JGR_DISC_ADX_MAX)
			{
				wr32(d + DISC_ADX + k * 8, f->fad);
				wr32(d + DISC_ADX + k * 8 + 4, f->fad + (f->size + 2047u) / 2048u);
				wr32(d + DISC_ADX_N, k + 1);
			}
		}
	wr32(d + DISC_STEP, 3);
	return 1;
}

/* The units of one archive found, from its table (a sector): whether
 * there was one to find */
static int jgr_sec_find(u8 *h)
{
	u8 *d = jgr_disc_head();
	u32 u, v, k, fad = 0;
	int file = -1;

	for (u = 0; u < rd32(h + SEC_UNITS) && u < JGR_SEC_UNITS; u++)
		if (rd32(jgr_sec_unit(h, u) + U_STATE) == 0)
			break;
	if (u >= rd32(h + SEC_UNITS) || u >= JGR_SEC_UNITS)
		return 0;
	for (k = 0; k < JGR_DISC_FILES; k++)
		if (jgr_disc_files[k].id == rd32(jgr_sec_unit(h, u) + U_FILE) && (rd32(d + DISC_FOUND) & 1u << k))
		{
			file = (int)k;
			fad  = rd32(d + DISC_FILES + k * 8);
		}
	if (file < 0 || !jgr_disc_sector(fad) || memcmp(jgr_sec_sector, "AFS", 4) != 0)
	{
		wr32(jgr_sec_unit(h, u) + U_STATE, U_NONE);
		return 1;
	}
	for (v = u; v < rd32(h + SEC_UNITS) && v < JGR_SEC_UNITS; v++)
	{
		u8 *p = jgr_sec_unit(h, v);
		const u32 piece = rd32(p + U_PIECE);
		u32 off, size, n;

		if (rd32(p + U_STATE) != 0 || rd32(p + U_FILE) != jgr_disc_files[file].id)
			continue;
		off  = piece < rd32(jgr_sec_sector + 4) && piece < 255 ? rd32(jgr_sec_sector + 8 + piece * 8) : 1;
		size = piece < rd32(jgr_sec_sector + 4) && piece < 255 ? rd32(jgr_sec_sector + 12 + piece * 8) : 0;
		n    = (size + 2047u) / 2048u;
		if ((off & 2047u) || size == 0
				|| rd32(h + SEC_USED) + n > JGR_SEC_VRAM_SIZE / 2048u)
		{
			wr32(p + U_STATE, U_NONE);
			continue;
		}
		wr32(p + U_FAD, fad + off / 2048u);
		wr32(p + U_SECTORS, n);
		wr32(p + U_AT, rd32(h + SEC_USED));
		wr32(h + SEC_USED, rd32(h + SEC_USED) + n);
		wr32(p + U_STATE, U_FOUND);
	}
	return 1;
}

/* A slice of a unit of the city in use read to its place (from what the
 * cache kept: all of it), never one of a section the game is loading;
 * those its blocks are drawn without first */
static void jgr_sec_fill(u8 *h, unsigned city)
{
	u32 u, s, pick = JGR_SEC_UNITS, pass, busy = 0, played = 0;
	u8 *p, *to;
	u32 at, n, k;

	for (s = 0; s < jgr_sec_cities[city].sections; s++)
	{
		const u32 st = jgr_sec_status(s);

		if (st == 1)
			busy |= 1u << s;
		if (st != 0)
			played = 1;
	}
	/* (not before the game has begun to load its own) */
	if (!played)
		return;
	for (pass = 0; pass < 2 && pick == JGR_SEC_UNITS; pass++)
		for (u = 0; u < rd32(h + SEC_UNITS) && u < JGR_SEC_UNITS && pick == JGR_SEC_UNITS; u++)
		{
			const u32 secs = rd32(jgr_sec_unit(h, u) + U_SECTIONS);
			int loaded = 0;

			if (rd32(jgr_sec_unit(h, u) + U_CITY) != city || rd32(jgr_sec_unit(h, u) + U_STATE) != U_FOUND
					|| (secs & busy))
				continue;
			for (s = 0; s < jgr_sec_cities[city].sections; s++)
				if ((secs & 1u << s) && jgr_sec_status(s) == 2)
					loaded = 1;
			if (pass == 1 || !loaded)
				pick = u;
		}
	if (pick == JGR_SEC_UNITS)
		return;
	p  = jgr_sec_unit(h, pick);
	at = JGR_SEC_VRAM + rd32(p + U_AT) * 2048u;
	n  = rd32(p + U_SECTORS);
	to = pdc_patch_vram(at, n * 2048u);
	if (!to)
	{
		wr32(p + U_STATE, U_NONE);
		return;
	}
	if (rd32(p + U_FILLED) == 0 && jgr_cache_on())
	{
		u8 *k2 = jgr_keep_list();

		if (jgr_keep_copy(k2, rd32(p + U_FAD), n, NULL))
		{
			if (pdc_patch_vram_write)
				pdc_patch_vram_write(at, n * 2048u);
			jgr_keep_copy(k2, rd32(p + U_FAD), n, to);
			/* (not kept twice: the files' entries within it given up) */
			for (k = 0; k < JGR_KEEP_ENTRIES; k++)
			{
				u8 *e = k2 + KEEP_ENTRIES + k * 16u;

				if (rd32(e + 12) == 1 && rd32(e) >= rd32(p + U_FAD)
						&& rd32(e) + rd32(e + 4) <= rd32(p + U_FAD) + n)
					wr32(e + 12, 0);
			}
			wr32(p + U_FILLED, n);
			jgr_sec_kept(h, p);
			return;
		}
	}
	k = rd32(p + U_FILLED);
	s = n - k < JGR_SEC_SLICE ? n - k : JGR_SEC_SLICE;
	if (pdc_patch_vram_write)
		pdc_patch_vram_write(at + k * 2048u, s * 2048u);
	if (!pdc_patch_disc_read || !pdc_patch_disc_read(to + k * 2048u, rd32(p + U_FAD) + k, s))
	{
		wr32(p + U_STATE, U_NONE);
		return;
	}
	wr32(jgr_disc_head() + DISC_READ, rd32(jgr_disc_head() + DISC_READ) + s);
	wr32(p + U_FILLED, k + s);
	if (k + s == n)
		jgr_sec_kept(h, p);
}

static int jgr_sec_slot_cmp(const void *a, const void *b)
{
	const jgr_sec_slot_t *x = (const jgr_sec_slot_t *)a, *y = (const jgr_sec_slot_t *)b;

	return x->slot < y->slot ? -1 : x->slot > y->slot ? 1 : x->entry < y->entry ? -1 : x->entry > y->entry;
}

/* the kept entry's texture */
static u32 jgr_sec_gbix(u32 entry)
{
	return rd32(pdc_patch_ram(jgr_sec_entry_at(entry)));
}

/* the units of @city kept (bits) */
static u32 jgr_sec_ready_units(const u8 *h, unsigned city)
{
	u32 u, m = 0;

	for (u = 0; u < rd32(h + SEC_UNITS) && u < JGR_SEC_UNITS; u++)
		if (rd32(h + SEC_UNIT + u * 64u + U_CITY) == city && rd32(h + SEC_UNIT + u * 64u + U_STATE) == U_KEPT)
			m |= 1u << u;
	return m;
}

/* The entries of every unit of @city kept, and whose they are, made
 * again if the registry or what is kept has changed */
static void jgr_sec_scan(u8 *h, unsigned city)
{
	const u32 units = rd32(h + SEC_UNITS), ready = jgr_sec_ready_units(h, city);
	u32 now[JGR_SEC_REGS * 3 + 4], u, i, j;

	memcpy(now, pdc_patch_ram(JGR_SEC_REG), JGR_SEC_REGS * 12u);
	now[JGR_SEC_REGS * 3]     = city;
	now[JGR_SEC_REGS * 3 + 1] = ready;
	now[JGR_SEC_REGS * 3 + 2] = rd32(h + SEC_MADE);
	now[JGR_SEC_REGS * 3 + 3] = units;
	if (jgr_sec_valid && memcmp(now, jgr_sec_seen, sizeof(now)) == 0)
		return;
	memcpy(jgr_sec_seen, now, sizeof(now));
	jgr_sec_valid = 1;
	jgr_sec_nslots = 0;
	jgr_sec_clash = 0;
	for (u = 0; u < units && u < JGR_SEC_UNITS; u++)
	{
		const u8 *p = jgr_sec_unit(h, u);
		u32 l, e = rd32(p + U_FIRST);

		if (!(ready & 1u << u))
			continue;
		for (l = rd32(p + U_LIST); jgr_sec_rd(l) != 0 && e < rd32(p + U_FIRST) + rd32(p + U_COUNT); l += 8, e++)
		{
			u32 d;

			for (d = jgr_sec_rd(l); jgr_sec_rd(d) != 0 && jgr_sec_nslots < JGR_SEC_SLOTS; d += 8)
			{
				jgr_sec_slot_t *s = &jgr_sec_slots[jgr_sec_nslots++];

				s->slot     = jgr_sec_rd(jgr_sec_rd(d)) + jgr_sec_rd(d + 4) * 12u + 8u;
				s->entry    = (u16)e;
				s->sections = (u8)rd32(p + U_SECTIONS);
				s->flags    = 0;
			}
		}
	}
	qsort(jgr_sec_slots, jgr_sec_nslots, sizeof(jgr_sec_slots[0]), jgr_sec_slot_cmp);
	/* (another section's texture for the same entry) */
	for (i = 0; i < jgr_sec_nslots; i = j)
	{
		for (j = i + 1; j < jgr_sec_nslots && jgr_sec_slots[j].slot == jgr_sec_slots[i].slot; j++)
			if (jgr_sec_gbix(jgr_sec_slots[j].entry) != jgr_sec_gbix(jgr_sec_slots[i].entry))
				jgr_sec_slots[i].flags |= JGR_SEC_CLASH;
		if (jgr_sec_slots[i].flags & JGR_SEC_CLASH)
			for (u = i; u < j; u++)
				jgr_sec_slots[u].flags |= JGR_SEC_CLASH;
	}
	/* (the units in video memory: the game's, with its texture) */
	for (i = 0; i < JGR_SEC_REGS; i++)
	{
		u32 l, pairs;

		if (now[i * 3 + 2] == 0)
			continue;
		for (l = now[i * 3 + 1], pairs = 0; jgr_sec_rd(l) != 0 && pairs < 256; l += 8, pairs++)
		{
			u32 d, names;

			for (d = jgr_sec_rd(l), names = 0; jgr_sec_rd(d) != 0 && names < 64; d += 8, names++)
			{
				const u32 slot = jgr_sec_rd(jgr_sec_rd(d)) + jgr_sec_rd(d + 4) * 12u + 8u;
				const u32 gbix = jgr_sec_rd(jgr_sec_rd(slot));
				u32 lo = 0, hi = jgr_sec_nslots;

				while (lo < hi)
				{
					const u32 mid = (lo + hi) / 2;

					if (jgr_sec_slots[mid].slot < slot)
						lo = mid + 1;
					else
						hi = mid;
				}
				for (; lo < jgr_sec_nslots && jgr_sec_slots[lo].slot == slot; lo++)
					jgr_sec_slots[lo].flags |= jgr_sec_gbix(jgr_sec_slots[lo].entry) == gbix
						? JGR_SEC_GAME : JGR_SEC_CLASH;
			}
		}
	}
	for (i = 0; i < jgr_sec_nslots; i++)
		if (jgr_sec_slots[i].flags & JGR_SEC_CLASH)
			jgr_sec_clash |= jgr_sec_slots[i].sections;
}

/* Whether every unit of @city's section is kept (and it has one) */
static int jgr_sec_ready(const u8 *h, unsigned city, u32 s)
{
	const u32 units = rd32(h + SEC_UNITS), ready = jgr_sec_ready_units(h, city);
	u32 u, any = 0;

	for (u = 0; u < units && u < JGR_SEC_UNITS; u++)
		if (rd32(h + SEC_UNIT + u * 64u + U_CITY) == city && (rd32(h + SEC_UNIT + u * 64u + U_SECTIONS) & 1u << s))
		{
			if (!(ready & 1u << u))
				return 0;
			any = 1;
		}
	return any != 0;
}

/* The section's entries set to the kept ones, but those a unit in video
 * memory has and those another texture has too */
static void jgr_sec_set(u8 *h, u32 s)
{
	u32 i;

	for (i = 0; i < jgr_sec_nslots; i++)
	{
		const jgr_sec_slot_t *t = &jgr_sec_slots[i];
		u8 *w;

		if (!(t->sections & 1u << s) || (t->flags & (JGR_SEC_GAME | JGR_SEC_CLASH)))
			continue;
		w = jgr_ram(t->slot);
		if (w && jgr_ram(t->slot + 3) && rd32(w) != jgr_sec_entry_at(t->entry))
			wr32(w, jgr_sec_entry_at(t->entry));
	}
	wr32(h + SEC_SET, rd32(h + SEC_SET) | 1u << s);
}

/* The entries shared with other textures put back as they were */
static void jgr_sec_undo(u8 *h)
{
	u32 n = rd32(h + SEC_SAVES), i;

	if (rd32(h + SEC_OWNER) == 0 && n == 0)
		return;
	if (n > JGR_SEC_SAVES)
		n = JGR_SEC_SAVES;
	for (i = n; i-- > 0;)
	{
		const u8 *v = pdc_patch_ram(JGR_SEC_SAVED + i * 8u);
		const u32 slot = rd32(v), was = rd32(v + 4), now = jgr_sec_rd(slot);
		u8 *w = jgr_ram(slot);

		/* (one the game has set since is the game's) */
		if (w && now >= JGR_SEC_ENTRY && now < JGR_SEC_SAVED)
			wr32(w, was);
	}
	wr32(h + SEC_SAVES, 0);
	wr32(h + SEC_OWNER, 0);
}

/* The entries shared with other textures set for a block of section @s */
static void jgr_sec_switch(u8 *h, u32 s)
{
	u32 i, n;

	if (rd32(h + SEC_OWNER) == s + 1)
		return;
	jgr_sec_undo(h);
	n = 0;
	for (i = 0; i < jgr_sec_nslots; i++)
	{
		const jgr_sec_slot_t *t = &jgr_sec_slots[i];
		u8 *w, *v;

		if (!(t->sections & 1u << s) || !(t->flags & JGR_SEC_CLASH) || n == JGR_SEC_SAVES)
			continue;
		w = jgr_ram(t->slot);
		if (!w || !jgr_ram(t->slot + 3))
			continue;
		v = pdc_patch_ram(JGR_SEC_SAVED + n * 8u);
		wr32(v, t->slot);
		wr32(v + 4, rd32(w));
		wr32(w, jgr_sec_entry_at(t->entry));
		n++;
	}
	wr32(h + SEC_SAVES, n);
	wr32(h + SEC_OWNER, s + 1);
}

/* The sections' statuses looked at: a section loaded is the game's; one
 * that was loading and is not loaded has its entries set again (the
 * game's loader may have set some, and freed them); one not loaded with
 * its units read is set */
static void jgr_sec_track(u8 *h, unsigned city)
{
	u32 s, set, seen;

	/* (another city: nothing of it set yet) */
	if (rd32(h + SEC_CITY) != city + 1)
	{
		jgr_sec_undo(h);
		wr32(h + SEC_CITY, city + 1);
		wr32(h + SEC_SET, 0);
		wr32(h + SEC_SEEN, 0);
		wr32(h + SEC_DRAWN, 0);
		wr32(h + SEC_DRAWN + 4, 0);
	}
	set = rd32(h + SEC_SET);
	seen = rd32(h + SEC_SEEN);
	jgr_sec_scan(h, city);
	for (s = 0; s < jgr_sec_cities[city].sections; s++)
	{
		const u32 st = jgr_sec_status(s), b = 1u << s;

		if (st == 2)
		{
			set &= ~b;
			seen &= ~b;
		}
		else if (st == 1)
			seen |= b;
		else if (st == 0 && (seen & b))
		{
			set &= ~b;
			seen &= ~b;
		}
	}
	wr32(h + SEC_SET, set);
	wr32(h + SEC_SEEN, seen);
	for (s = 0; s < jgr_sec_cities[city].sections; s++)
		if (!(set & 1u << s) && jgr_sec_status(s) == 0 && jgr_sec_ready(h, city, s))
			jgr_sec_set(h, s);
}

/* Section @s's blocks drawn from what is kept */
static int jgr_sec_drawable(const u8 *h, u32 s, unsigned city)
{
	return s < jgr_sec_cities[city].sections && (rd32(h + SEC_SET) & 1u << s) && jgr_sec_status(s) != 2;
}

/* The section's status for the drawing: 2 also where it is kept (*@which,
 * the section kept, -1 for none); the game's with @h NULL */
static u32 jgr_sec_seen_as(const u8 *h, unsigned city, u32 s, int *which)
{
	const u32 st = jgr_sec_status(s);

	if (st != 2 && h && jgr_sec_drawable(h, s, city))
	{
		*which = (int)s;
		return 2;
	}
	return st;
}

/* A city's test of a part (0x8C05DA64, 0x8C05DB8C, 0x8C096374), as the
 * game's code has it: 2 where the part's section is loaded */
static u32 jgr_sec_test(const u8 *h, unsigned city, u32 part, int *which)
{
	*which = -1;
	switch (city)
	{
		case 0:
			return part == 5 || part == 0 ? 2 : jgr_sec_seen_as(h, city, part, which);
		case 1:
			if (part == 5 || part == 1)
				return 2;
			if (part == 0 || part == 3)
			{
				if (jgr_sec_seen_as(h, city, 0, which) == 2 || jgr_sec_seen_as(h, city, 3, which) == 2)
					return 2;
				return jgr_sec_seen_as(h, city, 1, which);
			}
			return jgr_sec_seen_as(h, city, part, which);
		default:
			if (part == 5)
				return 2;
			/* (parts 0, 3 and 4 are section 1's; 1, 2 and the rest 0's) */
			return jgr_sec_seen_as(h, city, part == 0 || part == 3 || part == 4 ? 1 : 0, which);
	}
}

/* The graphics library's lists of a picture's polygons (njInitVertexBuffer):
 * where each starts - opaque, opaque modifiers, translucent (sent to the
 * tile accelerator), translucent modifiers, punch-through - and where its
 * next goes. The library writes past a list's end: a block kept is drawn
 * only while an eighth of each list is left, and a sixth for one not drawn
 * when last asked, so one near the limit does not come and go picture by
 * picture. (Ends: the next list's start; punch-through half the
 * translucent modifiers', as the game's init and xram_vb ask for them.) */
#define JGR_SEC_LISTS     0x8C32DEBCu
#define JGR_SEC_NEXT      0x8C32DEE4u
#define JGR_SEC_PART      8u
#define JGR_SEC_PART_NEW  6u

static int jgr_sec_room(u32 part)
{
	static const unsigned which[4] = { 0, 1, 3, 4 };
	u32 st[5], i;

	for (i = 0; i < 5; i++)
		st[i] = jgr_sec_rd(JGR_SEC_LISTS + i * 4);
	for (i = 0; i < 4; i++)
	{
		const u32 s = st[which[i]], now = jgr_sec_rd(JGR_SEC_NEXT + which[i] * 4);
		const u32 e = i == 0 ? st[1] : i == 1 ? st[3] : i == 2 ? st[4] : st[4] + (st[4] - st[3]) / 2;

		if (s >= e || st[4] <= st[3] || now < s || now > e || e - now < (e - s) / part)
			return 0;
	}
	return 1;
}

/* With the Dreamcast's 1 MB of opaque polygons (a state of the machine
 * without the memory: the library keeps its lists until the content is
 * started again) a block of Shibuya-cho's kept sections is drawn only
 * where the game's own drawing draws it, the camera's block (0x8C2E2DF4)
 * and the blocks its list names (the level's table, *0x8C2E2DF8: 8 bytes
 * a block, its list at +4, to a word with its top bit set): its three
 * areas and Graphics Enhancements' far blocks do not fit in it, and the
 * enhancement's count, short of room, left near blocks out for frames. */
#define JGR_SEC_CAMERA    0x8C2E2DF4u
#define JGR_SEC_BLOCKS    0x8C2E2DF8u
#define JGR_SEC_ROOMY     0x200000u

static int jgr_sec_near(unsigned city, u32 block)
{
	const u32 op = jgr_sec_rd(JGR_SEC_LISTS), opm = jgr_sec_rd(JGR_SEC_LISTS + 4);
	const u32 cam = jgr_sec_rd(JGR_SEC_CAMERA), table = jgr_sec_rd(JGR_SEC_BLOCKS);
	u32 at, k;

	if (city != 0 || (opm > op && opm - op >= JGR_SEC_ROOMY))
		return 1;
	if (block == cam)
		return 1;
	if (cam >= 64 || !jgr_ram(table))
		return 0;
	at = jgr_sec_rd(table + 4 + cam * 8);
	for (k = 0; k < 64 && jgr_ram(at); k++, at += 4)
	{
		const u32 v = jgr_sec_rd(at);

		if (v & 0x80000000u)
			break;
		if (v == block)
			return 1;
	}
	return 0;
}

/* A trap of the drawing's calls of a test, or the end of Shibuya-cho's
 * loop of blocks */
static int jgr_sec_trap(u32 pc, Sh4Context *cpu)
{
	u8 *h = jgr_sec_head();
	const int ours = jgr_sec_on() && rd32(h + SEC_MAGIC) == JGR_SEC_MAGIC;
	u32 k;
	int which;

	if (pc == JGR_SEC_LOOP_END)
	{
		if (ours)
			jgr_sec_undo(h);
		cpu->r[15] += 12;
		cpu->pc = pc + 2;
		return 1;
	}
	k = (pc - JGR_SEC_STUB) / 4;
	if (pc < JGR_SEC_STUB || (pc & 3u) || k >= JGR_SEC_SITES)
		return 0;
	if (ours && jgr_sec_current() == (int)jgr_sec_sites[k].city)
	{
		jgr_sec_track(h, jgr_sec_sites[k].city);
		cpu->r[0] = jgr_sec_test(h, jgr_sec_sites[k].city, cpu->r[4], &which);
		if (which >= 0)
		{
			/* (a block's bit: whether it was drawn when last asked) */
			const u32 blk = jgr_sec_sites[k].block ? cpu->r[14] : 64u;
			u8 *w = h + SEC_DRAWN + (blk & 32u) / 8u;
			const u32 bit = blk < 64u ? 1u << (blk & 31u) : 0;

			if (!jgr_sec_room((rd32(w) & bit) ? JGR_SEC_PART : JGR_SEC_PART_NEW)
					|| (jgr_sec_sites[k].block && !jgr_sec_near(jgr_sec_sites[k].city, cpu->r[14])))
			{
				/* (no room: as without) */
				wr32(h + SEC_SHORT, rd32(h + SEC_SHORT) + 1);
				if (bit)
					wr32(w, rd32(w) & ~bit);
				cpu->r[0] = jgr_sec_test(NULL, jgr_sec_sites[k].city, cpu->r[4], &which);
			}
			else if (bit)
				wr32(w, rd32(w) | bit);
		}
		if (which >= 0 && (jgr_sec_clash & 1u << which))
		{
			/* (an object: with the game's entries, as without) */
			if (jgr_sec_sites[k].block)
				jgr_sec_switch(h, (u32)which);
			else
				cpu->r[0] = jgr_sec_test(NULL, jgr_sec_sites[k].city, cpu->r[4], &which);
		}
		else if (which < 0)
			jgr_sec_undo(h);
	}
	else
		cpu->r[0] = jgr_sec_test(NULL, jgr_sec_sites[k].city, cpu->r[4], &which);
	cpu->pc = cpu->pr;
	return 1;
}

/* At a vertical blank: the entries shared with other textures put back;
 * one thing of the disc's at most (its directory from the core's list, a
 * sector of an archive's table, or a slice of a unit of the city in use);
 * the city's sections set */
static void jgr_sec_vblank(void)
{
	u8 *h = jgr_sec_head();
	const int city = jgr_sec_current();
	u8 *k;

	if (rd32(h + SEC_MAGIC) == JGR_SEC_MAGIC)
		jgr_sec_undo(h);
	if (jgr_disc_step() || !jgr_units_on())
		return;
	if (rd32(h + SEC_MAGIC) != JGR_SEC_MAGIC)
	{
		/* (found again, if the directory has been read) */
		jgr_sec_units(h);
		if (rd32(jgr_disc_head() + DISC_STEP) == 4)
			wr32(jgr_disc_head() + DISC_STEP, 3);
	}
	if (rd32(jgr_disc_head() + DISC_STEP) == 3 && !jgr_sec_find(h))
		wr32(jgr_disc_head() + DISC_STEP, 4);
	/* (a list of the cache's made since: the units kept in it again) */
	k = jgr_cache_on() ? jgr_keep_list() : NULL;
	if (k && rd32(k + KEEP_PINNED) == 0)
	{
		u32 u;

		for (u = 0; u < rd32(h + SEC_UNITS) && u < JGR_SEC_UNITS; u++)
			if (rd32(jgr_sec_unit(h, u) + U_STATE) == U_KEPT)
				jgr_sec_pin(jgr_sec_unit(h, u));
		wr32(k + KEEP_PINNED, 1);
	}
	if (city < 0)
		return;
	if (rd32(jgr_disc_head() + DISC_STEP) >= 4)
		jgr_sec_fill(h, (unsigned)city);
	if (jgr_sec_on())
		jgr_sec_track(h, (unsigned)city);
}

/* Before a state is saved */
static void jgr_sec_settle(void)
{
	u8 *h = jgr_sec_head();

	if (jgr_sec_on() && rd32(h + SEC_MAGIC) == JGR_SEC_MAGIC)
		jgr_sec_undo(h);
	jgr_sec_valid = 0;
}


/* ---- Code Optimizations: the models' geometry ----
 *
 * The game draws its models on the SH4 (docs/patch-jgr.md, "The models'
 * geometry"): Sega's Ninja library transforms and lights a chunk model's
 * vertices into a table and sends its strips through the store queues to
 * the vertex buffer; a shadow's volume is projected and sent the same way;
 * and the skaters and the people, cel-shaded, are drawn by a library of
 * the game's own, whose vertices are lit or unlit by the sign of the light
 * on them and whose triangles that are both are cut along that line.
 *
 * - 0x8C2336BC, a chunk's plain vertices: (x, y, z) by XMTRX, x and y
 *   over z by the view's scale and about its middle, 1/z, the vertex's
 *   fourth word kept; 16 bytes in, 16 out.
 * - 0x8C2337B4, a chunk's vertices with normals: the same, and the light
 *   (its direction taken into the model by XMTRX's columns, by FIPR)
 *   dotted with the normal, no less than the ambient: an intensity.
 * - 0x8C23214C, a chunk's strips: for each vertex an index, u and v as
 *   halfwords, a vertex of 32 bytes to the store queues (x, y, 1/z, u, v,
 *   the intensity and the intensity less one).
 * - 0x8C235DF8, a shadow volume's vertices: x and y over z, 1/z.
 * - 0x8C235D1C, a shadow volume's triangles: three indices a triangle,
 *   64 bytes each to the store queues, and the volume's last triangle
 *   after a polygon header of its own (0x8C276384, inlined).
 * - 0x8C2956E0, the cel-shaded vertices: as 0x8C2337B4, 32 bytes out, the
 *   first word 1 where the light on the vertex is over 0, else 0.
 *
 * With Code Optimizations the first instruction of each is a trap, and the
 * hook does all of it at once in C: the same reads and writes in the same
 * order, the same store queue words sent at the same places, every
 * register (the FPU's too), T, FPUL and the words its pushes leave below
 * r15 as the routine leaves them, and returns to pr. The arithmetic is the
 * core's own: FTRV's and FIPR's sums in doubles, FMAC rounded once, a NaN
 * made the one NaN the core gives. For anything else - memory that is not
 * main memory in P1 or P2, the MMU emulated in full, a count of 0
 * or too many, the FPU not in single precision with single moves - it does
 * the instruction the trap stands for and the routine goes on, run by the
 * SH4. Nothing is kept on the host. */
#define JGR_CNK_V      0x8C2336BCu
#define JGR_CNK_VN     0x8C2337B4u
#define JGR_CNK_VC     0x8C2335D4u
#define JGR_CNK_VW     0x8C233934u
#define JGR_CNK_STRIP  0x8C23214Cu
#define JGR_CNK_NEAR   0x8C232D60u
#define JGR_CNK_CLIP   0x8C232F84u  /* (the near strips' cut: in their work) */
#define JGR_VOL_V      0x8C235DF8u
#define JGR_VOL_TRI    0x8C235D1Cu
#define JGR_CEL_V      0x8C2956E0u

/* the instructions the traps stand for */
#define JGR_PUSH_FR15  NJ_PUSH_FR15  /* fmov fr15,@-r15 (JGR_CEL_V) */
#define JGR_POP_R1     0x6146u  /* mov.l @r4+,r1 (JGR_VOL_V) */
#define JGR_PUSH_R14   0x2FE6u  /* mov.l r14,@-r15 (JGR_VOL_TRI) */

/* 0x8C235DF8: r4 its parameters (count, vertices, the cache's line, the
 * table, the view's scale and middle) */
static int jgr_vol_v(Sh4Context *c, const pdc_ninja_mem_t *m)
{
	float *const fr = &c->xffr[16];
	const float *const xf = c->xffr;
	u32 r0 = 0, r1, r2, r3, r4 = c->r[4], r5, r6 = 0, r7;
	int t;

	if (!nj_main(r4, 32))
		return 0;
	r1 = nj_r32(m, r4);
	r3 = nj_r32(m, r4 + 4);
	r7 = nj_r32(m, r4 + 8);
	r2 = nj_r32(m, r4 + 12);
	if (!r1 || r1 > NJ_GEO_MAX || !nj_main(r3, r1 * 12u) || !nj_out(m, r2, r1 * 16u))
		return 0;
	r5 = r3 + 12;
	fr[0] = nj_rf(m, r4 + 16);
	fr[1] = nj_rf(m, r4 + 20);
	fr[2] = nj_rf(m, r4 + 24);
	fr[3] = nj_rf(m, r4 + 28);
	r4 += 32;
	fr[8] = nj_rf(m, 0x8C235E68u);
	fr[9] = nj_rf(m, 0x8C235E6Cu);
	do
	{
		fr[4] = nj_rf(m, r3);
		fr[5] = nj_rf(m, r3 + 4);
		fr[6] = nj_rf(m, r3 + 8);
		r3 += 12;
		fr[7] = 1.0f;
		nj_ftrv(xf, &fr[4]);
		r5 += 12;
		fr[7] = nj_nan(1.0f / fr[6]);
		r2 += 16;
		r2 -= 4;
		nj_wf(m, r2, fr[6]);
		if (!(fr[6] > fr[8]))
		{
			r6++;
			fr[7] = fr[9];
		}
		fr[5] = nj_nan(fr[5] * fr[1]);
		fr[4] = nj_nan(fr[4] * fr[0]);
		fr[5] = nj_nan(fr[5] * fr[7]);
		r2 -= 4;
		nj_wf(m, r2, fr[7]);
		fr[4] = nj_nan(fr[4] * fr[7]);
		fr[5] = nj_nan(fr[5] + fr[3]);
		r0++;
		r2 -= 4;
		nj_wf(m, r2, fr[5]);
		fr[4] = nj_nan(fr[4] + fr[2]);
		r2 -= 4;
		nj_wf(m, r2, fr[4]);
		if (!(r0 & 1))
		{
			r7 += 32;
			nj_pref(m, r2);
		}
		t = --r1 == 0;
		r2 += 16;
	} while (!t);
	if (r0 & 1)
		nj_pref(m, r2);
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

/* 0x8C235D1C: r4 the indices, r5 the table, r6 the count (and in bits
 * 14 and 15 the halfwords after each triangle's three), r7 the store
 * queue */
static int jgr_vol_tri(Sh4Context *c, const pdc_ninja_mem_t *m)
{
	float *const fr = &c->xffr[16];
	u32 r0, r1, r2, r3, r4, r5, r6 = c->r[6], r9, r12, r13 = c->r[4], r14 = c->r[7];
	const u32 r11 = c->r[5], sp = c->r[15];
	u32 n;

	r12 = r6 & NJ_SX16(nj_r16(m, 0x8C235DE6u));
	r9  = ((r6 >> 14) & 3u) << 1;
	n   = r12;
	if (!n || !nj_main(sp - 32, 32) || !nj_main(r13, n * (6u + r9) + 8u)
			|| !nj_main(r11 - 0x80000u, 0x100000u + 16u) || !nj_sq(m, r14, n * 64u + 32u)
			|| !nj_main(0x8C32E16Cu, 8) || !nj_main(0x8C32EE88u, 4))
		return 0;
	/* (its pushes) */
	nj_w32(m, sp - 4, c->r[14]);
	nj_w32(m, sp - 8, c->r[13]);
	nj_w32(m, sp - 12, c->r[12]);
	nj_w32(m, sp - 16, c->r[11]);
	nj_w32(m, sp - 20, c->r[10]);
	nj_w32(m, sp - 24, c->r[9]);
	nj_w32(m, sp - 28, c->r[8]);
	nj_w32(m, sp - 32, c->pr);
	r1 = nj_r32(m, 0x8C32E170u) + 3u * r12;
	nj_w32(m, 0x8C32E170u, r1);
	r3 = nj_r32(m, 0x8C32E16Cu) + 3u * r12;
	nj_w32(m, 0x8C32E16Cu, r3);
	do
	{
		r4 = (NJ_SX16(nj_r16(m, r13)) << 4) + r11;
		nj_w32(m, r14, 0xF0000000u);
		r14 += 16;
		r5 = (NJ_SX16(nj_r16(m, r13 + 2)) << 4) + r11;
		r6 = (NJ_SX16(nj_r16(m, r13 + 4)) << 4) + r11;
		r13 += 6;
		fr[6] = nj_rf(m, r4);
		fr[5] = nj_rf(m, r4 + 4);
		fr[4] = nj_rf(m, r4 + 8);
		r4 += 8;
		nj_wf(m, r14 - 4, fr[4]);
		nj_wf(m, r14 - 8, fr[5]);
		nj_wf(m, r14 - 12, fr[6]);
		r14 += 12;
		fr[5] = nj_rf(m, r5);
		fr[6] = nj_rf(m, r5 + 4);
		fr[4] = nj_rf(m, r5 + 8);
		r5 += 8;
		nj_wf(m, r14 - 4, fr[4]);
		nj_wf(m, r14 - 8, fr[6]);
		nj_wf(m, r14 - 12, fr[5]);
		r14 += 4;
		fr[4] = nj_rf(m, r6);
		nj_wf(m, r14 - 4, fr[4]);
		r14 -= 4;
		nj_pref(m, r14);
		fr[5] = nj_rf(m, r6 + 4);
		r14 += 12;
		fr[4] = nj_rf(m, r6 + 8);
		r6 += 8;
		nj_wf(m, r14 - 4, fr[4]);
		nj_wf(m, r14 - 8, fr[5]);
		r14 -= 8;
		nj_pref(m, r14);
		r0 = r12;
		r14 += 32;
		r13 += r9;
		if (r0 == 2)
		{
			/* 0x8C276384: the volume's last polygon's header */
			nj_w32(m, r14 + 4, 0x20000000u);
			r1 = 0x8C32EE88u;
			r2 = (nj_r32(m, r1) & 0x30000u) | 0x81000040u;
			nj_w32(m, r14, r2);
			nj_pref(m, r14);
			r3 = 0x30000u;
			r14 += 32;
		}
		r2 = r13 + 6;
	} while (--r12);
	c->r[0] = r14;
	c->r[1] = r1;
	c->r[2] = r2;
	c->r[3] = r3;
	c->r[4] = r4;
	c->r[5] = r5;
	c->r[6] = r6;
	c->sr.T = 1;
	return 1;
}

/* 0x8C2956E0: r4 its parameters (as 0x8C2337B4's); 32 bytes a vertex */
static int jgr_cel_v(Sh4Context *c, const pdc_ninja_mem_t *m)
{
	float *const fr = &c->xffr[16];
	const float *const xf = c->xffr;
	const int rz = c->fpscr.RM == 1;
	u32 r1, r2, r3, r4 = c->r[4], r5, r6 = 0, r7, sp = c->r[15];

	if (!nj_main(r4, 52) || !nj_main(sp - 24, 24))
		return 0;
	r1 = nj_r32(m, r4 + 20);
	r3 = nj_r32(m, r4 + 24);
	r2 = nj_r32(m, r4 + 32);
	if (!r1 || r1 > NJ_GEO_MAX || !nj_main(r3, r1 * 24u) || !nj_out(m, r2, r1 * 32u))
		return 0;
	nj_wf(m, sp - 4, fr[15]);
	nj_wf(m, sp - 8, fr[14]);
	nj_wf(m, sp - 12, fr[13]);
	nj_wf(m, sp - 16, fr[12]);
	nj_w32(m, sp - 20, c->r[8]);
	nj_w32(m, sp - 24, c->r[9]);
	fr[12] = nj_rf(m, r4);
	fr[13] = nj_rf(m, r4 + 4);
	fr[14] = nj_rf(m, r4 + 8);
	r4 += 12;
	fr[15] = 0.0f;
	fr[0] = xf[0]; fr[1] = xf[1]; fr[2] = xf[2]; fr[3] = xf[3];
	fr[3] = nj_fipr(&fr[0], &fr[12]);
	fr[4] = xf[4]; fr[5] = xf[5]; fr[6] = xf[6]; fr[7] = xf[7];
	fr[7] = nj_fipr(&fr[4], &fr[12]);
	fr[8] = xf[8]; fr[9] = xf[9]; fr[10] = xf[10]; fr[11] = xf[11];
	fr[11] = nj_fipr(&fr[8], &fr[12]);
	fr[12] = fr[3];
	fr[13] = fr[7];
	fr[14] = fr[11];
	fr[0]  = nj_rf(m, r4);
	fr[15] = nj_rf(m, r4 + 4);
	fr[12] = nj_nan(fr[12] * fr[0]);
	fr[13] = nj_nan(fr[13] * fr[0]);
	r7 = nj_r32(m, r4 + 16);
	fr[14] = nj_nan(fr[14] * fr[0]);
	r5 = r3 + 24;
	fr[8]  = nj_rf(m, r4 + 24);
	fr[9]  = nj_rf(m, r4 + 28);
	fr[10] = nj_rf(m, r4 + 32);
	fr[11] = nj_rf(m, r4 + 36);
	r4 += 40;
	do
	{
		fr[4] = nj_rf(m, r3);
		fr[5] = nj_rf(m, r3 + 4);
		fr[6] = nj_rf(m, r3 + 8);
		fr[7] = 1.0f;
		nj_ftrv(xf, &fr[4]);
		fr[0] = nj_rf(m, r3 + 12);
		fr[1] = nj_rf(m, r3 + 16);
		fr[2] = nj_rf(m, r3 + 20);
		r3 += 24;
		fr[3] = 1.0f;
		fr[3] = nj_fipr(&fr[0], &fr[12]);
		r5 += 24;
		fr[0] = nj_nan(1.0f / fr[6]);
		r2 += 32;
		fr[1] = 1.0f;
		nj_wf(m, r2 - 4, fr[6]);
		nj_wf(m, r2 - 8, fr[5]);
		if (!(fr[6] > fr[1]))
			r6++;
		nj_wf(m, r2 - 12, fr[4]);
		fr[5] = nj_nan(fr[5] * fr[9]);
		fr[2] = fr[11];
		fr[4] = nj_nan(fr[4] * fr[8]);
		fr[1] = fr[10];
		fr[2] = nj_fmac(fr[0], fr[5], fr[2], rz);
		nj_wf(m, r2 - 16, fr[3]);
		fr[6] = 0.0f;
		nj_wf(m, r2 - 20, fr[0]);
		fr[1] = nj_fmac(fr[0], fr[4], fr[1], rz);
		nj_wf(m, r2 - 24, fr[2]);
		nj_wf(m, r2 - 28, fr[1]);
		r2 -= 32;
		nj_w32(m, r2, 1);
		if (!(fr[3] > fr[6]))
			nj_w32(m, r2, 0);
		r7 += 32;
		nj_pref(m, r2);
		r2 += 32;
	} while (--r1);
	fr[12] = nj_rf(m, sp - 16);
	fr[13] = nj_rf(m, sp - 12);
	fr[14] = nj_rf(m, sp - 8);
	fr[15] = nj_rf(m, sp - 4);
	c->r[0] = r6;
	c->r[1] = 0;
	c->r[2] = r2;
	c->r[3] = r3;
	c->r[4] = r4;
	c->r[5] = r5;
	c->r[6] = r6;
	c->r[7] = r7;
	c->sr.T = 1;
	return 1;
}

/* ---- the cel-shaded strips ----
 *
 * - 0x8C29436C, a cel-shaded model's strips of one colour (the word at
 *   0x8C344ECC): for each vertex an index and u and v as halfwords; each
 *   triangle facing away (by the sign of its cross product in screen x and
 *   y, the strip's winding taken in turn) is left out, the strip cut there.
 * - 0x8C2944EA, the same lit: each vertex's colour by its first word (lit
 *   or not: the table at 0x8C344EC8), and each triangle both lit and unlit
 *   cut along the line where the light is 0 (0x8C29471C): its points where
 *   the light changes sign interpolated (x, y and z in view, u and v, the
 *   light), projected again, and the two parts sent as strips of their own,
 *   a triangle and a quad.
 * Both write 32 bytes a vertex to the store queues (x, y, 1/z, u, v, the
 * colour) and keep their registers on the stack, the second its
 * parameters too, and the cut its two lists. */
#define JGR_CEL_STRIP  0x8C2944EAu
#define JGR_CEL_FLAT   0x8C29436Cu
#define JGR_CEL_CUT    0x8C29471Cu  /* the cut (in JGR_CEL_STRIP's work) */
#define JGR_PUSH_R13   0x2FD6u      /* mov.l r13,@-r15 (JGR_CEL_FLAT) */
#define JGR_CEL_COLOURS 0x8C344EC8u /* unlit, lit */
#define JGR_CEL_VIEW    0x8C344E8Cu /* x's and y's scale, x's and y's middle */

/* A vertex of 32 bytes to the store queues, as the strips store it: from
 * its last word down, then sent; where the next goes */
static u32 jg_vertex(const pdc_ninja_mem_t *m, u32 a, u32 colour, float v, float u, float z, float y, float x,
		u32 pcw)
{
	nj_w32(m, a + 24, colour);
	nj_wf(m, a + 20, v);
	nj_wf(m, a + 16, u);
	nj_wf(m, a + 12, z);
	nj_wf(m, a + 8, y);
	nj_wf(m, a + 4, x);
	nj_w32(m, a, pcw);
	nj_pref(m, a);
	return a + 32;
}

/* The stream of strips at p (count of them), each of three vertices or
 * more, within main memory; the vertices' indices into the table at
 * base (32 bytes a vertex) within main memory too, and, flags, each one's
 * first word 0 or 1: the most vertices it sends (per, a vertex past the
 * strip's second), 0 for none */
static u32 jg_cel_stream(const pdc_ninja_mem_t *m, u32 p, u32 count, u32 base, int flags, u32 per)
{
	u32 most = 0;

	if (!count || count > NJ_GEO_MAX || !nj_main(base - 0x100000u, 0x200000u + 32u))
		return 0;
	for (; count; count--)
	{
		u32 k, i;

		if (!nj_main(p, 2))
			return 0;
		k = NJ_SX16(nj_r16(m, p));
		if ((s32)k < 0)
			k = 0u - k;
		if (k < 3 || !nj_main(p, 2 + 6 * k))
			return 0;
		for (i = 0; flags && i < k; i++)
		{
			const u32 v = (NJ_SX16(nj_r16(m, p + 2 + 6 * i)) << 5) + base;

			if (nj_r32(m, v) > 1)
				return 0;
		}
		p += 2 + 6 * k;
		most += per * (k - 2) + 2;
		if (most > NJ_GEO_MAX)
			return 0;
	}
	return most;
}

/* 0x8C29436C: r4 the strips, r5 the table, r6 how many, r7 the store
 * queue, fr4 the scale of u and v */
static int jgr_cel_flat(Sh4Context *c, const pdc_ninja_mem_t *m)
{
	nj_cpu_t z;
	nj_cpu_t *const x = &z;
	float *const fr = x->fr;
	u32 *const r = x->r;
	const u32 sp = c->r[15];
	u32 n;

	n = jg_cel_stream(m, c->r[4], c->r[6], c->r[5], 0, 2);
	if (!n || !nj_main(sp - 36, 36) || !nj_sq(m, c->r[7], n * 32u + 32u) || !nj_main(0x8C344ECCu, 4))
		return 0;
	memcpy(r, c->r, sizeof(z.r));
	memcpy(fr, &c->xffr[16], sizeof(z.fr));
	x->fpul = c->fpul;
	nj_w32(m, sp - 4, r[13]);
	nj_w32(m, sp - 8, r[12]);
	nj_w32(m, sp - 12, r[11]);
	nj_w32(m, sp - 16, r[10]);
	nj_w32(m, sp - 20, r[9]);
	nj_w32(m, sp - 24, r[8]);
	nj_wf(m, sp - 28, fr[15]);
	nj_wf(m, sp - 32, fr[13]);
	nj_wf(m, sp - 36, fr[12]);
	r[8] = 0xE0000000u;
	r[9] = 0x8C344ECCu;
	fr[12] = -1.0f;
	do
	{
		r[10] = NJ_SX16(nj_r16(m, r[4]));
		r[1] = (NJ_SX16(nj_r16(m, r[4] + 2)) << 5) + r[5];
		r[4] += 4;
		fr[15] = 1.0f;
		if ((s32)r[10] < 0)
		{
			fr[15] = fr[12];
			r[10] = 0u - r[10];
		}
		r[3] = NJ_SX16(nj_r16(m, r[4]));
		r[10] -= 2;
		r[13] = 0;
		x->fpul = r[3];
		r[3] = NJ_SX16(nj_r16(m, r[4] + 2));
		fr[3] = (float)(s32)x->fpul;
		x->fpul = r[3];
		r[12] = (NJ_SX16(nj_r16(m, r[4] + 4)) << 5) + r[5];
		r[4] += 6;
		fr[6] = fr[3];
		fr[3] = (float)(s32)x->fpul;
		fr[6] = nj_nan(fr[6] * fr[4]);
		fr[5] = fr[3];
		fr[5] = nj_nan(fr[5] * fr[4]);
		r[3] = NJ_SX16(nj_r16(m, r[4]));
		x->fpul = r[3];
		r[3] = NJ_SX16(nj_r16(m, r[4] + 2));
		r[4] += 4;
		fr[3] = (float)(s32)x->fpul;
		x->fpul = r[3];
		fr[11] = fr[3];
		fr[3] = (float)(s32)x->fpul;
		fr[11] = nj_nan(fr[11] * fr[4]);
		fr[10] = fr[3];
		fr[10] = nj_nan(fr[10] * fr[4]);
		do
		{
			r[11] = (NJ_SX16(nj_r16(m, r[4])) << 5) + r[5];
			r[3] = NJ_SX16(nj_r16(m, r[4] + 2));
			r[0] = 8;
			fr[8] = nj_rf(m, r[12] + 8);
			x->fpul = r[3];
			r[3] = NJ_SX16(nj_r16(m, r[4] + 4));
			r[4] += 6;
			fr[3] = (float)(s32)x->fpul;
			x->fpul = r[3];
			fr[13] = fr[3];
			fr[3] = (float)(s32)x->fpul;
			fr[13] = nj_nan(fr[13] * fr[4]);
			fr[0] = fr[3];
			fr[3] = nj_rf(m, r[1] + 8);
			r[0] = 4;
			fr[7] = nj_rf(m, r[12] + 4);
			fr[2] = nj_rf(m, r[11] + 4);
			fr[3] = nj_nan(fr[3] - fr[8]);
			fr[2] = nj_nan(fr[2] - fr[7]);
			fr[3] = nj_nan(fr[3] * fr[2]);
			fr[2] = nj_rf(m, r[1] + 4);
			r[0] = 8;
			fr[1] = nj_rf(m, r[11] + 8);
			fr[2] = nj_nan(fr[2] - fr[7]);
			fr[1] = nj_nan(fr[1] - fr[8]);
			fr[2] = nj_nan(fr[2] * fr[1]);
			fr[3] = nj_nan(fr[3] - fr[2]);
			fr[2] = 0.0f;
			fr[3] = nj_nan(fr[3] * fr[15]);
			x->t = fr[2] > fr[3];
			fr[0] = nj_nan(fr[0] * fr[4]);
			if (x->t)
			{
				if (!r[13])
				{
					r[1] += 4;
					r[3] = nj_r32(m, r[9]);
					fr[8] = nj_rf(m, r[1]);
					fr[9] = nj_rf(m, r[1] + 4);
					fr[7] = nj_rf(m, r[1] + 8);
					r[1] += 8;
					r[7] = jg_vertex(m, r[7], r[3], fr[5], fr[6], fr[7], fr[9], fr[8], r[8]);
					r[13]++;
				}
				r[1] = r[12] + 4;
				fr[6] = nj_rf(m, r[1]);
				r[3] = nj_r32(m, r[9]);
				fr[7] = nj_rf(m, r[1] + 4);
				fr[5] = nj_rf(m, r[1] + 8);
				r[1] += 8;
				r[7] = jg_vertex(m, r[7], r[3], fr[10], fr[11], fr[5], fr[7], fr[6], r[8]);
				r[13]++;
			}
			else if (r[13])
			{
				r[1] = r[12] + 4;
				fr[6] = nj_rf(m, r[1]);
				r[3] = nj_r32(m, r[9]);
				fr[7] = nj_rf(m, r[1] + 4);
				fr[5] = nj_rf(m, r[1] + 8);
				r[1] += 8;
				r[7] = jg_vertex(m, r[7], r[3], fr[10], fr[11], fr[5], fr[7], fr[6], 0xF0000000u);
				r[3] = 0xF0000000u;
				r[13] = 0;
			}
			r[2] = r[4] + 6;
			fr[6] = fr[11];
			r[1] = r[12];
			fr[11] = fr[13];
			x->t = --r[10] == 0;
			fr[5] = fr[10];
			r[12] = r[11];
			fr[15] = nj_f(nj_u(fr[15]) ^ 0x80000000u);
			fr[10] = fr[0];
		} while (!x->t);
		if (r[13])
		{
			r[1] = r[11] + 4;
			fr[7] = nj_rf(m, r[1]);
			r[3] = nj_r32(m, r[9]);
			fr[6] = nj_rf(m, r[1] + 4);
			fr[5] = nj_rf(m, r[1] + 8);
			r[1] += 8;
			r[7] = jg_vertex(m, r[7], r[3], fr[0], fr[13], fr[5], fr[6], fr[7], 0xF0000000u);
			r[3] = 0xF0000000u;
		}
	} while (--r[6]);
	fr[12] = nj_rf(m, sp - 36);
	fr[13] = nj_rf(m, sp - 32);
	fr[15] = nj_rf(m, sp - 28);
	r[8]  = c->r[8];
	r[9]  = c->r[9];
	r[10] = c->r[10];
	r[11] = c->r[11];
	r[12] = c->r[12];
	r[13] = c->r[13];
	r[0] = r[7];
	memcpy(c->r, r, sizeof(z.r));
	memcpy(&c->xffr[16], fr, sizeof(z.fr));
	c->fpul = x->fpul;
	c->sr.T = 1;
	return 1;
}

/* 0x8C29471C, as 0x8C2944EA calls it (bsr): r4, r5, r6 the triangle's
 * three vertices (fr4 and fr5, fr6 and fr7, fr8 and fr9 their u and v),
 * r7 the store queue; r0 where the next goes. Its pushes and its lists
 * below sp. */
static void jg_cel_cut(const pdc_ninja_mem_t *m, nj_cpu_t *x, u32 sp, int rz)
{
	u32 *const r = x->r;
	float *const fr = x->fr;
	u32 q, i;
	static const u8 order[2][4] = { {0, 1, 3, 2}, {0, 1, 2, 2} };

	nj_w32(m, sp - 4, r[14]);
	nj_w32(m, sp - 8, r[13]);
	nj_w32(m, sp - 12, r[12]);
	nj_w32(m, sp - 16, r[11]);
	nj_w32(m, sp - 20, r[10]);
	nj_w32(m, sp - 24, r[9]);
	nj_w32(m, sp - 28, r[8]);
	q = sp - 28 - 232;
	r[0] = 4;
	r[10] = 3;
	r[14] = q + 196;
	r[13] = r[14];
	nj_w32(m, r[13], r[4]);
	nj_wf(m, r[13] + 4, fr[4]);
	r[0] = 8;
	nj_wf(m, r[13] + 8, fr[5]);
	r[0] = 4;
	r[12] = r[13];
	r[4] = r[13] + 12;
	nj_w32(m, r[4], r[5]);
	r[5] = 0;
	nj_wf(m, r[4] + 4, fr[6]);
	r[0] = 8;
	nj_wf(m, r[4] + 8, fr[7]);
	r[0] = 4;
	r[9] = r[5];
	r[4] = r[13] + 24;
	nj_w32(m, r[4], r[6]);
	r[6] = r[5];
	nj_wf(m, r[4] + 4, fr[8]);
	r[0] = 8;
	r[5] = r[4];
	nj_wf(m, r[4] + 8, fr[9]);
	r[4] = nj_r32(m, r[5]);
	fr[9] = 1.0f;
	r[4] = nj_r32(m, r[4]);
	for (;;)
	{
		r[11] = nj_r32(m, nj_r32(m, r[12]));
		r[3] = r[11] ^ r[4];
		if (r[3])
		{
			/* the light changes sign: the point where it is 0 */
			r[1] = nj_r32(m, r[5]);
			r[0] = 16;
			r[14] = r[6] * 3;
			r[3] = r[9];
			nj_w32(m, q, r[1]);
			r[2] = q;
			r[8] = nj_r32(m, r[12]);
			fr[4] = nj_rf(m, r[1] + 16);
			r[1] = q + 4;
			fr[3] = nj_rf(m, r[8] + 16);
			r[0] = 28;
			fr[2] = nj_nan(fr[4] - fr[3]);
			r[14] = r[14] << 3;
			r[13] = (r[9] * 3) << 3;
			r[3] = nj_r32(m, q);
			fr[4] = nj_nan(fr[4] / fr[2]);
			r[2] += 100;
			fr[5] = nj_rf(m, r[3] + 28);
			r[14] += r[2] + 24;
			r[13] += r[1] + 24;
			fr[3] = nj_rf(m, r[8] + 28);
			r[0] = 4;
			fr[0] = fr[4];
			r[6]++;
			fr[3] = nj_nan(fr[3] - fr[5]);
			fr[2] = fr[5];
			fr[6] = nj_rf(m, r[5] + 4);
			r[9]++;
			fr[5] = fr[9];
			fr[2] = nj_fmac(fr[0], fr[3], fr[2], rz);
			fr[3] = nj_rf(m, r[12] + 4);
			r[0] = 8;
			fr[3] = nj_nan(fr[3] - fr[6]);
			fr[7] = nj_rf(m, r[5] + 8);
			fr[5] = nj_nan(fr[5] / fr[2]);
			fr[2] = fr[6];
			fr[2] = nj_fmac(fr[0], fr[3], fr[2], rz);
			fr[3] = nj_rf(m, r[12] + 8);
			r[0] = 20;
			fr[3] = nj_nan(fr[3] - fr[7]);
			fr[8] = nj_rf(m, r[3] + 20);
			r[3] = JGR_CEL_VIEW;
			fr[6] = fr[2];
			fr[2] = fr[7];
			fr[2] = nj_fmac(fr[0], fr[3], fr[2], rz);
			fr[3] = nj_rf(m, r[8] + 20);
			fr[3] = nj_nan(fr[3] - fr[8]);
			fr[7] = fr[2];
			fr[2] = fr[8];
			fr[2] = nj_fmac(fr[0], fr[3], fr[2], rz);
			fr[0] = nj_rf(m, r[3]);
			fr[2] = nj_nan(fr[2] * fr[0]);
			r[1] = nj_r32(m, q);
			r[0] = 24;
			fr[3] = nj_rf(m, r[8] + 24);
			r[3] += 12;
			fr[10] = nj_rf(m, r[1] + 24);
			r[2] = JGR_CEL_VIEW + 8;
			fr[3] = nj_nan(fr[3] - fr[10]);
			fr[0] = fr[5];
			fr[8] = nj_rf(m, r[2]);
			r[2] = r[4] << 2;
			r[1] = JGR_CEL_VIEW + 4;
			fr[8] = nj_fmac(fr[0], fr[2], fr[8], rz);
			fr[0] = fr[4];
			fr[2] = fr[10];
			fr[2] = nj_fmac(fr[0], fr[3], fr[2], rz);
			fr[0] = nj_rf(m, r[1]);
			fr[4] = nj_rf(m, r[3]);
			nj_wf(m, r[14] - 4, fr[8]);
			fr[2] = nj_nan(fr[2] * fr[0]);
			fr[0] = fr[5];
			fr[4] = nj_fmac(fr[0], fr[2], fr[4], rz);
			nj_wf(m, r[14] - 8, fr[4]);
			nj_wf(m, r[14] - 12, fr[0]);
			nj_wf(m, r[14] - 16, fr[6]);
			nj_wf(m, r[14] - 20, fr[7]);
			r[14] -= 20;
			nj_wf(m, r[13] - 4, fr[8]);
			nj_wf(m, r[13] - 8, fr[4]);
			nj_wf(m, r[13] - 12, fr[0]);
			nj_wf(m, r[13] - 16, fr[6]);
			nj_wf(m, r[13] - 20, fr[7]);
			r[13] -= 20;
			nj_w32(m, q, r[2]);
			r[8] = JGR_CEL_COLOURS;
			r[5] = r[13] - 4;
			if (r[4])
			{
				r[2] += r[8];
				r[3] = r[11] << 2;
				r[0] = nj_r32(m, r[2]);
				r[14] -= 4;
				nj_w32(m, r[14], r[0]);
				r[0] = JGR_CEL_COLOURS;
				r[2] = nj_r32(m, r[0] + r[3]);
				nj_w32(m, r[5], r[2]);
			}
			else
			{
				r[0] = r[11] << 2;
				r[3] = nj_r32(m, r[0] + r[8]);
				r[0] = JGR_CEL_COLOURS;
				r[14] -= 4;
				nj_w32(m, r[14], r[3]);
				r[2] = nj_r32(m, q);
				r[3] = nj_r32(m, r[0] + r[2]);
				nj_w32(m, r[5], r[3]);
			}
		}
		/* the vertex to its side's list */
		r[5] = nj_r32(m, r[12]) + 4;
		if (r[11])
		{
			r[4] = (r[6] * 3) << 3;
			r[2] = q + 100;
			r[4] += r[2] + 24;
			r[6]++;
		}
		else
		{
			r[4] = (r[9] * 3) << 3;
			r[2] = q + 4;
			r[4] += r[2];
			r[9]++;
			r[4] += 24;
		}
		fr[3] = nj_rf(m, r[5]);
		r[0] = 4;
		r[3] = r[11] << 2;
		nj_wf(m, r[4] - 4, fr[3]);
		x->t = --r[10] == 0;
		fr[3] = nj_rf(m, r[5] + 4);
		nj_wf(m, r[4] - 8, fr[3]);
		fr[3] = nj_rf(m, r[5] + 8);
		r[5] = r[12];
		nj_wf(m, r[4] - 12, fr[3]);
		fr[3] = nj_rf(m, r[12] + 4);
		r[0] = 8;
		nj_wf(m, r[4] - 16, fr[3]);
		fr[3] = nj_rf(m, r[12] + 8);
		r[0] = JGR_CEL_COLOURS;
		nj_wf(m, r[4] - 20, fr[3]);
		r[2] = nj_r32(m, r[0] + r[3]);
		nj_w32(m, r[4] - 24, r[2]);
		r[4] = r[11];
		r[12] += 12;
		if (x->t)
			break;
	}
	/* the two parts, each a strip: the lit (a triangle or a quad, its
	 * fourth before its third) and the unlit */
	for (i = 0; i < 2; i++)
	{
		const u32 list = i ? q + 4 : q + 100;
		const u32 count = i ? r[9] : r[6];
		const u8 *o = order[count == 3];
		u32 k;

		for (k = 0; k < 4; k++)
		{
			const u32 e = list + 24u * o[k];
			const int last = k == 3 || (count == 3 && k == 2);
			u32 w;

			if (count == 3 && k == 3)
				break;
			r[4] = e;
			r[7] += 28;
			for (w = 0; w < 5; w++)
			{
				fr[3] = nj_rf(m, r[4]);
				r[4] += 4;
				r[7] -= 4;
				nj_wf(m, r[7], fr[3]);
			}
			fr[3] = nj_rf(m, r[4]);
			r[7] -= 4;
			nj_wf(m, r[7], fr[3]);
			if (last)
				r[5] = 0xF0000000u;
			else
				r[14] = 0xE0000000u;
			r[7] -= 4;
			nj_w32(m, r[7], last ? r[5] : r[14]);
			nj_pref(m, r[7]);
			r[7] += 32;
			if (!last && k == 1)
			{
				r[0] = i ? r[9] : r[6];
				x->t = r[0] == 3;
			}
		}
	}
	r[1] = 232;
	r[0] = r[7];
	/* (its pops) */
	r[8]  = nj_r32(m, sp - 28);
	r[9]  = nj_r32(m, sp - 24);
	r[10] = nj_r32(m, sp - 20);
	r[11] = nj_r32(m, sp - 16);
	r[12] = nj_r32(m, sp - 12);
	r[13] = nj_r32(m, sp - 8);
	r[14] = nj_r32(m, sp - 4);
}

/* 0x8C2944EA: r4 the strips, r5 the table, r6 how many, r7 the store
 * queue, fr4 the scale of u and v */
static int jgr_cel_strip(Sh4Context *c, const pdc_ninja_mem_t *m)
{
	nj_cpu_t z;
	nj_cpu_t *const x = &z;
	float *const fr = x->fr;
	u32 *const r = x->r;
	const int rz = c->fpscr.RM == 1;
	const u32 sp = c->r[15], s = sp - 64;
	u32 n, w;

	/* (a triangle cut sends seven vertices more, and the one before it) */
	n = jg_cel_stream(m, c->r[4], c->r[6], c->r[5], 1, 8);
	if (!n || !nj_main(s - 260, 324) || !nj_sq(m, c->r[7], n * 32u + 32u)
			|| !nj_main(JGR_CEL_VIEW, 0x44))
		return 0;
	memcpy(r, c->r, sizeof(z.r));
	memcpy(fr, &c->xffr[16], sizeof(z.fr));
	x->fpul = c->fpul;
	nj_w32(m, sp - 4, r[14]);
	nj_w32(m, sp - 8, r[13]);
	nj_w32(m, sp - 12, r[12]);
	nj_w32(m, sp - 16, r[11]);
	nj_w32(m, sp - 20, r[10]);
	nj_w32(m, sp - 24, r[9]);
	nj_w32(m, sp - 28, r[8]);
	nj_wf(m, sp - 32, fr[15]);
	nj_wf(m, sp - 36, fr[14]);
	nj_wf(m, sp - 40, fr[13]);
	nj_wf(m, sp - 44, fr[12]);
	nj_w32(m, sp - 48, c->pr);
	r[8] = JGR_CEL_COLOURS;
	r[10] = r[7];
	r[9] = r[4];
	nj_w32(m, s + 8, r[5]);
	nj_w32(m, s + 12, r[6]);
	nj_wf(m, s, fr[4]);
	do
	{
		r[12] = NJ_SX16(nj_r16(m, r[9]));
		r[3] = nj_r32(m, s + 8);
		r[4] = (NJ_SX16(nj_r16(m, r[9] + 2)) << 5) + r[3];
		r[9] += 4;
		fr[13] = 1.0f;
		if ((s32)r[12] < 0)
		{
			r[12] = 0u - r[12];
			fr[13] = -1.0f;
		}
		r[3] = NJ_SX16(nj_r16(m, r[9]));
		r[14] = 0;
		fr[6] = nj_rf(m, s);
		r[12] -= 2;
		x->fpul = r[3];
		r[3] = NJ_SX16(nj_r16(m, r[9] + 2));
		fr[3] = (float)(s32)x->fpul;
		x->fpul = r[3];
		r[13] = NJ_SX16(nj_r16(m, r[9] + 4));
		r[9] += 6;
		r[3] = nj_r32(m, s + 8);
		r[13] = (r[13] << 5) + r[3];
		fr[4] = fr[3];
		fr[3] = (float)(s32)x->fpul;
		fr[4] = nj_nan(fr[4] * fr[6]);
		fr[5] = fr[3];
		fr[5] = nj_nan(fr[5] * fr[6]);
		r[3] = NJ_SX16(nj_r16(m, r[9]));
		x->fpul = r[3];
		r[3] = NJ_SX16(nj_r16(m, r[9] + 2));
		r[9] += 4;
		fr[3] = (float)(s32)x->fpul;
		x->fpul = r[3];
		fr[15] = fr[3];
		fr[3] = (float)(s32)x->fpul;
		fr[15] = nj_nan(fr[15] * fr[6]);
		fr[14] = fr[3];
		fr[14] = nj_nan(fr[14] * fr[6]);
		for (;;)
		{
			r[3] = nj_r32(m, s + 8);
			r[11] = (NJ_SX16(nj_r16(m, r[9])) << 5) + r[3];
			r[3] = NJ_SX16(nj_r16(m, r[9] + 2));
			r[0] = 4;
			fr[2] = nj_rf(m, s);
			x->fpul = r[3];
			r[3] = NJ_SX16(nj_r16(m, r[9] + 4));
			r[9] += 6;
			fr[3] = (float)(s32)x->fpul;
			x->fpul = r[3];
			fr[12] = fr[3];
			fr[3] = (float)(s32)x->fpul;
			fr[12] = nj_nan(fr[12] * fr[2]);
			fr[3] = nj_nan(fr[3] * fr[2]);
			nj_wf(m, s + 4, fr[3]);
			r[0] = 8;
			fr[3] = nj_rf(m, r[4] + 8);
			fr[6] = nj_rf(m, r[13] + 8);
			r[0] = 4;
			fr[2] = nj_rf(m, r[11] + 4);
			fr[7] = nj_rf(m, r[13] + 4);
			fr[3] = nj_nan(fr[3] - fr[6]);
			fr[2] = nj_nan(fr[2] - fr[7]);
			fr[3] = nj_nan(fr[3] * fr[2]);
			fr[2] = nj_rf(m, r[4] + 4);
			r[0] = 8;
			fr[1] = nj_rf(m, r[11] + 8);
			fr[2] = nj_nan(fr[2] - fr[7]);
			fr[1] = nj_nan(fr[1] - fr[6]);
			fr[2] = nj_nan(fr[2] * fr[1]);
			fr[3] = nj_nan(fr[3] - fr[2]);
			fr[2] = 0.0f;
			fr[3] = nj_nan(fr[3] * fr[13]);
			x->t = fr[2] > fr[3];
			if (x->t)
			{
				/* facing: the light at its three vertices */
				r[5] = nj_r32(m, r[4]);
				r[3] = nj_r32(m, r[13]);
				r[2] = nj_r32(m, r[11]);
				r[5] += r[3] + r[2];
				if (r[5])
					r[0] = r[5];
				if (r[5] == 0 || r[0] == 3)
				{
					if (!r[14])
					{
						r[0] = nj_r32(m, r[4]) << 2;
						r[5] = r[4] + 4;
						r[3] = 0xE0000000u;
						fr[7] = nj_rf(m, r[5]);
						r[4] = nj_r32(m, r[0] + r[8]);
						fr[8] = nj_rf(m, r[5] + 4);
						fr[6] = nj_rf(m, r[5] + 8);
						r[5] += 8;
						r[10] = jg_vertex(m, r[10], r[4], fr[5], fr[4], fr[6], fr[8], fr[7], r[3]);
						r[14]++;
					}
					r[4] = r[13] + 4;
					fr[6] = nj_rf(m, r[4]);
					r[0] = nj_r32(m, r[13]) << 2;
					fr[5] = nj_rf(m, r[4] + 4);
					r[3] = 0xE0000000u;
					fr[4] = nj_rf(m, r[4] + 8);
					r[4] = nj_r32(m, r[0] + r[8]);
					r[10] = jg_vertex(m, r[10], r[4], fr[14], fr[15], fr[4], fr[5], fr[6], r[3]);
					r[14]++;
				}
				else
				{
					/* lit and unlit: the strip ends, and the triangle is cut */
					if (r[14])
					{
						r[5] = r[13] + 4;
						fr[8] = nj_rf(m, r[5]);
						r[0] = nj_r32(m, r[13]) << 2;
						fr[7] = nj_rf(m, r[5] + 4);
						r[3] = 0xF0000000u;
						fr[6] = nj_rf(m, r[5] + 8);
						r[5] = nj_r32(m, r[0] + r[8]);
						r[10] = jg_vertex(m, r[10], r[5], fr[14], fr[15], fr[6], fr[7], fr[8], r[3]);
						r[14] = 0;
					}
					r[0] = 4;
					r[7] = r[10];
					fr[9] = nj_rf(m, s + 4);
					r[6] = r[11];
					fr[6] = fr[15];
					fr[8] = fr[12];
					fr[7] = fr[14];
					r[5] = r[13];
					jg_cel_cut(m, x, s, rz);
					r[10] = r[0];
				}
			}
			else if (r[14])
			{
				r[4] = r[13] + 4;
				fr[5] = nj_rf(m, r[4]);
				r[0] = nj_r32(m, r[13]) << 2;
				fr[6] = nj_rf(m, r[4] + 4);
				r[3] = 0xF0000000u;
				fr[4] = nj_rf(m, r[4] + 8);
				r[4] = nj_r32(m, r[0] + r[8]);
				r[10] = jg_vertex(m, r[10], r[4], fr[14], fr[15], fr[4], fr[6], fr[5], r[3]);
				r[14] = 0;
			}
			r[2] = r[9] + 6;
			fr[4] = fr[15];
			r[4] = r[13];
			fr[15] = fr[12];
			r[0] = 4;
			x->t = --r[12] == 0;
			r[13] = r[11];
			fr[13] = nj_f(nj_u(fr[13]) ^ 0x80000000u);
			fr[5] = fr[14];
			fr[14] = nj_rf(m, s + 4);
			if (x->t)
				break;
		}
		if (r[14])
		{
			r[4] = r[11] + 4;
			fr[5] = nj_rf(m, r[4]);
			r[0] = nj_r32(m, r[11]) << 2;
			fr[6] = nj_rf(m, r[4] + 4);
			r[3] = 0xF0000000u;
			fr[4] = nj_rf(m, r[4] + 8);
			r[4] = nj_r32(m, r[0] + r[8]);
			r[0] = 4;
			fr[3] = nj_rf(m, s + 4);
			r[10] = jg_vertex(m, r[10], r[4], fr[3], fr[12], fr[4], fr[6], fr[5], r[3]);
		}
		r[2] = nj_r32(m, s + 12) - 1;
		x->t = r[2] == 0;
		nj_w32(m, s + 12, r[2]);
	} while (!x->t);
	r[0] = r[10];
	fr[12] = nj_rf(m, sp - 44);
	fr[13] = nj_rf(m, sp - 40);
	fr[14] = nj_rf(m, sp - 36);
	fr[15] = nj_rf(m, sp - 32);
	for (w = 8; w <= 14; w++)
		r[w] = nj_r32(m, sp - 4 * (15 - w));
	memcpy(c->r, r, sizeof(z.r));
	memcpy(&c->xffr[16], fr, sizeof(z.fr));
	c->fpul = x->fpul;
	c->sr.T = 1;
	return 1;
}

/* The code table */
/* Ninja's chunk routines (patch_ninja.c), and what they are */
static const struct { u32 pc; u8 kind; } jgr_ninja[] =
{
	{JGR_CNK_STRIP, PDC_NINJA_CNK_STRIP},
	{JGR_CNK_V, PDC_NINJA_CNK_V}, {JGR_CNK_VN, PDC_NINJA_CNK_VN}, {JGR_CNK_VC, PDC_NINJA_CNK_VC},
	{JGR_CNK_VW, PDC_NINJA_CNK_VW}, {JGR_CNK_NEAR, PDC_NINJA_CNK_NEAR}
};
#define JGR_NINJA (sizeof(jgr_ninja) / sizeof(jgr_ninja[0]))

static const pdc_patch_write_t jgr_code_off[] =
{
	{JGR_VOL_TRI, JGR_PUSH_R14, 16}, {JGR_CNK_STRIP, NJ_PUSH_R10, 16}, {JGR_CEL_FLAT, JGR_PUSH_R13, 16},
	{JGR_CNK_V, NJ_ADD20_R4, 16}, {JGR_CNK_VN, NJ_PUSH_FR15, 16}, {JGR_VOL_V, JGR_POP_R1, 16},
	{JGR_CEL_V, JGR_PUSH_FR15, 16}, {JGR_CEL_STRIP, JGR_PUSH_R14, 16},
	{JGR_CNK_VC, NJ_ADD20_R4, 16}, {JGR_CNK_VW, NJ_ADD20_R4, 16}, {JGR_CNK_NEAR, NJ_LOAD_R1, 16}
};
static const pdc_patch_write_t jgr_code_on[] =
{
	{JGR_VOL_TRI, PDC_PATCH_TRAP, 16}, {JGR_CNK_STRIP, PDC_PATCH_TRAP, 16}, {JGR_CEL_FLAT, PDC_PATCH_TRAP, 16},
	{JGR_CNK_V, PDC_PATCH_TRAP, 16}, {JGR_CNK_VN, PDC_PATCH_TRAP, 16}, {JGR_VOL_V, PDC_PATCH_TRAP, 16},
	{JGR_CEL_V, PDC_PATCH_TRAP, 16}, {JGR_CEL_STRIP, PDC_PATCH_TRAP, 16},
	{JGR_CNK_VC, PDC_PATCH_TRAP, 16}, {JGR_CNK_VW, PDC_PATCH_TRAP, 16}, {JGR_CNK_NEAR, PDC_PATCH_TRAP, 16}
};

static const pdc_patch_write_t *code(int on, size_t *count)
{
	*count = sizeof(jgr_code_on) / sizeof(jgr_code_on[0]);
	return on ? jgr_code_on : jgr_code_off;
}

/* the Ninja routine at pc, -1 for none */
static int jgr_ninja_kind(u32 pc)
{
	size_t i;

	for (i = 0; i < JGR_NINJA; i++)
		if (jgr_ninja[i].pc == pc)
			return jgr_ninja[i].kind;
	return -1;
}

static int jgr_geo_pc(u32 pc)
{
	return jgr_ninja_kind(pc) >= 0 || pc == JGR_VOL_V || pc == JGR_VOL_TRI || pc == JGR_CEL_V
		|| pc == JGR_CEL_STRIP || pc == JGR_CEL_FLAT;
}

/* The instruction a trap stands for, and the routine on from it */
static void jgr_geo_own(u32 pc, Sh4Context *cpu)
{
	const int kind = jgr_ninja_kind(pc);

	if (kind >= 0)
	{
		pdc_ninja_own((unsigned)kind, pc, cpu);
		return;
	}
	switch (pc)
	{
		case JGR_CEL_V:
			/* fmov fr15,@-r15: as the lit chunk vertices' */
			pdc_ninja_own(PDC_NINJA_CNK_VN, pc, cpu);
			return;
		case JGR_VOL_V:
			cpu->r[1] = ReadMem32_nommu(cpu->r[4]);
			cpu->r[4] += 4;
			break;
		case JGR_CEL_FLAT:
			cpu->r[15] -= 4;
			WriteMem32_nommu(cpu->r[15], cpu->r[13]);
			break;
		default:    /* mov.l r14,@-r15 (JGR_VOL_TRI, JGR_CEL_STRIP) */
			cpu->r[15] -= 4;
			WriteMem32_nommu(cpu->r[15], cpu->r[14]);
			break;
	}
	cpu->pc = pc + 2;
}

static int jgr_geo_trap(u32 pc, Sh4Context *cpu)
{
	pdc_ninja_mem_t m;
	int done = 0;

	if (pdc_patch_manager_code() && !cpu->fpscr.PR && !cpu->fpscr.SZ)
	{
		const int kind = jgr_ninja_kind(pc);

		pdc_ninja_mem_now(&m);
		if (kind >= 0)
			done = pdc_ninja_run((unsigned)kind, pc, kind == PDC_NINJA_CNK_NEAR ? JGR_CNK_CLIP : 0, cpu, &m);
		else
			switch (pc)
			{
				case JGR_VOL_TRI:   done = jgr_vol_tri(cpu, &m); break;
				case JGR_CEL_FLAT:  done = jgr_cel_flat(cpu, &m); break;
				case JGR_VOL_V:     done = jgr_vol_v(cpu, &m); break;
				case JGR_CEL_V:     done = jgr_cel_v(cpu, &m); break;
				case JGR_CEL_STRIP: done = jgr_cel_strip(cpu, &m); break;
			}
		if (done)
		{
			cpu->pc = cpu->pr;
			return 1;
		}
	}
	jgr_geo_own(pc, cpu);
	return 1;
}

/* Text the logic draws (the menus' SAVE?, YES, NO: 0x8C0C0D60, which
 * every text goes through, called while the logic runs) is in the
 * render after the step alone: the game's other renders of the step had
 * none (black). TEXT is the step after a logic that drew text; its
 * pictures are the first render's, held (held()). */
static int jgr_text_trap(u32 pc, Sh4Context *cpu)
{
	u8 *ctl = pdc_patch_ram(JGR_CTL);

	if (rd32(ctl + CTL_TURN) == 1 && rd32(ctl + CTL_DRAW) == 0)
		wr32(ctl + CTL_TEXT, rd32(ctl + CTL_STEPS) + 1);
	/* (sts.l pr,@-r15) */
	cpu->r[15] -= 4;
	WriteMem32_nommu(cpu->r[15], cpu->pr);
	cpu->pc = pc + 2;
	return 1;
}

/* A step whose logic drew text: its renders after the first are not
 * shown (the game renders as the turn's code turns) */
static int held(void)
{
	const u8 *ctl = pdc_patch_ram(JGR_CTL);

	return jgr_there() && rd32(ctl + CTL_TEXT) == rd32(ctl + CTL_STEPS)
		&& rd32(ctl + CTL_PHASE) != 0;
}

static int trap(unsigned fps, u32 pc, Sh4Context *cpu)
{
	const jgr_site_t *site;

	(void)fps;
	/* (Expansion RAM Enhancements' reads of the disc) */
	if ((pc == JGR_GD_REQ || pc == JGR_GD_REQ_RET || pc == JGR_GD_STAT_DONE || pc == JGR_GD_STAT_FAKE)
			&& pdc_patch_manager_xram())
		return jgr_gd_trap(pc, cpu);
	/* (Fast I/O Enhancements': at any setting, for a state on its way) */
	if (pc == JGR_FAST_SITE || pc == JGR_FAST_CHECK || pc == JGR_FAST_READ || pc == JGR_FAST_CARD)
		return jgr_fast_trap(pc, cpu);
	/* (and its sections') */
	if ((pc == JGR_SEC_LOOP_END || (pc >= JGR_SEC_STUB && pc < JGR_SEC_STUB + JGR_SEC_SITES * 4))
			&& pdc_patch_manager_xram())
		return jgr_sec_trap(pc, cpu);
	if (pc == JGR_TRAP_LEFT)
	{
		/* The last turn of the turn's code is over: it returns as the
		 * turn does, and the game's own words are written now, before
		 * the loop can come this way again */
		cpu->r[8]   = rd32(pdc_patch_ram(cpu->r[15]));
		cpu->pr     = rd32(pdc_patch_ram(cpu->r[15] + 4));
		cpu->r[15] += 8;
		cpu->r[0]   = 0;
		cpu->pc     = cpu->pr;
		if (jgr_leaving)
		{
			size_t i;

			jgr_leave(0);
			for (i = 0; i < JGR_WRITES; i++)
			{
				const pdc_patch_write_t *w = &jgr_off[i];

				if (w->bits == 32)
				{
					if (ReadMem32_nommu(w->address) != w->value)
						WriteMem32_nommu(w->address, w->value);
				}
				else if (ReadMem16_nommu(w->address) != (u16)w->value)
					WriteMem16_nommu(w->address, (u16)w->value);
			}
		}
		return 1;
	}
	if (pc == JGR_TEXT)
		return jgr_text_trap(pc, cpu);
	/* (Code Optimizations' routines) */
	if (jgr_geo_pc(pc))
		return jgr_geo_trap(pc, cpu);
	site = jgr_site(pc);
	if (!site)
		return 0;
	/* The allocator, in a draw between two steps, called by code whose
	 * stores are not all traps: what it does cannot be taken back alone,
	 * so nothing of this draw is */
	if (pc >= JGR_ALLOC && pc < JGR_ALLOC_END)
	{
		u8 *ctl = pdc_patch_ram(JGR_CTL);

		if (rd32(ctl + CTL_DRAW) == 1 && rd32(ctl + CTL_TAINT) == 0 && !jgr_owns(cpu->pr))
		{
			wr32(ctl + CTL_TAINT, 1);
			wr32(ctl + CTL_ALIEN, rd32(ctl + CTL_ALIEN) + 1);
		}
	}
	if (site->slot)
	{
		int link;
		const u32 target = jgr_branch_of(cpu, site->op, pc, &link);

		if (!target)
			return 0;
		if (link)
			cpu->pr = pc + 4;
		if (!jgr_store(cpu, site->slot))
			return 0;
		cpu->pc = target;
	}
	else
	{
		if (!jgr_store(cpu, site->op))
			return 0;
		cpu->pc = pc + 2;
	}
	return 1;
}

/* ---- Graphics Enhancements: farther, and the detailed models ----
 *
 * What the game's drawing leaves out or makes plainer by distance, in
 * every level (docs/patch-jgr.md, "Graphics Enhancements"; the census is
 * there). By the drawing's own routines and tables, not by level:
 *
 *  - The blocks drawn. Each level's drawing (five of them: the loop of
 *    instructions is the same in each) draws the block the camera is in
 *    and the blocks that block's list names (the level's table at
 *    *0x8C2E2DF8). Twice as far: the loop calls jgr_gfx_area, which also
 *    draws the blocks the named blocks' lists name, each once, while the
 *    graphics library's buffer of polygons has room; a block of
 *    a part of the level that is not loaded is still left out by the
 *    level's own drawing of a block. The table is not changed: the logic
 *    asks it (0x8C0C2CF8) which blocks are near.
 *  - The circles. An object of a block is drawn if it is in one of three
 *    circles on the ground ahead of the camera (tests 0x8C0C3498,
 *    0x8C0C34C0, 0x8C0C3470): centres the drawing puts ahead of the camera,
 *    radii a level sets. Twice as far: each test goes to jgr_gfx_area's,
 *    which tests the object at half its distance from the camera, the
 *    circle with its centre twice as far ahead and twice the radius (it
 *    holds the game's own). The third circle is also the test of two kinds
 *    of object's logic in Benten-cho (called from 0x8C058B3A, 0x8C05AD76):
 *    called from there it is the game's own test (the guard below).
 *  - Two distances the drawing leaves things out past: 650 (a list of the
 *    first street, 0x8C031370) and 1200 (an object of every level,
 *    0x8C03EA30): 1300 and 2400.
 *  - The detail. Lists and objects that draw a plainer model past a
 *    distance: every such distance the drawing compares with (squared, in
 *    the program, or a level's table of them; or not squared, in two
 *    levels' tables): past everything. No variable is written. */
/* Where the first version of the option had its test of a circle (in
 * the room FPS Unlock's turn leaves): cleared, for a state saved with it */
#define JGR_GFX_OLD       0x8C004180u
#define JGR_GFX_OLD_WORDS 12u
#define JGR_GFX_CAMERA    0x8C2E2E84u

/* The option's code, in memory the game never uses (0x8C10F800 to
 * 0x8C173800: zero in every state, and no word of the program points
 * into it).
 *
 * The test of a circle, at 0x8C172000 (r1: the circle's centre, z then x,
 * its radius squared 12 bytes after; fr4, fr5: the object's x and z):
 * first, with a block being drawn (vars +44, 0 to 63), the object's x and
 * z widen that block's place (at 0x8C172900, 16 bytes a block: its least
 * and most x, its least and most z, of the objects tested while it was
 * drawn), and where r2 points at the object's x, y and z (as the levels'
 * drawings call the test: checked against fr4 and fr5), its y lowers the
 * block's lowest (at 0x8C172D00, a word a block); then
 *   the object brought towards the camera, then the game's own test (the
 *   guard's below): its distance from the camera along the line to the
 *   circle's centre times the word at 0x8C172E08 (a half twice as far,
 *   else 1), and across that line times the word at 0x8C172E00 (that
 *   half, less again for Widescreen's shapes: 1/k). (A circle ahead of
 *   the camera stands for what is ahead; brought nearer across as much
 *   as ahead, an object far to a side of a wide picture would be taken
 *   out of the circle rather than into it.)
 *
 * The blocks' drawing, at 0x8C1720E4 (r4: the level's drawing of a
 * block), each block once (r10, r11: the blocks marked), each named at
 * vars +44 while it is drawn (-1 after):
 *  1. the block the camera is in and the blocks its list names (what the
 *     game draws);
 *  2. the blocks the lists of 1's blocks name (the extra blocks of the
 *     first versions), each counted;
 *  3. every block of the level's table (until an entry whose first word
 *     is not 0) near the camera: its place known and reaching into one of
 *     the three circles ahead as the option has them (1 / l_invs as far
 *     and as wide: at 0x8C172E04), or it put something in the buffer when last drawn here
 *     (bits at 0x8C172880); one that puts nothing in the buffer (nothing
 *     of it in view) is not counted. A block's place: the least and most
 *     x and z of its objects the circles' tests saw while it was drawn
 *     (forgotten when the level's table moves: vars +48);
 *  4. the blocks the lists of 3's near blocks name, each counted: what the
 *     game would draw with the camera in those blocks, so that a block no
 *     list within reach names is drawn as it comes near (and its place
 *     gets known). A block no circle's test has seen is not drawn for
 *     itself: what of a block no circle tests is drawn however far.
 * And 2 to 4 draw a block only where it stands with its surroundings
 * (grounded): every block its list names loaded, by the level's own test
 * of its part (found at the start of the level's drawing of a block: the
 * part of a block, then whether it is 2, loaded; a drawing that does not
 * start so is taken as loaded), and its lowest object not 200 above the
 * level the camera is at (vars +52: the most of the camera's y and the
 * lowest points of its block and its list). Shibuya-cho's elevated road
 * (blocks 54, 56, 58, seen from the highway of state 50) hung in the sky
 * otherwise: its supports are blocks of a part not loaded from there, and
 * the road stands 300 above the highway.
 * 2 to 4 are drawn up to a count kept from picture to picture, and while
 * the library's buffer has room (vars: +0 64 less the count, +4 the most
 * a block of 2 to 4 put in the buffer in the last picture that drew one,
 * +8 the game's step it last grew at, +12 steps in a row it could have
 * grown, +16 to +24 the last picture's block and blocks drawn, +28 this
 * picture's most, +32 a count of the times the buffer was short, +36
 * what the pictures put in the buffer after the blocks, +40 where the
 * blocks left off, +56 whether the last block looked at had no place,
 * +52 the level of the camera's area, +60 1 while the count is held for
 * want of room):
 *  - the spare (resv): 64 KB and twice +36, at most 512 KB; a quarter of
 *    the buffer while nothing is measured (+36 0, as in the first picture
 *    from an older state). +36 is measured on entry: the library's four
 *    last sizes of its opaque list (0x8C32DC0C to 0x8C32DC18, from its
 *    start, 0x8C32DBBC), the most of them, past where the last picture's
 *    blocks left off (+40); the most of that and +36 less a 64th of it.
 *    The quarter the first versions kept was more than four times what
 *    is drawn after the blocks in most cities (state 50's elevated
 *    highway: 14 KB), and it left a building out for good there.
 *  - before a block of 2 to 4, the spare and the dearest block of late
 *    not left (room): no more blocks, the buffer short (+32) and, in 2
 *    and 4, the count the blocks counted so far, at once (not with
 *    nothing measured yet, as in the first picture from an older state).
 *  - the count reached (capped): +60 whether the buffer's room is less
 *    than the spare and the dearest block of late; once a game step, with
 *    the room, a step more in a row; two in a row, one more block.
 *  - the camera in another block than the last picture's: the count let
 *    go (+0 to 0), the room alone deciding.
 * So a block is not drawn and left out picture by picture as the buffer's
 * use goes up and down by a little, and a frame does not overfill the
 * buffer. (Code as assembled: docs/patch-jgr.md writes the steps out.)
 * l_cur 0x8C0C2224, l_tab 0x8C2E2DF8, l_log1 0x8C058B3E, l_log2 0x8C05AD7A,
 * l_test 0x8C172000, l_cam 0x8C2E2E84, l_invs 0x8C172238, l_put 0x8C32EE98 (where the graphics
 * library puts the next opaque polygon, in its buffer of them), l_end
 * 0x8C32DBCC (the buffer's end), l_spare 0x40000, l_vars 0x8C172800,
 * l_step 0x8C2C380C (the game's count of steps), the circles 0x8C2E2D10,
 * 0x8C2E2CFC, 0x8C2E2D24. The library's buffer of a frame's opaque
 * polygons is a megabyte (0x8C5E6B40 to 0x8C6DAE00); filled past it the
 * frame's first polygons are lost.
 * The third circle's guard, at 0x8C17269E (r1: the third circle): sts pr,r0
 *   / mov.l l_log1,r2 / cmp/eq r2,r0 / bt own / mov.l l_log2,r2
 *   / cmp/eq r2,r0 / bt own / mov.l l_test,r0 / jmp @r0 / nop
 *   own: the game's test of the circle at r1 / rts / movt r0 */
#define JGR_GFX_AREA       0x8C172000u
#define JGR_GFX_AREA_WORDS 470u
#define JGR_GFX_GUARD      0x8C17269Eu
#define JGR_GFX_LOOP_TO    0x8C1720E4u
#define JGR_GFX_TEST       0x8C172000u
/* the scale the test of a circle takes an object's distance from the
 * camera by: a half twice as far, less again for Widescreen's shapes */
#define JGR_GFX_INVS       0x8C172E00u
static const u32 jgr_gfx_area[JGR_GFX_AREA_WORDS] =
{
	0x503BD331u, 0x3036E33Fu, 0x40088932u, 0xD3324008u, 0xF038330Cu, 0x8B00F045u,
	0x7304F34Au, 0xF405F038u, 0xF34A8B00u, 0xF0387304u, 0x8B00F055u, 0x7304F35Au,
	0xF505F038u, 0xF35A8B00u, 0xD6246523u, 0x8B173562u, 0x3562D623u, 0x66538914u,
	0x2679E703u, 0x8B0F2668u, 0xF044F058u, 0x75088B0Cu, 0xF054F058u, 0x75FC8B08u,
	0x4009F158u, 0x360CD61Bu, 0xF015F068u, 0xF61A8B00u, 0xF628D21Au, 0xF7287208u,
	0xF571F461u, 0xF871F818u, 0x73046313u, 0xF961F938u, 0xFA92FA9Cu, 0xFB82FB8Cu,
	0xFB4CFAB0u, 0xF05CFB92u, 0xFB00F082u, 0xF308D010u, 0xF2087008u, 0xF432F231u,
	0xF08DF532u, 0x8B07FA05u, 0xFB22FBA3u, 0xF0B2F09Cu, 0xF08CF400u, 0xF500F0B2u,
	0xA2F6F460u, 0x0009F570u, 0x8C172800u, 0x8C000000u, 0x8CFFFFF0u, 0x8C172D00u,
	0x8C172900u, 0x8C2E2E84u, 0x8C172E00u, 0x2F864F22u, 0x2FA62F96u, 0x2FC62FB6u,
	0x2FE62FD6u, 0xD08D6843u, 0x0009400Bu, 0x89014011u, 0x0009A109u, 0xD1906903u,
	0x32005214u, 0xE2008901u, 0xD08C2122u, 0x521C6002u, 0x89023200u, 0xB255110Cu,
	0xE0000009u, 0xB28B110Fu, 0xEA000009u, 0xB10DEB00u, 0xB2726493u, 0xB2AA6493u,
	0x6C036493u, 0x441164C2u, 0xB1038B06u, 0x8B010009u, 0x64C2B267u, 0x7C04AFF6u,
	0xD17DEE00u, 0x1107E000u, 0x0009B15Bu, 0x6493B297u, 0x64C26C03u, 0x89014411u,
	0x0009A091u, 0x0009B28Fu, 0x64D26D03u, 0x8B154411u, 0x0009B0E8u, 0xB16F8B10u,
	0x890364D2u, 0x64D2B0F4u, 0x0009A00Au, 0xB10B64D2u, 0x64D2E500u, 0x8B018801u,
	0x0009A08Au, 0x89788802u, 0x7D04AFE7u, 0x7C04AFDDu, 0xD066EC00u, 0x61C36002u,
	0x41004108u, 0x6102301Cu, 0x8B302118u, 0xD15E5001u, 0x8B2C3012u, 0x3012D15Du,
	0xB0BF8929u, 0x8B2264C3u, 0x64C3B1A8u, 0xD15C8B03u, 0x30D0501Eu, 0xB0C78903u,
	0xA01864C3u, 0xB13B0009u, 0x8BF864C3u, 0xB0DBE501u, 0x64C364C3u, 0x8B018801u,
	0x0009A05Au, 0x8B0A8802u, 0x0009B0B6u, 0x5218D150u, 0x11287201u, 0x2008501Eu,
	0xA0738B01u, 0x7C010009u, 0x3C03E040u, 0xEC008BC5u, 0x6002D048u, 0x410861C3u,
	0x301C4100u, 0x21186102u, 0x50018B2Bu, 0x3012D140u, 0xD1408B27u, 0x89243012u,
	0x64C3B170u, 0xB2228B1Du, 0x6D0364C3u, 0x441164D2u, 0xB07B8B17u, 0x8B120009u,
	0x64D2B102u, 0xB0878903u, 0xA00C64D2u, 0x64D20009u, 0xE500B09Eu, 0x880164D2u,
	0xA01D8B01u, 0x88020009u, 0xA00A8B01u, 0xAFE50009u, 0x7C017D04u, 0x3C03E040u,
	0xA0378BCAu, 0xAF8B0009u, 0xB06DED00u, 0xD12C0009u, 0x20085019u, 0x5018892Eu,
	0x11087001u, 0x30E8E040u, 0xE0002102u, 0x1103A026u, 0x0009B05Eu, 0x6002D01Fu,
	0x6222D21Du, 0xB1AF3208u, 0xD1210009u, 0x303C5011u, 0x03293206u, 0x3038E001u,
	0xD01B110Fu, 0x52126002u, 0x890F3200u, 0x23381102u, 0x5013890Au, 0xE2027001u,
	0x8B033023u, 0x72FF6212u, 0xE0002122u, 0x1103A002u, 0x1103E000u, 0x5017D112u,
	0x89002008u, 0x11941101u, 0x11B611A5u, 0x6002D009u, 0xE0FF110Au, 0x6EF6110Bu,
	0x6CF66DF6u, 0x6AF66BF6u, 0x68F669F6u, 0x000B4F26u, 0x00090009u, 0x8C0C2224u,
	0x8C32DBCCu, 0x8C32EE98u, 0x8C000000u, 0x8D000000u, 0x8C2C380Cu, 0x8C2E2DF8u,
	0x8C172800u, 0x3406E03Fu, 0xE101890Cu, 0xE020414Du, 0x89033403u, 0x8B052A18u,
	0x2A1B000Bu, 0x8B012B18u, 0x2B1B000Bu, 0x0008000Bu, 0x414DE101u, 0xE0206117u,
	0x89013403u, 0x2A19000Bu, 0x2B19000Bu, 0xB14B4F22u, 0x4F260009u, 0x5011D1D9u,
	0xD0D5330Cu, 0xD1D56002u, 0x31386112u, 0x40004008u, 0x41004108u, 0x3106000Bu,
	0x2F564F22u, 0xD1D12F46u, 0xE2406012u, 0x3E233208u, 0xBFE38927u, 0x8B260009u,
	0x6002D0C9u, 0x2F0664F2u, 0x0009B127u, 0x6002D0C6u, 0x301861F6u, 0x5217D1C7u,
	0x8B003026u, 0x51F11107u, 0x890C2118u, 0xB10C64F2u, 0x61220009u, 0x89022008u,
	0xA004213Bu, 0x63372212u, 0xA0012139u, 0x7E012212u, 0x7F08E000u, 0x000B4F26u,
	0xAFFA0009u, 0xAFF8E001u, 0x4F22E002u, 0xF318D1C2u, 0xB0106493u, 0xB1360009u,
	0x62036493u, 0x44116422u, 0xB0088B03u, 0xAFF90009u, 0xD1B07204u, 0xF13A7134u,
	0x000B4F26u, 0xE03F0009u, 0x890B3406u, 0x40086043u, 0x310CD1B4u, 0xD3BB6012u,
	0x89033030u, 0xF035F018u, 0xF30C8B00u, 0x0009000Bu, 0x60434F22u, 0xD1AD4008u,
	0x6212310Cu, 0x3230D3B3u, 0xF018890Bu, 0x7134D19Fu, 0xC7AAF118u, 0xF120F208u,
	0x8B02F015u, 0x000B4F26u, 0xB1000008u, 0x2F060009u, 0x642262F2u, 0x8B064411u,
	0x0009B00Du, 0x62F28B07u, 0xAFF57204u, 0x7F042F22u, 0x000B4F26u, 0x7F040018u,
	0x000B4F26u, 0x4F220008u, 0xC8036083u, 0x50818B2Fu, 0x2019D199u, 0x3010D199u,
	0x50828B29u, 0x3010D198u, 0x50838B25u, 0x2019D194u, 0x3010D196u, 0x50848B1Fu,
	0x3010D193u, 0x50858B1Bu, 0xD193600Du, 0x8B163010u, 0x40295081u, 0x4008600Cu,
	0x7008308Cu, 0x400B6002u, 0x64030009u, 0x40295083u, 0x4008600Cu, 0x7010308Cu,
	0x400B6002u, 0x88020009u, 0x000B4F26u, 0x4F260009u, 0x0018000Bu, 0xD1734F22u,
	0x110EE000u, 0x0009B069u, 0x21386122u, 0xD0768B18u, 0x41086143u, 0x301C4108u,
	0xF109F009u, 0xF308F209u, 0x890FF015u, 0xB012D17Fu, 0x89060009u, 0xB00ED17Eu,
	0x89020009u, 0xB00AD17Du, 0x4F260009u, 0x0009000Bu, 0x0018AFFBu, 0xE001D161u,
	0xAFF6110Eu, 0xD2680008u, 0xD25AF528u, 0x7208F628u, 0xF818F728u, 0xF852F871u,
	0x7104F870u, 0xF961F918u, 0xF960F952u, 0xFB0CFA8Du, 0xFBA5FB91u, 0xFB9C8904u,
	0xFBA5FB11u, 0xFB8D8900u, 0xF481F42Cu, 0x8904F4A5u, 0xF431F48Cu, 0x8900F4A5u,
	0xFBB2F48Du, 0xFB40F442u, 0x7108F552u, 0xF542F418u, 0xF5B5000Bu, 0xD35BD250u,
	0xE540D45Bu, 0x72042232u, 0x72042242u, 0x72042232u, 0x72042242u, 0x8BF54510u,
	0xD354D24Cu, 0x2232E540u, 0x45107204u, 0xD2478BFBu, 0x2232E300u, 0x000B1231u,
	0x62430009u, 0x2239E31Fu, 0x432DE301u, 0xE120D241u, 0x8B003413u, 0x000B7204u,
	0xD1360009u, 0x114B482Bu, 0x5339D334u, 0x89082338u, 0xD034333Cu, 0xD034330Cu,
	0x8B033306u, 0xA0016303u, 0xD32D0009u, 0x0009000Bu, 0x531AD12Cu, 0x89202338u,
	0x6026D22Eu, 0x34066426u, 0x60438B00u, 0x34066426u, 0x60438B00u, 0x34066422u,
	0x60438B00u, 0x6222D228u, 0xD228302Cu, 0x23292029u, 0x40113038u, 0x54198B09u,
	0x45096543u, 0x45094509u, 0x30463458u, 0x64038B00u, 0x000B1149u, 0xD0110009u,
	0x61436002u, 0x41004108u, 0x000B301Cu, 0x002A5001u, 0x3020D20Du, 0xD20D8905u,
	0x89023020u, 0x402BD00Cu, 0x62130009u, 0xF2287204u, 0xF241F118u, 0x7208F151u,
	0xF112F222u, 0xF210F028u, 0x000BF025u, 0x00090029u, 0x8C0C2224u, 0x8C2E2DF8u,
	0x8C058B3Eu, 0x8C05AD7Au, 0x8C172000u, 0x8C2E2E84u, 0x8C32EE98u, 0x8C32DBCCu,
	0x00040000u, 0x8C172800u, 0x8C2C380Cu, 0x00010000u, 0x00080000u, 0x8C32DC0Cu,
	0x8C32DBBCu, 0x1FFFFFFFu, 0x8C172900u, 0x8C172880u, 0x8C172E04u, 0x8C172D00u,
	0x8C2E2E88u, 0x43480000u, 0xFF00FFFFu, 0xD0006E43u, 0x0009400Bu, 0xD0006403u,
	0x00008802u, 0x7F000000u, 0xFF000000u, 0x8C000000u, 0x8D000000u, 0x8C2E2D10u,
	0x8C2E2CFCu, 0x8C2E2D24u
};

/* A circle's test, sent elsewhere: mov.l l_centre,r1 / mov.l l_to,r0 /
 * jmp @r0 / nop / l_centre / l_to. The game's three tests have the same
 * first four words. */
static const u32 jgr_gfx_test_own[4] = { 0xD207D006u, 0xF128F208u, 0xD006F241u, 0xF222F151u };
static const struct { u32 address, centre, to; } jgr_gfx_tests[] =
{
	{0x8C0C3498u, 0x8C2E2D10u, JGR_GFX_TEST},
	{0x8C0C34C0u, 0x8C2E2CFCu, JGR_GFX_TEST},
	{0x8C0C3470u, 0x8C2E2D24u, JGR_GFX_GUARD}
};
#define JGR_GFX_TESTS (sizeof(jgr_gfx_tests) / sizeof(jgr_gfx_tests[0]))

/* The levels' drawings of their blocks: from the call of the current
 * block (or the jsr of it) to the loop's end, where the function goes on
 * (E), the drawing of one block, and the game's halfwords there. Sent to
 * jgr_gfx_area: mov.l l_draw,r4 / mov.l l_area,r0 / jsr @r0 / nop /
 * bra E / nop / l_draw / l_area */
#define JGR_GFX_HALVES 12u
static const struct { u32 at, end, draw; u16 own[JGR_GFX_HALVES]; } jgr_gfx_loops[] =
{
	/* Shibuya-cho and its parts */
	{0x8C030EAAu, 0x8C030EDAu, 0x8C030F14u, {0xD019u, 0x400Bu, 0x0009u, 0x6D03u, 0x4D11u, 0x8B11u,
		0xD012u, 0x400Bu, 0x64D3u, 0xD011u, 0x4D08u, 0x4D00u}},
	/* Kogane-cho */
	{0x8C03923Cu, 0x8C03926Cu, 0x8C03928Cu, {0xD010u, 0x400Bu, 0x0009u, 0x6E03u, 0x4E11u, 0x8B11u,
		0xD00Eu, 0x400Bu, 0x64E3u, 0xD00Eu, 0x4E08u, 0x4E00u}},
	/* Benten-cho */
	{0x8C0482B6u, 0x8C0482E4u, 0x8C0482F8u, {0x400Bu, 0x0009u, 0x6E03u, 0x4E11u, 0x8B11u, 0xD00Bu,
		0x400Bu, 0x64E3u, 0xD00Bu, 0x4E08u, 0x4E00u, 0x6202u}},
	/* the two later cities */
	{0x8C0F4516u, 0x8C0F4544u, 0x8C0F4558u, {0x400Bu, 0x0009u, 0x6E03u, 0x4E11u, 0x8B11u, 0xD00Bu,
		0x400Bu, 0x64E3u, 0xD00Bu, 0x4E08u, 0x4E00u, 0x6202u}},
	{0x8C0F5452u, 0x8C0F5480u, 0x8C0F5494u, {0x400Bu, 0x0009u, 0x6E03u, 0x4E11u, 0x8B11u, 0xD00Bu,
		0x400Bu, 0x64E3u, 0xD00Bu, 0x4E08u, 0x4E00u, 0x6202u}}
};
#define JGR_GFX_LOOPS (sizeof(jgr_gfx_loops) / sizeof(jgr_gfx_loops[0]))

/* Distances the drawing leaves things out past, squared: 650 and 1200,
 * doubled */
static const struct { u32 address, own, far; } jgr_gfx_culls[] =
{
	{0x8C031370u, 0x48CE4C80u, 0x49CE4C80u},
	{0x8C03EA30u, 0x49AFC800u, 0x4AAFC800u}
};
#define JGR_GFX_CULLS (sizeof(jgr_gfx_culls) / sizeof(jgr_gfx_culls[0]))

/* The distances squared past which a plainer model is drawn: lists of
 * Shibuya-cho (600, 600, 300) and Kogane-cho (300, 400), and Benten-cho's
 * table of one for each of its 46 blocks (400, 500 or 707). (Three kinds
 * of object pick theirs by a distance too - 0x8C091FA6, 0x8C0F875E,
 * 0x8C0FC7F6: below.) */
#define JGR_GFX_BENTEN 0x8C17FAC8u
#define JGR_GFX_BLOCKS 46u
static const struct { u32 address, own; } jgr_gfx_lod[] =
{
	{0x8C0310E0u, 0x48AFC800u},
	{0x8C031230u, 0x48AFC800u},
	{0x8C03137Cu, 0x47AFC800u},
	{0x8C039624u, 0x47AFC800u},
	{0x8C039474u, 0x481C4000u}
};
#define JGR_GFX_LODS (sizeof(jgr_gfx_lod) / sizeof(jgr_gfx_lod[0]))
static const u32 jgr_gfx_benten[JGR_GFX_BLOCKS] =
{
	0x48742400u, 0x48742400u, 0x48742400u, 0x48742400u, 0x48742400u, 0x481C4000u,
	0x481C4000u, 0x481C4000u, 0x481C4000u, 0x481C4000u, 0x481C4000u, 0x481C4000u,
	0x48F42400u, 0x48F42400u, 0x48F42400u, 0x48742400u, 0x48742400u, 0x48742400u,
	0x48742400u, 0x48742400u, 0x48742400u, 0x48742400u, 0x48742400u, 0x48742400u,
	0x48742400u, 0x48742400u, 0x48742400u, 0x48742400u, 0x48742400u, 0x48742400u,
	0x48742400u, 0x48742400u, 0x48742400u, 0x48742400u, 0x48742400u, 0x48742400u,
	0x48742400u, 0x48742400u, 0x48742400u, 0x48742400u, 0x48742400u, 0x48742400u,
	0x48F42400u, 0x48742400u, 0x48742400u, 0x48742400u
};
/* and not squared (the code squares them): the two later cities' tables
 * of their lists' (250, 250, 250, 400; 400, 250) */
static const struct { u32 address, own; } jgr_gfx_lod_flat[] =
{
	{0x8C2045F8u, 0x437A0000u},
	{0x8C2045FCu, 0x437A0000u},
	{0x8C204600u, 0x437A0000u},
	{0x8C204608u, 0x43C80000u},
	{0x8C20BB48u, 0x43C80000u},
	{0x8C20BB50u, 0x437A0000u}
};
#define JGR_GFX_FLATS (sizeof(jgr_gfx_lod_flat) / sizeof(jgr_gfx_lod_flat[0]))
/* (no distance is past these: the detailed model everywhere; 1e18 is
 * the one whose square is still a number) */
#define JGR_GFX_FAR      0x7F000000u
#define JGR_GFX_FAR_FLAT 0x5DDE0B6Bu

/* Kogane-cho's objects of three kinds pick a model and its texture list by
 * distance in their own update (the logic's pass) and keep them in the
 * object (+0x90, +0x9C; +0x9C, +0xA8; +0x98, +0xA4): the game's, which the
 * option leaves. Their drawing (0x8C04D484, 0x8C0578C4, 0x8C04CE68, 0x8C05A730) reads the pick back; the
 * detailed pair the object holds (+4 and +16 from the first of the pick,
 * where +8 is there too) is given to the two calls the drawing makes (the
 * texture list's, 0x8C27EED4, and the model's, 0x8C0C9E64) instead: their
 * literals lead to tail jumps (r14 is the object; it is not written). */
#define JGR_GFX_KOG       0x8C173440u
#define JGR_GFX_KOG_WORDS 37u
static const u32 jgr_gfx_kog[JGR_GFX_KOG_WORDS] =
{
	0xA015D112u, 0xD11131ECu, 0x31ECA005u, 0xA00FD110u, 0xD10F31ECu, 0x501231ECu,
	0x89062008u, 0x20085011u, 0x50148903u, 0x89002008u, 0xD00A5411u, 0x0009402Bu,
	0x20085012u, 0x50118906u, 0x89032008u, 0x20085014u, 0x54148900u, 0x402BD004u,
	0x00090009u, 0x00000090u, 0x0000009Cu, 0x8C0C9E64u, 0x8C27EED4u,
	0xAFE7D102u, 0xD10131ECu, 0x31ECAFD7u, 0x00000098u,
	0x31ECD107u, 0x20085012u, 0x50118906u, 0x89032008u, 0x20085014u, 0x54118900u,
	0x402BD002u, 0x00090009u, 0x00000090u, 0x8C0B8B1Cu
};
/* (the texture list's, then the model's, of each kind) */
static const struct { u32 address, own, to; } jgr_gfx_kog_sites[] =
{
	{0x8C04D514u, 0x8C27EED4u, JGR_GFX_KOG},
	{0x8C04D520u, 0x8C0C9E64u, JGR_GFX_KOG + 6u},
	{0x8C057930u, 0x8C27EED4u, JGR_GFX_KOG + 12u},
	{0x8C05793Cu, 0x8C0C9E64u, JGR_GFX_KOG + 18u},
	{0x8C04CED0u, 0x8C27EED4u, JGR_GFX_KOG + 0x5Cu},
	{0x8C04CEDCu, 0x8C0C9E64u, JGR_GFX_KOG + 0x62u},
	{0x8C05A7BCu, 0x8C27EED4u, JGR_GFX_KOG},
	{0x8C05A7C8u, 0x8C0C9E64u, JGR_GFX_KOG + 6u},
	{0x8C05A7D4u, 0x8C0B8B1Cu, JGR_GFX_KOG + 0x6Cu}
};
#define JGR_GFX_KOGS (sizeof(jgr_gfx_kog_sites) / sizeof(jgr_gfx_kog_sites[0]))

/* The objects which draw one of two models by how far they are (the
 * near one within 300, 500 or 250: the far has fewer polygons and the
 * smaller textures; and for some none at all, so the object pops into
 * view): one of the three drawings keeps the pick in the object (+0xA8,
 * 0x8C091FC4: the game's state), the others in registers. The detailed
 * models: the pick kept in a register is taken for the near one always
 * (the test's branch, 0x8C0F876A and 0x8C0FC802, goes on always), and the
 * one the first drawing keeps is left as it is, but its two reads
 * (0x8C091FD4, 0x8C091FF4) are given the near one (+0xAC, in the
 * literals of the same drawing) instead. Nothing the game keeps is
 * written. */
static const struct { u32 address, own, to; } jgr_gfx_car_sites[] =
{
	{0x8C0F876Au, 0x8903u, 0xA003u},
	{0x8C0FC802u, 0x8903u, 0xA003u},
	{0x8C091FD4u, 0xD019u, 0xD017u},
	{0x8C091FF4u, 0x6033u, 0xD00Fu}
};
#define JGR_GFX_CARS (sizeof(jgr_gfx_car_sites) / sizeof(jgr_gfx_car_sites[0]))

/* The walkers (pedestrians, police; 0x8C08A2C0 and 0x8C08A62C draw them)
 * exist from the level's start and their logic runs at every step whatever
 * their distance: only their drawing cuts them, past a depth of 300
 * (0x8C2C5B70, read by 0x8C08B608 for the model library's cone test
 * 0x8C0C9D50), and takes the plainer drawing (a blob, a fade) within 20
 * and past 170 (0x8C2C5B64, 0x8C2C5B6C; the fade's scales 0x8C2C5B68,
 * 0x8C2C5B74): the game's own figures, from a table at 0x8C1B9638. The
 * drawing keeps what it saw in the walker (+0x98, bit 0: "out of view",
 * which the walker's logic reads), so the test is run twice, by
 * ge_walk at 0x8C173500 (Widescreen's lodw, with the figures): for the
 * game's own figures (the bit) and for twice as far, the second returned.
 * The figures are copied for each into 0x8C173700 (far, near, middle) and
 * the fade's, twice as far, after them (+16, +20, +24), which the test and
 * the drawing read by their literals instead; +12 is the factor (2). The
 * game's variables are only read. The test's own copies are put back, as
 * the test has no other caller. With the circles' farther, the walkers
 * too; the shape's own wider cone (Widescreen) is lodw's as before. */
#define JGR_GFX_WALK       0x8C173500u
#define JGR_GFX_WALK_WORDS 41u
#define JGR_GFX_WALK_DATA  0x8C173700u
static const u32 jgr_gfx_walk[JGR_GFX_WALK_WORDS] =
{
	0x2F464F22u, 0xE001D11Fu, 0xB0172102u, 0xD01EE300u, 0x64F2400Bu, 0xD11B2F06u,
	0x2102E000u, 0xE301B00Eu, 0x400BD019u, 0x2F0654F1u, 0xE300B008u, 0x63F660F6u,
	0x4F267F04u, 0x03292338u, 0xE1FE000Bu, 0xD114D213u, 0xD114F018u, 0xD114F118u,
	0x2338F218u, 0x61238914u, 0xF318710Cu, 0xF132F032u, 0xD110F232u, 0xF433F418u,
	0x71106123u, 0xD10EF14Au, 0xF433F418u, 0x71186123u, 0x6123F14Au, 0xF12A7114u,
	0x7204F20Au, 0x7204F21Au, 0xF22A000Bu, 0x8C173410u, 0x8C08B608u, 0x8C173700u,
	0x8C2C5B70u, 0x8C2C5B64u, 0x8C2C5B6Cu, 0x8C2C5B68u, 0x8C2C5B74u
};
/* (the calls, and the bit's two words of each drawing: the game's own,
 * Widescreen's lodw and its bit, and the farther walkers') */
static const struct { u32 address, own, wide, far; } jgr_gfx_walk_sites[] =
{
	{0x8C08A43Cu, 0x8C08B608u, 0x8C1732A8u, JGR_GFX_WALK},
	{0x8C08A74Cu, 0x8C08B608u, 0x8C1732A8u, JGR_GFX_WALK},
	{0x8C08A2E8u, 0x420102DEu, 0x221902DEu, 0x221902DEu},
	{0x8C08A2ECu, 0x0D264200u, 0x0D26223Bu, 0x0D26223Bu},
	{0x8C08A654u, 0x420102DEu, 0x221902DEu, 0x221902DEu},
	{0x8C08A658u, 0x0D264200u, 0x0D26223Bu, 0x0D26223Bu}
};
#define JGR_GFX_WALKS (sizeof(jgr_gfx_walk_sites) / sizeof(jgr_gfx_walk_sites[0]))
/* (the literals of the test and the drawing, to the figures) */
static const struct { u32 address, own, to; } jgr_gfx_walk_lits[] =
{
	{0x8C08B668u, 0x8C2C5B70u, JGR_GFX_WALK_DATA},
	{0x8C08B678u, 0x8C2C5B64u, JGR_GFX_WALK_DATA + 4u},
	{0x8C08B67Cu, 0x8C2C5B6Cu, JGR_GFX_WALK_DATA + 8u},
	{0x8C08A4A4u, 0x8C2C5B68u, JGR_GFX_WALK_DATA + 16u},
	{0x8C08A4ACu, 0x8C2C5B6Cu, JGR_GFX_WALK_DATA + 20u},
	{0x8C08A4B0u, 0x8C2C5B74u, JGR_GFX_WALK_DATA + 24u},
	{0x8C08A788u, 0x8C2C5B68u, JGR_GFX_WALK_DATA + 16u},
	{0x8C08A794u, 0x8C2C5B6Cu, JGR_GFX_WALK_DATA + 20u},
	{0x8C08A798u, 0x8C2C5B74u, JGR_GFX_WALK_DATA + 24u}
};
#define JGR_GFX_WALKL (sizeof(jgr_gfx_walk_lits) / sizeof(jgr_gfx_walk_lits[0]))

/* The game's own test of a model with a fade (0x8C06DCF0, its fade from one
 * distance to a limit; 0x8C06DD7C, with a nearer distance too): 0 out of
 * view, 1 near, 2 middle, 3 fading, asked by 18 drawings, seven of which
 * the states reach (docs/patch-jgr.md, "The fade tests"): the police's
 * cars and buses, the riot police, the rivals, Onishima, the tank and its
 * gunner. Each keeps "out of view" in the object, which its logic reads.
 * The seven's literal of the test is a way in (four bytes each, r0 the
 * entry) to jgr_gfx_fade, at 0x8C1735A4, twice as far and for each of
 * Widescreen's shapes:
 *  - in view by the game's own limit and its 4:3 sides: the game's class.
 *    Nearer than its fade, its own test as it is; past that its test with
 *    the fade from twice its distance to twice its limit (with a shape
 *    alone, its own), and until there from the object's own depth: solid;
 *  - out by the game's own, and by the farther limit and the picture's
 *    sides: 0;
 *  - out by its own alone: the drawing is called again from its start,
 *    where the test gives the class as above (its sphere a copy no side
 *    cuts), and the model it keeps (Onishima's) and the time of the
 *    animations (0x8C2F6834) are put back; then 0 is returned, and the
 *    game's drawing does what it does for an object out of view (it sets
 *    again the one flag the drawing in view cleared). Not for an object
 *    with the flag 0x100 (done with: the drawing in view would end it).
 * What the drawing run again calls that moves the game on is sent here: a
 * marker over a head (0x8C06E074), which steps its animation each time it
 * is drawn, steps a copy, and a car's two lights (0x8C0D97C0), which
 * another object draws, are not lit.
 * Then an entry for each, at 0x8C173720: the drawing; a byte each for the
 * object's register on the stack, its parent (0: its own flags), the
 * flags, and the limit on the stack; the test; the model it keeps by
 * class. The variables, at 0x8C1737A0: the drawing called again, the depth
 * of the cone test, in the second drawing (the code's own), how many
 * times as far (the table's), the sphere, the marker's copy. */
#define JGR_GFX_FADE       0x8C1735A4u
#define JGR_GFX_FADE_WORDS 86u
#define JGR_GFX_FADE_DATA  0x8C173720u
#define JGR_GFX_FADE_ENTRY 28u
#define JGR_GFX_FADE_TIMES 0x8C1737ACu
static const u32 jgr_gfx_fade[JGR_GFX_FADE_WORDS] =
{
	0xE000A00Bu, 0xE010A009u, 0xE020A007u, 0xE030A005u, 0xE040A003u, 0xE050A001u,
	0x2FE6E060u, 0x2FC62FD6u, 0x2F464F22u, 0xFF5BFF6Bu, 0xDD44FF4Bu, 0x7E806ED3u,
	0x60D23E0Cu, 0x2008E100u, 0x2D128F34u, 0x2CC2DC43u, 0xF39DB05Du, 0x2008E100u,
	0x2C128F38u, 0xB056E00Cu, 0x2008F3D6u, 0x84E4894Du, 0x62C30CFEu, 0x200884E5u,
	0x022E8900u, 0x600C84E6u, 0x6022320Cu, 0xC8014019u, 0xE0008F3Fu, 0x30CC50E3u,
	0x2F166102u, 0xD0342F06u, 0x2F166102u, 0x2D02E001u, 0x60E21D02u, 0x64C3400Bu,
	0x1D02E000u, 0x61F6D02Eu, 0x60F62012u, 0x201261F6u, 0xE000A027u, 0x61D352F3u,
	0x1F137110u, 0x21026022u, 0x11015021u, 0x11025022u, 0x1103D026u, 0x70FC84E7u,
	0x310C61F3u, 0xE004F118u, 0xF105F0D6u, 0xE00C890Au, 0xF132F3D6u, 0x8B00F105u,
	0xF11AF10Cu, 0xF1187104u, 0xF11AF132u, 0xF41961F3u, 0xF619F519u, 0x400B50E2u,
	0x7F106412u, 0x6CF64F26u, 0x000B6DF6u, 0x54F36EF6u, 0xF5F684E7u, 0xE00CF532u,
	0xD00DF446u, 0x402B65D3u, 0xD10A7504u, 0x20085012u, 0x60528903u, 0x21027120u,
	0xD0086513u, 0x0009402Bu, 0x5012D104u, 0x8B022008u, 0x402BD005u, 0x000B0009u,
	0x00090009u, 0x8C1737A0u, 0x8C0C9D50u, 0x8C06E074u, 0x8C0D97C0u, 0x8C173410u,
	0x8C2F6834u, 0x49742400u
};
static const u32 jgr_gfx_fade_entry[JGR_GFX_FADE_ENTRY] =
{
	0x8C0933ACu, 0x08840018u, 0x8C06DD7Cu, 0x00000000u,
	0x8C0778B4u, 0x08A80014u, 0x8C06DD7Cu, 0x00000000u,
	0x8C0DFA7Cu, 0x08D06C1Cu, 0x8C06DD7Cu, 0x00000000u,
	0x8C085E5Cu, 0x08D06C18u, 0x8C06DD7Cu, 0x000000F8u,
	0x8C0A1CA0u, 0x04A80014u, 0x8C06DCF0u, 0x00000000u,
	0x8C0A20FCu, 0x04A8001Cu, 0x8C06DCF0u, 0x00000000u,
	0x8C0A01F4u, 0x04700014u, 0x8C06DCF0u, 0x00000000u
};
static const struct { u32 address, own, to; } jgr_gfx_fade_sites[] =
{
	{0x8C0935C0u, 0x8C06DD7Cu, 0x8C1735A4u}, /* police cars, the police's buses */
	{0x8C0779ECu, 0x8C06DD7Cu, 0x8C1735A8u}, /* the riot police */
	{0x8C0DFC40u, 0x8C06DD7Cu, 0x8C1735ACu}, /* a rival */
	{0x8C085FE4u, 0x8C06DD7Cu, 0x8C1735B0u}, /* Captain Onishima */
	{0x8C0A1E78u, 0x8C06DCF0u, 0x8C1735B4u}, /* the tank */
	{0x8C0A2288u, 0x8C06DCF0u, 0x8C1735B8u}, /* the tank, far off */
	{0x8C0A02B0u, 0x8C06DCF0u, 0x8C1735BCu}, /* the tank's gunner */
	{0x8C093610u, 0x8C0D97C0u, 0x8C1736CCu}, /* the cars' lights */
	{0x8C086010u, 0x8C06E074u, 0x8C1736B6u}, /* Onishima's marker */
	{0x8C0DFC74u, 0x8C06E074u, 0x8C1736B6u}, /* a rival's */
	{0x8C0A1EACu, 0x8C06E074u, 0x8C1736B6u}  /* the tank's */
};
#define JGR_GFX_FADES (sizeof(jgr_gfx_fade_sites) / sizeof(jgr_gfx_fade_sites[0]))

/* Benten-cho's signs on the pavement (methods 0x8C0586D0 and 0x8C05A9E0):
 * their update, in the logic's pass, tests the circle and the 4:3 sides and
 * only for a sign in view finds where it stands (+0x2C), sets its drawing
 * (+0x14) and lets it be run into. The tests stay the game's. jgr_gfx_sign,
 * at 0x8C171800, notes each sign whose circle is tested in a step (the
 * list at 0x8C171A00: the step, how many, in the second update, then from
 * +16 up to 64), and after the drawing's list (0x8C0B305C) draws those the
 * game left out which the drawing's circle and the picture's sides have in
 * view: the update is run again, from a unit matrix as in the logic's
 * pass, its tests passed and nothing to run into, the sign is drawn as the
 * list draws one, and its words are put back. */
#define JGR_GFX_SIGN       0x8C171800u
#define JGR_GFX_SIGN_WORDS 105u
static const u32 jgr_gfx_sign[JGR_GFX_SIGN_WORDS] =
{
	0x5012D154u, 0x8B152008u, 0x6002D053u, 0x32006212u, 0x21028D02u, 0x1101E000u,
	0xE2405011u, 0x89063022u, 0x72016203u, 0x40081121u, 0x301C7010u, 0xD04B20E2u,
	0x0009402Bu, 0xE001000Bu, 0x5012D146u, 0x8BF92008u, 0x402BD047u, 0xD1430009u,
	0x20085012u, 0xD0458B02u, 0x0009402Bu, 0x405AD044u, 0xF00D000Bu, 0x2F962F86u,
	0x2FB62FA6u, 0x4F222FC6u, 0x400BD040u, 0xD8390009u, 0x6002D039u, 0x30186182u,
	0x3016E101u, 0x59818962u, 0x7A106A83u, 0x895D2998u, 0x6CA679FFu, 0x200850C5u,
	0xDB3B8BF8u, 0x61B250C3u, 0x89033100u, 0x61B27B10u, 0x8BEF3100u, 0x880150C1u,
	0x880289ECu, 0x60C289EAu, 0x8BE7C840u, 0x200850CAu, 0x52B28BE4u, 0xF42832CCu,
	0xF526E008u, 0x400BD025u, 0x20080009u, 0x54B289DAu, 0x400BD023u, 0x200834CCu,
	0x61C289D4u, 0x60C32F16u, 0xE210706Cu, 0x610270FCu, 0x8FFB4210u, 0xE0012F16u,
	0xD01F1802u, 0x0009400Bu, 0x400BD01Eu, 0x50B1E400u, 0x64C3400Bu, 0x400BD01Du,
	0xE0000009u, 0xD0181802u, 0x0009400Bu, 0x752C65C3u, 0x400BD017u, 0x50B3E400u,
	0x64C3400Bu, 0x400BD015u, 0x60C30009u, 0xE210702Cu, 0x201261F6u, 0x8FFB4210u,
	0x61F67004u, 0xE1002C12u, 0x1C15AFA0u, 0x6CF64F26u, 0x6AF66BF6u, 0x000B69F6u,
	0x000968F6u, 0x8C171A00u, 0x8C2C380Cu, 0x8C0C3470u, 0x8C0C32CCu, 0x8C0C284Cu,
	0x7F000000u, 0x8C0B305Cu, 0x8C278D38u, 0x8C2808E0u, 0x8C27886Cu, 0x8C278BE0u,
	0x8C171984u, 0x8C0586D0u, 0x8C058B20u, 0x000000A4u, 0x8C058AA8u, 0x8C05A9E0u,
	0x8C05AD60u, 0x00000074u, 0x8C05ACECu
};
static const struct { u32 address, own, to; } jgr_gfx_sign_sites[] =
{
	{0x8C058C04u, 0x8C0C3470u, 0x8C171800u}, /* the circle */
	{0x8C05AE38u, 0x8C0C3470u, 0x8C171800u}, /* the circle */
	{0x8C058C08u, 0x8C0C32CCu, 0x8C171838u}, /* the sides */
	{0x8C05AE3Cu, 0x8C0C32CCu, 0x8C171838u}, /* the sides */
	{0x8C058C30u, 0x8C0C284Cu, 0x8C171846u}, /* the distance it is run into within */
	{0x8C05AE6Cu, 0x8C0C284Cu, 0x8C171846u}, /* the distance it is run into within */
	{0x8C0B3040u, 0x8C0B305Cu, 0x8C17185Cu}  /* the drawing's list */
};
#define JGR_GFX_SIGNS (sizeof(jgr_gfx_sign_sites) / sizeof(jgr_gfx_sign_sites[0]))

/* The option's values: off, twice as far, twice as far and the detailed
 * models, the detailed models */
#define JGR_GFX_VALUES 4u
#define JGR_GFX_COUNT  (JGR_GFX_OLD_WORDS + JGR_GFX_AREA_WORDS + JGR_GFX_TESTS * 4 \
	+ JGR_GFX_LOOPS * JGR_GFX_HALVES + JGR_GFX_CULLS + JGR_GFX_LODS + JGR_GFX_BLOCKS + JGR_GFX_FLATS \
	+ JGR_GFX_KOG_WORDS + JGR_GFX_KOGS + JGR_GFX_CARS \
	+ JGR_GFX_WALK_WORDS + 1 + JGR_GFX_WALKS + JGR_GFX_WALKL \
	+ JGR_GFX_FADE_WORDS + JGR_GFX_FADE_ENTRY + 1 + JGR_GFX_FADES \
	+ JGR_GFX_SIGN_WORDS + JGR_GFX_SIGNS)
/* (one for each shape of Widescreen too: its circles are wider) */
#define JGR_WIDE_VALUES 4u
static pdc_patch_write_t jgr_gfx_tables[JGR_GFX_VALUES][JGR_WIDE_VALUES][JGR_GFX_COUNT + 3];
/* the Widescreen shape in force: the one wide() was last asked for */
static unsigned jgr_wide_shape;
static int jgr_gfx_made;

static size_t jgr_gfx_put(pdc_patch_write_t *t, size_t n, u32 address, u32 value, u8 bits)
{
	t[n].address = address;
	t[n].value   = value;
	t[n].bits    = bits;
	return n + 1;
}

/* 1 / (the circles' scale): 2 twice as far, times the shape's width in
 * 4:3's (4/3, 7/4, 8/3) */
static const u32 jgr_gfx_invs[2][JGR_WIDE_VALUES] =
{
	{0x3F800000u, 0x3F400000u, 0x3F124925u, 0x3EC00000u},   /* 1, 3/4, 4/7, 3/8 */
	{0x3F000000u, 0x3EC00000u, 0x3E924925u, 0x3E400000u}    /* 1/2, 3/8, 2/7, 3/16 */
};
/* and its reciprocal (the distance a circle stands for, by which the
 * blocks near the camera are found): 2 twice as far, times the shape's
 * width in 4:3's */
static const u32 jgr_gfx_invq[2][JGR_WIDE_VALUES] =
{
	{0x3F800000u, 0x3FAAAAABu, 0x3FE00000u, 0x402AAAABu},   /* 1, 4/3, 7/4, 8/3 */
	{0x40000000u, 0x402AAAABu, 0x40600000u, 0x40AAAAABu}    /* 2, 8/3, 7/2, 16/3 */
};

static void jgr_gfx_table(pdc_patch_write_t *t, int far, int detail, unsigned shape)
{
	size_t i, k, n = 0;
	/* (the circles' tests and the code: twice as far, or a wider shape) */
	const int wider = far || shape;

	for (i = 0; i < JGR_GFX_OLD_WORDS; i++)
		n = jgr_gfx_put(t, n, JGR_GFX_OLD + (u32)i * 4, 0, 32);
	for (i = 0; i < JGR_GFX_AREA_WORDS; i++)
		n = jgr_gfx_put(t, n, JGR_GFX_AREA + (u32)i * 4, wider ? jgr_gfx_area[i] : 0, 32);
	n = jgr_gfx_put(t, n, JGR_GFX_INVS, wider ? jgr_gfx_invs[far][shape] : 0, 32);
	n = jgr_gfx_put(t, n, JGR_GFX_INVS + 4, wider ? jgr_gfx_invq[far][shape] : 0, 32);
	/* (and ahead the circle, 1/2 twice as far: only across is the shape) */
	n = jgr_gfx_put(t, n, JGR_GFX_INVS + 8, wider ? (far ? 0x3F000000u : 0x3F800000u) : 0, 32);
	for (i = 0; i < JGR_GFX_TESTS; i++)
		for (k = 0; k < 4; k++)
		{
			const u32 stub = k == 0 ? 0xD002D101u : k == 1 ? 0x0009402Bu
				: k == 2 ? jgr_gfx_tests[i].centre : jgr_gfx_tests[i].to;

			n = jgr_gfx_put(t, n, jgr_gfx_tests[i].address + (u32)k * 4,
				wider ? stub : jgr_gfx_test_own[k], 32);
		}
	for (i = 0; i < JGR_GFX_LOOPS; i++)
	{
		const u32 at = jgr_gfx_loops[i].at;
		/* (the two literals, from the first word boundary after the six
		 * instructions) */
		const u32 lit = (at + 12 + 3) & ~3u;
		u16 stub[JGR_GFX_HALVES];

		for (k = 0; k < JGR_GFX_HALVES; k++)
			stub[k] = jgr_gfx_loops[i].own[k];
		stub[0] = (u16)(0xD400u | ((lit - ((at + 4) & ~3u)) / 4));
		stub[1] = (u16)(0xD000u | ((lit + 4 - ((at + 6) & ~3u)) / 4));
		stub[2] = 0x400Bu;
		stub[3] = 0x0009u;
		stub[4] = (u16)(0xA000u | (((jgr_gfx_loops[i].end - (at + 12)) / 2) & 0xFFFu));
		stub[5] = 0x0009u;
		for (k = 6; at + k * 2 < lit; k++)
			stub[k] = 0x0009u;
		k = (lit - at) / 2;
		stub[k]     = (u16)(jgr_gfx_loops[i].draw & 0xFFFFu);
		stub[k + 1] = (u16)(jgr_gfx_loops[i].draw >> 16);
		stub[k + 2] = (u16)(JGR_GFX_LOOP_TO & 0xFFFFu);
		stub[k + 3] = (u16)(JGR_GFX_LOOP_TO >> 16);
		for (k = 0; k < JGR_GFX_HALVES; k++)
			n = jgr_gfx_put(t, n, at + (u32)k * 2, far ? stub[k] : jgr_gfx_loops[i].own[k], 16);
	}
	for (i = 0; i < JGR_GFX_CULLS; i++)
		n = jgr_gfx_put(t, n, jgr_gfx_culls[i].address,
			far ? jgr_gfx_culls[i].far : jgr_gfx_culls[i].own, 32);
	for (i = 0; i < JGR_GFX_LODS; i++)
		n = jgr_gfx_put(t, n, jgr_gfx_lod[i].address, detail ? JGR_GFX_FAR : jgr_gfx_lod[i].own, 32);
	for (i = 0; i < JGR_GFX_BLOCKS; i++)
		n = jgr_gfx_put(t, n, JGR_GFX_BENTEN + (u32)i * 4, detail ? JGR_GFX_FAR : jgr_gfx_benten[i], 32);
	for (i = 0; i < JGR_GFX_FLATS; i++)
		n = jgr_gfx_put(t, n, jgr_gfx_lod_flat[i].address,
			detail ? JGR_GFX_FAR_FLAT : jgr_gfx_lod_flat[i].own, 32);
	for (i = 0; i < JGR_GFX_KOG_WORDS; i++)
		n = jgr_gfx_put(t, n, JGR_GFX_KOG + (u32)i * 4, detail ? jgr_gfx_kog[i] : 0, 32);
	for (i = 0; i < JGR_GFX_KOGS; i++)
		n = jgr_gfx_put(t, n, jgr_gfx_kog_sites[i].address,
			detail ? jgr_gfx_kog_sites[i].to : jgr_gfx_kog_sites[i].own, 32);
	for (i = 0; i < JGR_GFX_CARS; i++)
		n = jgr_gfx_put(t, n, jgr_gfx_car_sites[i].address,
			detail ? jgr_gfx_car_sites[i].to : jgr_gfx_car_sites[i].own, 16);
	/* the walkers: twice as far with the circles' */
	for (i = 0; i < JGR_GFX_WALK_WORDS; i++)
		n = jgr_gfx_put(t, n, JGR_GFX_WALK + (u32)i * 4, far ? jgr_gfx_walk[i] : 0, 32);
	n = jgr_gfx_put(t, n, JGR_GFX_WALK_DATA + 12, far ? 0x40000000u : 0, 32);
	for (i = 0; i < JGR_GFX_WALKS; i++)
		n = jgr_gfx_put(t, n, jgr_gfx_walk_sites[i].address, far ? jgr_gfx_walk_sites[i].far
			: shape ? jgr_gfx_walk_sites[i].wide : jgr_gfx_walk_sites[i].own, 32);
	for (i = 0; i < JGR_GFX_WALKL; i++)
		n = jgr_gfx_put(t, n, jgr_gfx_walk_lits[i].address,
			far ? jgr_gfx_walk_lits[i].to : jgr_gfx_walk_lits[i].own, 32);
	/* the drawings with a fade: twice as far, and each shape's sides */
	for (i = 0; i < JGR_GFX_FADE_WORDS; i++)
		n = jgr_gfx_put(t, n, JGR_GFX_FADE + (u32)i * 4, wider ? jgr_gfx_fade[i] : 0, 32);
	for (i = 0; i < JGR_GFX_FADE_ENTRY; i++)
		n = jgr_gfx_put(t, n, JGR_GFX_FADE_DATA + (u32)i * 4, wider ? jgr_gfx_fade_entry[i] : 0, 32);
	n = jgr_gfx_put(t, n, JGR_GFX_FADE_TIMES, wider ? (far ? 0x40000000u : 0x3F800000u) : 0, 32);
	for (i = 0; i < JGR_GFX_FADES; i++)
		n = jgr_gfx_put(t, n, jgr_gfx_fade_sites[i].address,
			wider ? jgr_gfx_fade_sites[i].to : jgr_gfx_fade_sites[i].own, 32);
	/* and Benten-cho's signs */
	for (i = 0; i < JGR_GFX_SIGN_WORDS; i++)
		n = jgr_gfx_put(t, n, JGR_GFX_SIGN + (u32)i * 4, wider ? jgr_gfx_sign[i] : 0, 32);
	for (i = 0; i < JGR_GFX_SIGNS; i++)
		n = jgr_gfx_put(t, n, jgr_gfx_sign_sites[i].address,
			wider ? jgr_gfx_sign_sites[i].to : jgr_gfx_sign_sites[i].own, 32);
}

static const pdc_patch_write_t *gfx(unsigned value, size_t *count)
{
	if (!jgr_gfx_made)
	{
		unsigned w;

		for (w = 0; w < JGR_WIDE_VALUES; w++)
		{
			jgr_gfx_table(jgr_gfx_tables[0][w], 0, 0, w);
			jgr_gfx_table(jgr_gfx_tables[1][w], 1, 0, w);
			jgr_gfx_table(jgr_gfx_tables[2][w], 1, 1, w);
			jgr_gfx_table(jgr_gfx_tables[3][w], 0, 1, w);
		}
		jgr_gfx_made = 1;
	}
	if (value >= JGR_GFX_VALUES)
	{
		*count = 0;
		return NULL;
	}
	*count = JGR_GFX_COUNT + 3;
	return jgr_gfx_tables[value][jgr_wide_shape];
}

/* ---- Widescreen: the game drawn wider (16:9, 21:9, 32:9) ----
 *
 * The core draws the game's own projection wider (the widescreen hack at
 * the shape, its 2D 4:3 in the middle); what the game leaves out at the
 * sides of its 4:3 view is let in, in the drawing alone
 * (docs/patch-jgr.md, "Widescreen"):
 *
 *  - the three tests of the view's sides on the ground (0x8C0C32CC,
 *    0x8C0C3344, 0x8C0C33BC: two edges from a point behind the camera,
 *    37.5 degrees either side), whose edges are taken k times wider in
 *    tangent (k the shape's width in 4:3's): with a and b the game's two
 *    sides of the edges, (a + b) +- (a - b) / k.
 *  - the model library's cone a node is drawn in (0x8C0C9D50, 0x8C0C9DD0):
 *    the node's x in view taken 1/k as far across.
 *  - the circles on the ground ahead (Graphics Enhancements' code, its
 *    table at each shape): k times as far, 2k twice as far.
 *  - the graphics library's polygon of plain colours, where it spans the
 *    screen: to the picture's sides (fill below).
 *
 * A test is widened only for the calls in jgr_wide_callers (where each
 * returns to: a bit each in the map at 0x8C110000), and not while the
 * logic runs: some of the game's drawing keeps what it saw (a walker's
 * "out of view" bit, a model picked, the sprites of a label), and its
 * logic tests what is in view for itself; every other call gets the
 * game's own test (but for the walkers and the objects that keep their
 * model, whose drawing is widened and what it keeps put as the game's). The calls are those the states reach whose widening
 * leaves the game's state, word for word, the option off's.
 *
 * The code, at 0x8C173000 in memory the game never uses (as Graphics
 * Enhancements'):
 *  side:  in the logic's pass, or for a call not in the map: fldi1 fr7;
 *         else, and for a call from past the map (the option's own code:
 *         jgr_gfx_sign's), fr7 = 1/k; then the game's test (r1: its edges and point)
 *         to its two sides a (fr2) and b (fr5), s = a + b, d = (a - b) *
 *         fr7: in view when s + d < 0 and s - d < 0
 *  node50, nodeD0: the game's tests with the x in view times pk's fr1
 *  fill:  the polygon library's copy (three words at 0x8C272844, r3):
 *         where every x is 0 or 640, they are written as the shape's
 *         left and right
 *  pk:    1 while lodw wants the game's own, in the logic's pass, or for
 *         a call not in the map; 1/k else, and for a call from past the
 *         map (the option's own code: jgr_gfx_fade's)
 *  lodw:  the walkers' test (0x8C08B608, called from their drawing) run
 *         for the game's own and then widened; the second is returned,
 *         with r3 1 where the first was out of view and r1 ~1, which the
 *         drawing's and r1,r2 / or r3,r2 put in the walker's bit
 *  mdl1, mdl2: two kinds of object's drawing (0x8C09146C, 0x8C091F64,
 *         Shibuya-cho's buses among them: circle A and the side test
 *         0x8C0C3344, then the model picked by distance kept at +0xA8),
 *         run whole from their first instructions (tr1, tr2), and +0xA8
 *         put back as it was where the game's own tests find the object
 *         out of view
 *  logon, logoff: the logic's and the drawing's first call (a timer's
 *         read, 0x8C28A9B6) made to set and clear the pass flag
 * and, at 0x8C173400, 1/k, the fills' left and right (the table writes
 * them); at 0x8C173410 lodw's flag and at 0x8C173414 the pass flag
 * (the code's own). */
#define JGR_WIDE_CODE   0x8C173000u
#define JGR_WIDE_WORDS  239u
#define JGR_WIDE_DATA   0x8C173400u
static const u32 jgr_wide_code[JGR_WIDE_WORDS] =
{
	0x6002D06Au, 0x8B192008u, 0xD269002Au, 0xD2693028u, 0x890D3022u, 0x65034001u,
	0x45014509u, 0x325CD266u, 0xE5076220u, 0x600B2059u, 0x6023420Du, 0xC901A001u,
	0x2008E001u, 0xD05C8902u, 0xF708A001u, 0xD255F79Du, 0xF008C752u, 0xF1287204u,
	0x8B01F015u, 0xE001000Bu, 0xF008C74Fu, 0x8B01F105u, 0xE001000Bu, 0x75186513u,
	0x720C6213u, 0x60236313u, 0x7008F648u, 0x7408F058u, 0x7508F338u, 0x7308F601u,
	0xF548F208u, 0xF458F262u, 0xF541F038u, 0xF602F128u, 0xF532F152u, 0xF561F211u,
	0xF050F02Cu, 0xF151F12Cu, 0xF20CF172u, 0xF011F210u, 0xF125F18Du, 0xF1058B03u,
	0x000B8B01u, 0x000BE001u, 0xFFFBE000u, 0xFFDBFFEBu, 0x2FE6FE5Cu, 0x2FD6FD4Cu,
	0x7FF44F22u, 0xD0346D53u, 0x65F3400Bu, 0xF1F6E008u, 0xF04DF0DCu, 0xE008FD1Au,
	0xF0F5FFF6u, 0xFFE58901u, 0xA0188B01u, 0xE000E000u, 0xB0B9F4F6u, 0xF4120009u,
	0x31FCE104u, 0xF442D02Au, 0xF008F118u, 0xF410F112u, 0x400BD026u, 0xD027FF02u,
	0xF108F0F1u, 0xF0D5F012u, 0x7E013EEAu, 0x7F0C60E3u, 0x6DF64F26u, 0xFDF96EF6u,
	0x000BFEF9u, 0xFFFBFFF9u, 0xFFDBFFEBu, 0x2FE6FE4Cu, 0x4F22FD5Cu, 0xD0187FF4u,
	0x65F3400Bu, 0xFFF6E008u, 0x8B01FFD5u, 0xE000A01Bu, 0xF08DFFE0u, 0x8B01F0F5u,
	0xE000A015u, 0xF4F6E000u, 0x0009B082u, 0xE104F412u, 0xF01831FCu, 0xD00DF442u,
	0x400BF002u, 0xD00CF400u, 0xFF12F108u, 0xF0F5FFE0u, 0x7E013EEAu, 0x7F0C60E3u,
	0x6EF64F26u, 0xFEF9FDF9u, 0xFFF9000Bu, 0xBECCCCCDu, 0x3E99999Au, 0x8C2E2E78u,
	0x8C1034BCu, 0x8C103D8Cu, 0x8C2FAD8Cu, 0x8C2FAD88u, 0x8C173400u, 0x8C173414u,
	0x8C010000u, 0x00100000u, 0x8C110000u, 0x2F8662F6u, 0xE9002F96u, 0xE600E800u,
	0x65136423u, 0x6742D31Eu, 0x27787410u, 0x37308903u, 0xA0018B0Bu, 0x76017801u,
	0x8BF44510u, 0x89042668u, 0x89022888u, 0x6832D317u, 0xD3175931u, 0x6426701Cu,
	0x89042998u, 0x89012448u, 0x6493A001u, 0x65266483u, 0x67266626u, 0x41100283u,
	0x20768908u, 0x206670F8u, 0x20462056u, 0x00832036u, 0x703CAFE9u, 0x2076D30Bu,
	0x206670F8u, 0x20462056u, 0x00832036u, 0x68F669F6u, 0x7020D307u, 0x6403430Bu,
	0x4F26D306u, 0x0009432Bu, 0x44200000u, 0x8C173404u, 0xE0000000u, 0xF0000000u,
	0x8C2763BCu, 0x8C275792u, 0x6112D128u, 0x8B1A2118u, 0x6112D121u, 0x8B162118u,
	0xD22050F3u, 0xD2203028u, 0x890D3022u, 0x65034001u, 0x45014509u, 0x325CD21Du,
	0xE5076220u, 0x600B2059u, 0x6023420Du, 0xC901A001u, 0x2008E001u, 0x000B8B01u,
	0xD119F19Du, 0xF118000Bu, 0x2F464F22u, 0xE001D115u, 0xD0162102u, 0x0009400Bu,
	0x2F0664F2u, 0xE000D111u, 0xD0122102u, 0x0009400Bu, 0x7F0463F6u, 0x23384F26u,
	0x000B0329u, 0xD006E1FEu, 0x2012E101u, 0x402BD008u, 0xD0030009u, 0x2012E100u,
	0x402BD005u, 0x00090009u, 0x8C173414u, 0x8C010000u, 0x00100000u, 0x8C110000u,
	0x8C28A9B6u, 0x8C173410u, 0x8C173400u, 0x8C08B608u, 0xA001D122u, 0xD1220009u,
	0x2FE64F22u, 0x6E432FD6u, 0x0DEED020u, 0x64E3410Bu, 0x60E3D11Fu, 0xF4087074u,
	0xF5087008u, 0x6213F118u, 0xF2287204u, 0xF151F241u, 0xF2227208u, 0xF028F112u,
	0xF025F210u, 0xD2178B0Du, 0x2F066022u, 0x2202E001u, 0x64E3D115u, 0x7474BE50u,
	0x61F6D212u, 0x20082212u, 0xD00E8B01u, 0x6DF60ED6u, 0x4F266EF6u, 0x0009000Bu,
	0x4F222FE6u, 0x60E36E43u, 0xF508707Cu, 0x402BD00Bu, 0x2FE60009u, 0x6E434F22u,
	0x707C60E3u, 0xD008F508u, 0x0009402Bu, 0x8C173378u, 0x8C17338Au, 0x000000A8u,
	0x8C2E2D10u, 0x8C173414u, 0x8C2E2D64u, 0x8C091478u, 0x8C091F70u
};
static const struct { u32 address, own[4], to, base; } jgr_wide_sites[] =
{
	{0x8C0C32CCu, {0xC718D217u, 0x7204F008u, 0xF015F128u, 0x000B8B01u}, 0x8C173000u, 0x8C2E2D90u},
	{0x8C0C3344u, {0xC718D217u, 0x7204F008u, 0xF015F128u, 0x000B8B01u}, 0x8C173000u, 0x8C2E2D64u},
	{0x8C0C33BCu, {0xC718D217u, 0x7204F008u, 0xF015F128u, 0x000B8B01u}, 0x8C173000u, 0x8C2E2D38u},
	{0x8C0C9D50u, {0xFFEBFFFBu, 0xFE5CFFDBu, 0xFD4C2FE6u, 0x4F222FD6u}, 0x8C1730B2u, 0},
	{0x8C0C9DD0u, {0xFFEBFFFBu, 0xFE4CFFDBu, 0xFD5C2FE6u, 0x7FF44F22u}, 0x8C173126u, 0},
	/* (two kinds of object's drawing, which keeps the model it picks at
	 * +0xA8: three words, r0) */
	{0x8C09146Cu, {0x4F222FE6u, 0x60E36E43u, 0xF508707Cu, 0x727462E3u}, 0x8C173310u, 2},
	{0x8C091F64u, {0x4F222FE6u, 0x60E36E43u, 0xF508707Cu, 0x727462E3u}, 0x8C173316u, 2},
	/* (the polygon library's copy: three words, r0 and r1 the game's) */
	{0x8C272844u, {0xD30C62F6u, 0x6426701Cu, 0x66266526u, 0x02836726u}, 0x8C1731BCu, 1}
};
#define JGR_WIDE_SITES (sizeof(jgr_wide_sites) / sizeof(jgr_wide_sites[0]))
/* Words changed alone: the logic's and the drawing's first call (a
 * timer's read) made to set and clear the pass flag. (The walkers' calls
 * and bits are Graphics Enhancements': jgr_gfx_walk_sites, which it
 * writes for every shape, the walkers' being farther too.) */
static const struct { u32 address, own, to; } jgr_wide_words[] =
{
	{0x8C0B2C80u, 0x8C28A9B6u, 0x8C1732D6u},
	{0x8C0B3008u, 0x8C28A9B6u, 0x8C1732E2u}
};
#define JGR_WIDE_SINGLE (sizeof(jgr_wide_words) / sizeof(jgr_wide_words[0]))
/* 1/k, and the left and right of a polygon drawn across the screen (a
 * unit past the picture's sides), at each shape */
#define JGR_WIDE_DATA_WORDS 3u
static const u32 jgr_wide_data[JGR_WIDE_VALUES][JGR_WIDE_DATA_WORDS] =
{
	{0, 0, 0},
	{0x3F400000u, 0xC2D75556u, 0x443AEAABu},  /* 3/4: -107.67, 747.67 */
	{0x3F124925u, 0xC3710000u, 0x445C4000u},  /* 4/7: -241, 881 */
	{0x3EC00000u, 0xC4059555u, 0x4492CAABu}   /* 3/8: -534.33, 1174.33 */
};
/* The calls (where each returns to) whose test is widened: drawing's,
 * each seen in the states (docs/patch-jgr.md, "Widescreen"); every other
 * call gets the game's own, a bit each in a map of the program's first
 * MiB at 0x8C110000 */
#define JGR_WIDE_MAP  0x8C110000u
#define JGR_WIDE_CODE_FROM 0x8C010000u
static const u32 jgr_wide_callers[] =
{
	0x8C03104Eu, 0x8C0312A0u, 0x8C03E8CEu, 0x8C0462BEu, 0x8C0478FEu, 0x8C047C02u,
	0x8C04914Au, 0x8C0491B6u, 0x8C04A3AAu, 0x8C04CE8Au, 0x8C04D4AAu, 0x8C04DE28u,
	0x8C050564u, 0x8C0578E4u, 0x8C057F36u, 0x8C05844Au, 0x8C0590C2u, 0x8C05A752u,
	0x8C05C212u, 0x8C05C994u, 0x8C069FD8u, 0x8C06AD8Cu, 0x8C06B960u, 0x8C08B632u,
	0x8C09148Eu, 0x8C091F86u, 0x8C095C50u, 0x8C0960A8u, 0x8C09B79Eu, 0x8C0C9E54u, 0x8C0C9ECAu,
	0x8C0C9F82u, 0x8C0CA042u, 0x8C0DB2E2u, 0x8C0DB716u, 0x8C0DD048u, 0x8C0DE948u,
	0x8C0E1816u, 0x8C0E3752u, 0x8C0E4B0Cu, 0x8C0F04B2u
};
#define JGR_WIDE_CALLERS (sizeof(jgr_wide_callers) / sizeof(jgr_wide_callers[0]))
#define JGR_WIDE_COUNT (JGR_WIDE_WORDS + JGR_WIDE_DATA_WORDS + JGR_WIDE_SITES * 4 + JGR_WIDE_SINGLE \
	+ JGR_WIDE_CALLERS)
static pdc_patch_write_t jgr_wide_tables[JGR_WIDE_VALUES][JGR_WIDE_COUNT];
static size_t jgr_wide_counts[JGR_WIDE_VALUES];
static int jgr_wide_made;

static const pdc_patch_write_t *wide(unsigned value, size_t *count)
{
	if (!jgr_wide_made)
	{
		unsigned v;
		size_t i, k;

		for (v = 0; v < JGR_WIDE_VALUES; v++)
		{
			pdc_patch_write_t *t = jgr_wide_tables[v];
			size_t n = 0;

			for (i = 0; i < JGR_WIDE_WORDS; i++)
				n = jgr_gfx_put(t, n, JGR_WIDE_CODE + (u32)i * 4, v ? jgr_wide_code[i] : 0, 32);
			for (i = 0; i < JGR_WIDE_DATA_WORDS; i++)
				n = jgr_gfx_put(t, n, JGR_WIDE_DATA + (u32)i * 4, jgr_wide_data[v][i], 32);
			for (i = 0; i < JGR_WIDE_SITES; i++)
				for (k = 0; k < 4; k++)
				{
					/* mov.l l_base,r1 / mov.l l_to,r0 / jmp @r0 / nop, or
					 * (base 1) mov.l l_to,r3 / jmp @r3 / nop / nop and the
					 * game's fourth word, or (base 2) the same with r0 */
					const int three = jgr_wide_sites[i].base == 1 || jgr_wide_sites[i].base == 2;
					const u32 stub = three
						? (k == 0 ? (jgr_wide_sites[i].base == 2 ? 0x402BD001u : 0x432BD301u)
							: k == 1 ? 0x00090009u : k == 2 ? jgr_wide_sites[i].to : jgr_wide_sites[i].own[3])
						: (k == 0 ? 0xD002D101u : k == 1 ? 0x0009402Bu : k == 2 ? jgr_wide_sites[i].base : jgr_wide_sites[i].to);

					n = jgr_gfx_put(t, n, jgr_wide_sites[i].address + (u32)k * 4,
						v ? stub : jgr_wide_sites[i].own[k], 32);
				}
			for (i = 0; i < JGR_WIDE_SINGLE; i++)
				n = jgr_gfx_put(t, n, jgr_wide_words[i].address,
					v ? jgr_wide_words[i].to : jgr_wide_words[i].own, 32);
			/* (the map's words: each once, with every bit of its calls) */
			for (i = 0; i < JGR_WIDE_CALLERS; i++)
			{
				const u32 half = (jgr_wide_callers[i] - JGR_WIDE_CODE_FROM) / 2;
				const u32 address = JGR_WIDE_MAP + (half / 8 & ~3u);
				u32 bits = 0;
				size_t j, first = i;

				for (j = 0; j < JGR_WIDE_CALLERS; j++)
				{
					const u32 h = (jgr_wide_callers[j] - JGR_WIDE_CODE_FROM) / 2;

					if (JGR_WIDE_MAP + (h / 8 & ~3u) == address)
					{
						if (j < first)
							first = j;
						bits |= 1u << ((h / 8 & 3u) * 8 + h % 8);
					}
				}
				if (first == i)
					n = jgr_gfx_put(t, n, address, v ? bits : 0, 32);
			}
			jgr_wide_counts[v] = n;
		}
		jgr_wide_made = 1;
	}
	if (value >= JGR_WIDE_VALUES)
	{
		*count = 0;
		return NULL;
	}
	/* (Graphics Enhancements' circles at this shape too: the manager asks
	 * for Widescreen's table first) */
	jgr_wide_shape = value;
	*count = jgr_wide_counts[value];
	return jgr_wide_tables[value];
}

/* ---- Expansion RAM Enhancements: the 16 MB a NAOMI's memory adds ----
 *
 * The machine has 32 MB of main memory and 16 MB of video memory
 * (docs/patch-jgr.md, "Expansion RAM Enhancements"); the game, which
 * writes nothing past its 16 MB and uses half of its video memory, is
 * given the upper 16 MB for what it was short of:
 *
 *  - The graphics library's buffer of a frame's polygons. The game's
 *    init (0x8C0141C8) asks for 250,000 words of opaque polygons, 150,000
 *    of opaque modifiers, the translucent ones sent straight to the tile
 *    accelerator, 100,000 of translucent modifiers and 50,000 of
 *    punch-through (njInitVertexBuffer, 0x8C27C5F6), which the library
 *    allocates (2,200,560 bytes, at 0x8C5E6B40). Its call is sent to
 *    xram_vb (0x8C170000, in memory the game never uses): the library's
 *    allocation is made as the init would have made it and kept, so the
 *    heap is the game's own; the library is given a buffer at
 *    0xAD000000 (the upper 16 MB) in its place, through the two words
 *    njSetVertexBuffer sets (0x8C2AD498, 0x8C2AD49C: 8 MB), and asked
 *    for four times the opaque polygons (1,000,000 words, 4 MB) and
 *    punch-through (200,000), and four times the translucent modifiers
 *    and nearly three times the opaque (400,000 each): the cities'
 *    sections kept draw more of each, and the library writes past a
 *    list's end. Graphics Enhancements draws its blocks while the opaque
 *    list has room (it reads the list's start, end and next place).
 *    (The first version gave it 5 MB, the opaque list alone larger: a
 *    state of it keeps that.)
 *    The init runs once, at power-on, some 150 vertical blanks after the
 *    program is loaded (the writes are in by then); a state of the
 *    machine without the memory, loaded, keeps the buffer it has.
 *
 * xram_vb: sts.l pr,@-r15 / mov.l r4..r7,@-r15 / mov.l l_stock,r4 /
 * mov.l l_malloc,r0 / jsr @r0 / nop / mov.l l_user,r1 / mov.l l_buf,r2 /
 * mov.l r2,@r1 / mov.l l_size,r2 / mov.l r2,@(4,r1) / mov.l @r15+,r7..r4
 * / lds.l @r15+,pr / mov.l l_opaque,r4 / mov.l l_opmod,r5 / mov.l
 * l_trmod,r7 / mov.l l_punch,r1 / mov.l r1,@r15 (the fifth argument) /
 * mov.l l_init,r0 / jmp @r0 / nop; l_stock 2,200,624 (what the library
 * asks for), l_malloc 0x8C28D656 (the allocation the library makes),
 * l_user 0x8C2AD498, l_buf 0xAD000000, l_size 0x800000, l_opaque
 * 1,000,000, l_opmod 400,000, l_trmod 400,000, l_punch 200,000, l_init
 * 0x8C27C5F6. */
#define JGR_XRAM_CALL      0x8C0142B8u
#define JGR_XRAM_INIT      0x8C27C5F6u
#define JGR_XRAM_VB        0x8C170000u
#define JGR_XRAM_VB_WORDS  24u
static const u32 jgr_xram_vb[JGR_XRAM_VB_WORDS] =
{
	0x2F464F22u, 0x2F662F56u, 0xD40B2F76u, 0x400BD00Bu, 0xD10B0009u, 0x2122D20Bu,
	0x1121D20Bu, 0x66F667F6u, 0x64F665F6u, 0xD4094F26u, 0xD70AD509u, 0x2F12D10Au,
	0x402BD00Au, 0x00090009u,
	0x002194B0u, 0x8C28D656u, 0x8C2AD498u, 0xAD000000u, 0x00800000u, 1000000u,
	400000u, 400000u, 200000u, 0x8C27C5F6u
};
#define JGR_XRAM_COUNT (1u + JGR_XRAM_VB_WORDS + 3u + JGR_GD_STAT_WORDS + JGR_SEC_SITES * 2u + 1u)
#define JGR_XRAM_VALUES 4u
/* (the values: 0 off, 1 on, and the tests' own, which no option a
 * frontend is told of gives: 2 on without the disc cache and the cities'
 * sections - the game's own words where they write, so that the rest is
 * held to the option off's game word for word -, 3 on without the
 * sections' drawing - their units kept and served, nothing set or drawn,
 * so the game's reads are as with them) */
static pdc_patch_write_t jgr_xram_tables[JGR_XRAM_VALUES][JGR_XRAM_COUNT];
static int jgr_xram_made;

static const pdc_patch_write_t *xram(unsigned value, size_t *count)
{
	if (!jgr_xram_made)
	{
		unsigned v, i;

		for (v = 0; v < JGR_XRAM_VALUES; v++)
		{
			pdc_patch_write_t *t = jgr_xram_tables[v];
			const unsigned c = v == 1 || v == 3, sec = v == 1;
			pdc_patch_write_t *x;

			/* (off, the game's own words: its call, and nothing in the room) */
			t[0].address = JGR_XRAM_CALL;
			t[0].value   = v ? JGR_XRAM_VB : JGR_XRAM_INIT;
			t[0].bits    = 32;
			for (i = 0; i < JGR_XRAM_VB_WORDS; i++)
			{
				t[1 + i].address = JGR_XRAM_VB + 4 * i;
				t[1 + i].value   = v ? jgr_xram_vb[i] : 0;
				t[1 + i].bits    = 32;
			}
			/* the disc's reads: ReqCmd's trap and the one the BIOS
			 * returns to; GetCmdStat's vector, and its code (the game's
			 * own: mov #0,r6, the vector's place, nothing) */
			t[1 + i].address = JGR_GD_REQ;
			t[1 + i].value   = c ? PDC_PATCH_TRAP : JGR_GD_OWN;
			t[1 + i].bits    = 16;
			t[2 + i].address = JGR_GD_STAT_VEC;
			t[2 + i].value   = c ? JGR_GD_STAT_PTR : JGR_GD_VECTOR;
			t[2 + i].bits    = 32;
			t[3 + i].address = JGR_GD_REQ_RET;
			t[3 + i].value   = c ? (u32)PDC_PATCH_TRAP | (u32)PDC_PATCH_TRAP << 16 : 0;
			t[3 + i].bits    = 32;
			for (i = 0; i < JGR_GD_STAT_WORDS; i++)
			{
				t[1 + JGR_XRAM_VB_WORDS + 3 + i].address = JGR_GD_STAT_CODE + 4 * i;
				t[1 + JGR_XRAM_VB_WORDS + 3 + i].value   = c ? jgr_gd_stat[i] : 0;
				t[1 + JGR_XRAM_VB_WORDS + 3 + i].bits    = 32;
			}
			/* the cities' sections: the drawing's calls of a test sent
			 * to the traps, and the end of Shibuya-cho's loop of blocks */
			x = &t[1 + JGR_XRAM_VB_WORDS + 3 + JGR_GD_STAT_WORDS];
			for (i = 0; i < JGR_SEC_SITES; i++)
			{
				x[i * 2].address     = jgr_sec_sites[i].literal;
				x[i * 2].value       = sec ? JGR_SEC_STUB + i * 4u : jgr_sec_sites[i].test;
				x[i * 2].bits        = 32;
				x[i * 2 + 1].address = JGR_SEC_STUB + i * 4u;
				x[i * 2 + 1].value   = sec ? 0x00090000u | PDC_PATCH_TRAP : 0;
				x[i * 2 + 1].bits    = 32;
			}
			x[i * 2].address = JGR_SEC_LOOP_END;
			x[i * 2].value   = sec ? PDC_PATCH_TRAP : JGR_SEC_LOOP_OWN;
			x[i * 2].bits    = 16;
		}
		jgr_xram_made = 1;
	}
	if (value >= JGR_XRAM_VALUES)
	{
		*count = 0;
		return NULL;
	}
	*count = JGR_XRAM_COUNT;
	return jgr_xram_tables[value];
}

/* Fast I/O Enhancements: the traps in gdFsReqRd32, in ADXF's read and
 * in the memory card's notice (1); the tests' own,
 * which no option a frontend is told of gives (2): the read made at once
 * and then by the drive, the two compared; off, the game's own words. On,
 * the streams' sectors are listed (the content is starting, the machine
 * standing still). */
#define JGR_FAST_WRITES 4
static const pdc_patch_write_t jgr_fast_tables[3][JGR_FAST_WRITES] =
{
	{ {JGR_FAST_SITE, JGR_FAST_OWN, 16}, {JGR_FAST_CHECK, JGR_FAST_CHECK_OWN, 16},
	  {JGR_FAST_READ, JGR_FAST_READ_OWN, 16}, {JGR_FAST_CARD, JGR_FAST_CARD_OWN, 16} },
	{ {JGR_FAST_SITE, PDC_PATCH_TRAP, 16}, {JGR_FAST_CHECK, JGR_FAST_CHECK_OWN, 16},
	  {JGR_FAST_READ, PDC_PATCH_TRAP, 16}, {JGR_FAST_CARD, PDC_PATCH_TRAP, 16} },
	{ {JGR_FAST_SITE, PDC_PATCH_TRAP, 16}, {JGR_FAST_CHECK, PDC_PATCH_TRAP, 16},
	  {JGR_FAST_READ, JGR_FAST_READ_OWN, 16}, {JGR_FAST_CARD, JGR_FAST_CARD_OWN, 16} }
};

static const pdc_patch_write_t *fast_io(unsigned value, size_t *count)
{
	if (value > 2)
	{
		*count = 0;
		return NULL;
	}
	if (value)
		jgr_streams_make();
	*count = JGR_FAST_WRITES;
	return jgr_fast_tables[value];
}

const pdc_patch_title_t pdc_patch_title_jgr =
{
	"MK-51058", "V1.005", "patch_jgr_fps_unlock",
	fps_unlock, cpu_percent, idle_loops, "patch_jgr_code_opt", vblank, NULL, trap, settle, loaded,
	ready, "patch_jgr_gfx", gfx, "patch_jgr_widescreen", wide, NULL,
	"patch_jgr_xram", xram, code, held,
	"patch_jgr_fast_io", fast_io
};
