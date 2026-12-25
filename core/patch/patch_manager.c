#include <string.h>

#include "patch_manager.h"
#include "hw/sh4/sh4_mem.h"
#include "hw/sh4/sh4_sched.h"
#include "reios/reios.h"
#include "hw/pvr/spg.h"
#include "hw/pvr/pvr_mem.h"
#include "hw/aica/aica_if.h"

static const pdc_patch_title_t *const titles[] =
{
	&pdc_patch_title_jgr,
	&pdc_patch_title_sc,
	&pdc_patch_title_ika,
	&pdc_patch_title_ct,
	&pdc_patch_title_chu,
	&pdc_patch_title_doa2
};

static const pdc_patch_title_t *current;
/* The tables in force, each written once at a vertical blank: FPS
 * Unlock's (or the game's own words, off), the idle loops', Graphics
 * Enhancements', Widescreen's and Expansion RAM Enhancements' (or the
 * game's own words), the rest of Code Optimizations', and Fast I/O
 * Enhancements' (or the game's own words) */
#define PATCH_SETS 7
#define SET_WIDE   3
#define SET_XRAM   4
#define SET_CODE   5
#define SET_FAST   6
static const pdc_patch_write_t *sets[PATCH_SETS];
static size_t set_counts[PATCH_SETS];
static unsigned current_fps;
static int idle_on;
static int code_on;
static unsigned gfx_wanted, current_gfx;
static unsigned wide_wanted, current_wide;
static unsigned xram_wanted, current_xram;
static unsigned fast_wanted, current_fast;

unsigned pdc_patch_manager_fps(const char *value)
{
	if (!value)
		return 0;
	if (!strcmp(value, "60"))
		return 60;
	if (!strcmp(value, "90"))
		return 90;
	if (!strcmp(value, "120"))
		return 120;
	return 0;
}

unsigned pdc_patch_manager_wide_value(const char *value)
{
	if (!value)
		return 0;
	if (!strcmp(value, "16:9"))
		return PDC_PATCH_WIDE_16_9;
	if (!strcmp(value, "21:9"))
		return PDC_PATCH_WIDE_21_9;
	if (!strcmp(value, "32:9"))
		return PDC_PATCH_WIDE_32_9;
	return 0;
}

size_t pdc_patch_manager_titles(void)
{
	return sizeof(titles) / sizeof(titles[0]);
}

const pdc_patch_title_t *pdc_patch_manager_title(size_t index)
{
	return index < pdc_patch_manager_titles() ? titles[index] : NULL;
}

/* @text is @name with nothing but spaces after it */
static int field_is(const char *text, size_t len, const char *name)
{
	const size_t name_len = strlen(name);
	size_t i;

	if (len < name_len || memcmp(text, name, name_len) != 0)
		return 0;
	for (i = name_len; i < len; i++)
		if (text[i] != ' ' && text[i] != '\0')
			return 0;
	return 1;
}

const pdc_patch_title_t *pdc_patch_manager_find(const char *product,
		size_t product_len, const char *version, size_t version_len)
{
	size_t i;

	for (i = 0; i < pdc_patch_manager_titles(); i++)
		if (field_is(product, product_len, titles[i]->product)
				&& field_is(version, version_len, titles[i]->version))
			return titles[i];
	return NULL;
}

/* The tests' title (pdc_patch_manager_start_test()): a rate and a speed
 * for a disc that has no title, and with @test_hook a table and a call
 * as a title has them - one word of the page the program starts in is
 * written, and the word the program names to the port is made one more. */
#define TEST_WORD 0x8C010FFCu
static unsigned test_percent;
static int test_hook;
static const pdc_patch_write_t test_writes[] = { {TEST_WORD, 0x00090009u, 32} };

static const pdc_patch_write_t *test_fps_unlock(unsigned fps, size_t *count)
{
	(void)fps;
	*count = test_hook ? sizeof(test_writes) / sizeof(test_writes[0]) : 0;
	return test_writes;
}

static unsigned test_cpu_percent(unsigned fps)
{
	(void)fps;
	return test_percent;
}

