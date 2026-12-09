#include <stddef.h>

#include "patch_manager.h"

/* T3601N V1.100, Dead or Alive 2: Code Optimizations (docs/patch-doa2.md).
 *
 * The waits of the display library (kamui2 Ver 16,3,2,0) spin: each turn
 * calls a callback the game leaves empty and looks at words the interrupt
 * handlers set. The call (jsr) becomes SLEEP: the SH4 stands still until
 * an interrupt, the instruction after it (the call's delay slot, which
 * loads the callback's argument) runs as before, and the loop looks at
 * the words again. Nothing else reads the registers the empty callback
 * would have left (it changes none) or pr, which the function sets again
 * before its next return.
 * - 0x8C12F99A: the wait for the vertical blank (0x8C12F960): the dispatcher 0x8C12D2C0 with r4 7, whose callback (0x8C30C778) is 0x8C12BE60: rts, nop; the count at 0x8C2F5E80 + 0x940 and a time-out of 0x100000 turns.
 */
static const pdc_patch_write_t idle_off[] =
{
	{0x8C12F99Au, 0x4D0Bu, 16}
};

static const pdc_patch_write_t idle_on[] =
{
	{0x8C12F99Au, 0x001Bu, 16}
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
		{ 0x8C12F996u, 0x890D2338u },
		{ 0x8C12F99Cu, 0x63F2E407u },
		{ 0x8C12D2C0u, 0x7FF84F22u },
		{ 0x8C12BE60u, 0x0009000Bu }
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

const pdc_patch_title_t pdc_patch_title_doa2 =
{
	"T3601N", "V1.100", NULL,
	fps_unlock, cpu_percent, idle_loops, "patch_doa2_code_opt", NULL, NULL, NULL,
	NULL, NULL, ready, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL
};
