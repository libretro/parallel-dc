#include <stddef.h>

#include "patch_manager.h"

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

/* The game's program is in memory: words of it next to the places the
 * table writes, and the empty callback */
static int ready(void)
{
	static const struct { u32 address, word; } own[] =
	{
		{ 0x8C1583F8u, 0x6232D321u },
		{ 0x8C158438u, 0x6232D311u },
		{ 0x8C156C30u, 0x0009000Bu },
		{ 0x8C1566D8u, 0x22127210u }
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
	fps_unlock, cpu_percent, idle_loops, "patch_ct_code_opt", NULL, NULL, NULL,
	NULL, NULL, ready, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL
};
