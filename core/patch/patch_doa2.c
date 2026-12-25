#include <stddef.h>

#include "patch_manager.h"
#include "patch_cri.h"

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

/* ---- Fast I/O Enhancements: a load finished in the call ----
 *
 * docs/patch-doa2.md; patch_cri.c has the traps. The game's two loaders:
 * a file whole with everything waiting for it (0x8C015924, by gdFsRead),
 * and one file at a time begun (0x8C0159BC, by CRI's library) and looked
 * at once a turn (0x8C015A98). The music, one file of it, is CRI's
 * streams' and stays on the drive. */
static const u32 loads[] = { 0x8C015A78u };

static const pdc_cri_t cri =
{
	0x8C1168F4u, 0x8C114ACCu, 0x8C11F3ACu, 0x8C114B88u,
	loads, sizeof(loads) / sizeof(loads[0]), 0x8C1167A4u, 0x8C01597Eu
};

static const pdc_patch_write_t fast_off[] =
{
	{0x8C1168F4u, PDC_CRI_REQUEST_OWN, 16}, {0x8C114ACCu, PDC_CRI_BEGUN_OWN, 16}
};

static const pdc_patch_write_t fast_on[] =
{
	{0x8C1168F4u, PDC_PATCH_TRAP, 16}, {0x8C114ACCu, PDC_PATCH_TRAP, 16}
};

static const pdc_patch_write_t *fast_io(unsigned value, size_t *count)
{
	*count = sizeof(fast_on) / sizeof(fast_on[0]);
	return value > 1 ? NULL : value ? fast_on : fast_off;
}

static int trap(unsigned fps, u32 pc, struct Sh4Context *cpu)
{
	(void)fps;
	return pdc_cri_trap(&cri, pc, cpu);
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
		{ 0x8C12F996u, 0x890D2338u },
		{ 0x8C12F99Cu, 0x63F2E407u },
		{ 0x8C12D2C0u, 0x7FF84F22u },
		{ 0x8C12BE60u, 0x0009000Bu },
		{ 0x8C1168F0u, 0x63E2E0F6u },
		{ 0x8C114AC8u, 0x1EC20009u }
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
	fps_unlock, cpu_percent, idle_loops, "patch_doa2_code_opt", NULL, NULL, trap,
	settle, loaded, ready, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
	"patch_doa2_fast_io", fast_io
};