static void test_call(unsigned fps, u32 value)
{
	u8 *word;
	u32 v;

	(void)fps;
	if (!test_hook || (value & 0xFF000003u) != 0x8C000000u)
		return;
	word = pdc_patch_ram(value);
	v = ((u32)word[0] | (u32)word[1] << 8 | (u32)word[2] << 16 | (u32)word[3] << 24) + 1;
	word[0] = (u8)v;
	word[1] = (u8)(v >> 8);
	word[2] = (u8)(v >> 16);
	word[3] = (u8)(v >> 24);
}

/* (Fast I/O Enhancements in force for it, with nothing written: what a
 * disc's list and the option let through, for the tests) */
static const pdc_patch_write_t *test_fast_io(unsigned value, size_t *count)
{
	(void)value;
	*count = 0;
	return test_writes;
}

static const pdc_patch_title_t test_title =
{
	"", "", NULL,
	test_fps_unlock, test_cpu_percent, NULL, NULL, NULL, test_call, NULL, NULL, NULL,
	NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
	NULL, test_fast_io
};

const pdc_patch_title_t *pdc_patch_manager_current(void)
{
	return current != &test_title ? current : NULL;
}

int pdc_patch_manager_idle_loops(void)
{
	return idle_on;
}

int pdc_patch_manager_code(void)
{
	return code_on;
}

void pdc_patch_manager_set_gfx(unsigned value)
{
	gfx_wanted = value;
}

unsigned pdc_patch_manager_gfx(void)
{
	return current_gfx;
}

void pdc_patch_manager_set_wide(unsigned value)
{
	wide_wanted = value;
}

unsigned pdc_patch_manager_wide(void)
{
	return current_wide;
}

int pdc_patch_manager_xram_wanted(const char *product, size_t product_len,
		const char *version, size_t version_len, int on)
{
	const pdc_patch_title_t *title = pdc_patch_manager_find(product, product_len,
			version, version_len);

	return on && title && title->option_xram && title->xram;
}

void pdc_patch_manager_set_xram(unsigned value)
{
	xram_wanted = value;
}

unsigned pdc_patch_manager_xram(void)
{
	return current_xram;
}

void pdc_patch_manager_set_fast_io(unsigned value)
{
	fast_wanted = value;
}

unsigned pdc_patch_manager_fast_io(void)
{
	return current_fast;
}

int pdc_patch_fast_io(void)
{
	return current_fast && pdc_patch_disc_files() != 0;
}

