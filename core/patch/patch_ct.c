#include <stddef.h>

#include "patch_manager.h"
#include "patch_cri.h"
#include "hw/sh4/sh4_if.h"
#include "hw/sh4/sh4_mem.h"

/* MK-51035 V1.004, Crazy Taxi: Code Optimizations (docs/patch-ct.md).
 *
 * The waits of the display library (KAMUI Ver 1.11.0.1 and the display library around it) spin: each turn
 * calls a callback the game leaves empty and looks at words the interrupt
 * handlers set. The call (jsr) becomes SLEEP: the SH4 stands still until
 * an interrupt, the instruction after it (the call's delay slot, which
 * loads the callback's argument) runs as before, and the loop looks at
 * the words again. Nothing else reads the registers the empty callback
 * would have left (it changes none) or pr, which the function sets again
 * before its next return.
 * - 0x8C1583FC: the wait for the scene to be drawn (0x8C1583A0): the callback at 0x0C2E7D88 (0x0C156C30: rts, nop); the flag 0x0C2E7E94, the count 0x0C2E7E90.
 * - 0x8C15843C: the same function's second wait, up to 20 vertical blanks.
 */
static const pdc_patch_write_t idle_off[] =
{
	{0x8C1583FCu, 0x420Bu, 16}, {0x8C15843Cu, 0x420Bu, 16}
};

static const pdc_patch_write_t idle_on[] =
{
	{0x8C1583FCu, 0x001Bu, 16}, {0x8C15843Cu, 0x001Bu, 16}
};

static const pdc_patch_write_t *idle_loops(int on, size_t *count)
{
	*count = sizeof(idle_on) / sizeof(idle_on[0]);
	return on ? idle_on : idle_off;
}

/* (no FPS Unlock) */
static const pdc_patch_write_t *fps_unlock(unsigned fps, size_t *count)
{
	(void)fps;
	*count = 0;
	return NULL;
}

static unsigned cpu_percent(unsigned fps)
{
	(void)fps;
	return 100;
}

/* ---- Fast I/O Enhancements: a load finished in the call ----
 *
 * docs/patch-ct.md; patch_cri.c has the traps. The game's loads, which
 * all wait for the disc and do nothing else: a file whole (0x8C02D4E2),
 * the voices' first piece (0x8C02E7B4) and the heads of a course's pieces
 * and of its land's (0x8C02F1A4, 0x8C02F25C). Left to the drive: the
 * pieces of a course and the voices the game asks for and goes on
 * (0x8C02DFC2, 0x8C02E0E8, 0x8C02E82A), and the music.
 *
 * And a wait for nothing before a course: the game gives back every
 * texture a course may have had (0x8C02EDFC), each until the free video
 * memory grows (0x8C02EDBC, r4 the texture), a hundred tries at the most.
 * One that is not loaded (its count in the table at 0x8C2AC120, 8 bytes
 * each, is 0) is given back by no try and changes nothing: 336 of them
 * are three seconds of counting the free blocks. The routine's first
 * instruction is a trap that answers 0, as it would, for such a one. */
#define CT_GIVE_BACK      0x8C02EDBCu
#define CT_GIVE_BACK_OWN  0x2FE6u /* mov.l r14,@-r15 */
#define CT_TEXTURES       0x8C2AC120u

static const u32 loads[] = { 0x8C02D53Au, 0x8C02E7B8u, 0x8C02F1A8u, 0x8C02F260u };

static const pdc_cri_t cri =
{
	0x8C15E040u, 0x8C150E30u, 0x8C1669F8u, 0x8C150EECu,
	loads, sizeof(loads) / sizeof(loads[0]), 0, 0
};

static const pdc_patch_write_t fast_off[] =
{
	{0x8C15E040u, PDC_CRI_REQUEST_OWN, 16}, {0x8C150E30u, PDC_CRI_BEGUN_OWN, 16},
	{CT_GIVE_BACK, CT_GIVE_BACK_OWN, 16}
};

static const pdc_patch_write_t fast_on[] =
{
	{0x8C15E040u, PDC_PATCH_TRAP, 16}, {0x8C150E30u, PDC_PATCH_TRAP, 16},
	{CT_GIVE_BACK, PDC_PATCH_TRAP, 16}
};

static const pdc_patch_write_t *fast_io(unsigned value, size_t *count)
{
	*count = sizeof(fast_on) / sizeof(fast_on[0]);
	return value > 1 ? NULL : value ? fast_on : fast_off;
}

static int give_back(u32 pc, struct Sh4Context *cpu)
{
	const u8 *p;

	if (((pc ^ CT_GIVE_BACK) & 0x1FFFFFFFu) != 0)
		return 0;
	p = pdc_cri_ram(CT_TEXTURES, 4);
	p = p ? pdc_cri_ram(pdc_cri_rd32(p) + cpu->r[4] * 8, 4) : NULL;
	if (pdc_patch_fast_io() && p && pdc_cri_rd32(p) == 0)
	{
		cpu->r[0] = 0;
		cpu->pc   = cpu->pr;
		return 1;
	}
	/* the game's own: mov.l r14,@-r15 */
	cpu->r[15] -= 4;
	WriteMem32_nommu(cpu->r[15], cpu->r[14]);
	cpu->pc = pc + 2;
	return 1;
}

static int trap(unsigned fps, u32 pc, struct Sh4Context *cpu)
{
	(void)fps;
	return pdc_cri_trap(&cri, pc, cpu) || give_back(pc, cpu);
}

/* (the traps keep nothing: nothing to put back before a state is saved,
 * nothing to drop after one is loaded) */
static void settle(void)
{
}

static void loaded(unsigned fps)
{
	(void)fps;
}

/* The game's program is in memory: words of it next to the places the
 * table writes, and the empty callback */
static int ready(void)
{
	static const struct { u32 address, word; } own[] =
	{
		{ 0x8C1583F8u, 0x6232D321u },
		{ 0x8C158438u, 0x6232D311u },
		{ 0x8C156C30u, 0x0009000Bu },
		{ 0x8C1566D8u, 0x22127210u },
		{ 0x8C15E03Cu, 0x63E2E0F6u },
		{ 0x8C150E2Cu, 0x1EC20009u },
		{ 0x8C02EDC0u, 0x2FB62FC6u }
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

const pdc_patch_title_t pdc_patch_title_ct =
{
	"MK-51035", "V1.004", NULL,
	fps_unlock, cpu_percent, idle_loops, "patch_ct_code_opt", NULL, NULL, trap,
	settle, loaded, ready, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
	"patch_ct_fast_io", fast_io
};