static unsigned start(const pdc_patch_title_t *title, unsigned fps, int code_optimizations)
{
	unsigned percent = 100;
	size_t i;

	current = title;
	for (i = 0; i < PATCH_SETS; i++)
	{
		sets[i]       = NULL;
		set_counts[i] = 0;
	}
	current_fps = 0;
	idle_on     = 0;
	code_on     = 0;
	current_gfx = 0;
	current_wide = 0;
	current_xram = 0;
	current_fast = 0;
	if (current && fps)
	{
		sets[0] = current->fps_unlock(fps, &set_counts[0]);
		if (sets[0] || current->vblank)
		{
			current_fps = fps;
			percent     = current->cpu_percent(fps);
		}
	}
	if (current)
	{
		/* Off: the game's own words, for a state saved with the option on */
		if (!current_fps)
			sets[0] = current->fps_unlock(0, &set_counts[0]);
		/* The idle loops: FPS Unlock's and Code Optimizations', once */
		if (current->idle_loops)
		{
			idle_on = current_fps != 0 || code_optimizations != 0;
			sets[1] = current->idle_loops(idle_on, &set_counts[1]);
			if (!sets[1])
				idle_on = 0;
		}
		/* The rest of Code Optimizations: with either option, once, as
		 * the idle loops */
		if (current->code)
		{
			code_on = current_fps != 0 || code_optimizations != 0;
			sets[SET_CODE] = current->code(code_on, &set_counts[SET_CODE]);
			if (!sets[SET_CODE])
				code_on = 0;
		}
		/* Fast I/O Enhancements: its writes with a disc whose files are
		 * known (an image), or the game's own words (first: a title's
		 * other tables may share its places) */
		if (current->fast_io)
		{
			sets[SET_FAST] = NULL;
			if (fast_wanted && pdc_patch_disc_files() != 0)
				sets[SET_FAST] = current->fast_io(fast_wanted, &set_counts[SET_FAST]);
			if (sets[SET_FAST])
				current_fast = fast_wanted;
			else
				sets[SET_FAST] = current->fast_io(0, &set_counts[SET_FAST]);
		}
		/* Widescreen: its writes, or the game's own words (first: a
		 * title's Graphics Enhancements may draw for its shape) */
		if (current->wide)
		{
			sets[SET_WIDE] = current->wide(wide_wanted, &set_counts[SET_WIDE]);
			if (sets[SET_WIDE] && wide_wanted)
				current_wide = wide_wanted;
			else
				sets[SET_WIDE] = current->wide(0, &set_counts[SET_WIDE]);
		}
		/* Expansion RAM Enhancements: its writes on a machine with the
		 * memory (first: Graphics Enhancements may draw with its room),
		 * or the game's own words */
		if (current->xram)
		{
			sets[SET_XRAM] = NULL;
			if (xram_wanted && RAM_SIZE >= PDC_PATCH_XRAM_RAM && VRAM_SIZE >= PDC_PATCH_XRAM_VRAM)
				sets[SET_XRAM] = current->xram(xram_wanted, &set_counts[SET_XRAM]);
			if (sets[SET_XRAM])
				current_xram = xram_wanted;
			else
				sets[SET_XRAM] = current->xram(0, &set_counts[SET_XRAM]);
		}
		/* Graphics Enhancements: its writes, or the game's own words */
		if (current->gfx)
		{
			sets[2] = current->gfx(gfx_wanted, &set_counts[2]);
			if (sets[2] && gfx_wanted)
				current_gfx = gfx_wanted;
			else
				sets[2] = current->gfx(0, &set_counts[2]);
		}
	}
	for (i = 0; i < PATCH_SETS; i++)
		if (!sets[i])
			set_counts[i] = 0;
	spg_set_unlock_hz(current_fps);
	sh4_set_cycle_percent(percent);
	return current_fps;
}

void pdc_patch_manager_hooked(void (*tell)(u32 address))
{
	size_t s, i;

	if (!current_fps || !(current->call || current->trap))
		return;
	/* (FPS Unlock's and the idle loops': Graphics Enhancements',
	 * Widescreen's, Expansion RAM Enhancements', the code table's and Fast
	 * I/O Enhancements' words are the same all the while, and no hook
	 * writes near them) */
	for (s = 0; s < 2; s++)
		for (i = 0; i < set_counts[s]; i++)
			tell(sets[s][i].address);
}

unsigned pdc_patch_manager_start(unsigned fps, int code_optimizations)
{
	return start(pdc_patch_manager_find(ip_meta.product_number,
			sizeof(ip_meta.product_number),
			ip_meta.product_version, sizeof(ip_meta.product_version)),
			fps, code_optimizations);
}

unsigned pdc_patch_manager_start_test(unsigned fps, unsigned percent, int hook)
{
	test_percent = percent < 100 ? 100 : percent;
	test_hook    = hook != 0;
	return start(&test_title, fps, 0);
}

void pdc_patch_manager_call(u32 value)
{
	if (current_fps && current->call)
		current->call(current_fps, value);
}

int pdc_patch_manager_trap(u32 pc, struct Sh4Context *cpu)
{
	return current && current->trap ? current->trap(current_fps, pc, cpu) : 0;
}

int pdc_patch_manager_writes_in(u32 lo, u32 hi)
{
	size_t s, i;

	if (!current)
		return 0;
	for (s = 0; s < PATCH_SETS; s++)
		for (i = 0; i < set_counts[s]; i++)
		{
			/* (the SH4's address in any of its regions) */
			const u32 a = sets[s][i].address & 0x1FFFFFFFu;

			if (a + 4 > (lo & 0x1FFFFFFFu) && a < (hi & 0x1FFFFFFFu))
				return 1;
		}
	return 0;
}

void pdc_patch_manager_settle(void)
{
	if (current && current->settle)
		current->settle();
}

u8 *(*pdc_patch_sq)(void);
void (*pdc_patch_sq_send)(u32 address);
void (*pdc_patch_spend)(u32 cycles);
void (*pdc_patch_ta)(u32 *blocks, u32 count);
u32 (*pdc_patch_ta_input)(const u32 **blocks);
int (*pdc_patch_ta_keep)(const u32 *blocks, u32 count, u32 *where, u32 *sum);
int (*pdc_patch_ta_kept)(u32 where, u32 count, u32 sum);
int (*pdc_patch_disc_read)(u8 *to, u32 fad, u32 n);
void (*pdc_patch_vram_write)(u32 offset, u32 bytes);

u8 *pdc_patch_ram(u32 address)
{
	return GetMemPtr(address, 1);
}

u8 *pdc_patch_vram(u32 offset, u32 bytes)
{
	return vram.data && offset < vram.size && bytes <= vram.size - offset ? &vram.data[offset] : NULL;
}

u8 *pdc_patch_aram(u32 offset, u32 bytes)
{
	return aica_ram.data && offset < aica_ram.size && bytes <= aica_ram.size - offset
		? &aica_ram.data[offset] : NULL;
}

/* The tables' words that differ are written; whether any was */
static int tables_write(void)
{
	size_t s, i;
	int wrote = 0;

	for (s = 0; s < PATCH_SETS; s++)
	{
		/* (every table, the game's own words too: not before the game's
		 * program is there, where something else has the memory) */
		if (s == SET_WIDE && current->wide_ready)
		{
			if (!current->wide_ready())
				continue;
		}
		else if (current->ready && !current->ready())
			continue;
		for (i = 0; i < set_counts[s]; i++)
		{
			const pdc_patch_write_t *w = &sets[s][i];

			if (w->bits == 32)
			{
				if (ReadMem32_nommu(w->address) != w->value)
				{
					WriteMem32_nommu(w->address, w->value);
					wrote = 1;
				}
			}
			else if (w->bits == 16)
			{
				if (ReadMem16_nommu(w->address) != (u16)w->value)
				{
					WriteMem16_nommu(w->address, (u16)w->value);
					wrote = 1;
				}
			}
			else if (ReadMem8_nommu(w->address) != (u8)w->value)
			{
				WriteMem8_nommu(w->address, (u8)w->value);
				wrote = 1;
			}
		}
	}
	return wrote;
}

/* Graphics Enhancements', Widescreen's, Expansion RAM Enhancements', the
 * code table's and Fast I/O Enhancements' words alone, now */
static int gfx_write(void)
{
	const pdc_patch_write_t *saved[PATCH_SETS];
	size_t counts[PATCH_SETS], i;
	int wrote;

	for (i = 0; i < PATCH_SETS; i++)
	{
		saved[i]  = sets[i];
		counts[i] = set_counts[i];
		if (i != 2 && i != SET_WIDE && i != SET_XRAM && i != SET_CODE && i != SET_FAST)
			set_counts[i] = 0;
	}
	wrote = tables_write();
	for (i = 0; i < PATCH_SETS; i++)
	{
		sets[i]       = saved[i];
		set_counts[i] = counts[i];
	}
	return wrote;
}

int pdc_patch_manager_loaded(void)
{
	if (!current)
		return 0;
	if (current->loaded)
		current->loaded(current_fps);
	/* (with FPS Unlock on its words are written at the next vertical
	 * blank, where its turn expects them; Graphics Enhancements',
	 * Widescreen's, Expansion RAM Enhancements' and the code table's are
	 * the same at every turn and are written now as well) */
	return !current_fps ? tables_write() : gfx_write();
}

int pdc_patch_manager_held(void)
{
	return current && current_fps && current->held && (!current->ready || current->ready())
		&& current->held();
}

void pdc_patch_manager_vblank(void)
{
	if (!current)
		return;
	tables_write();
	/* (nor the title's own work on the game's memory) */
	if ((current_fps || current_xram) && current->vblank && (!current->ready || current->ready()))
		current->vblank(current_fps);
}
