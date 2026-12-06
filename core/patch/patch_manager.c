#include <string.h>

#include "patch_manager.h"
#include "hw/sh4/sh4_mem.h"
#include "hw/sh4/sh4_sched.h"
#include "reios/reios.h"
#include "hw/pvr/spg.h"

static const pdc_patch_title_t *const titles[] =
{
	&pdc_patch_title_jgr,
	&pdc_patch_title_sc,
	&pdc_patch_title_ika
};

static const pdc_patch_title_t *current;
/* The tables in force, each written once at a vertical blank: FPS
 * Unlock's (or the game's own words, off) and the idle loops' */
#define PATCH_SETS 2
static const pdc_patch_write_t *sets[PATCH_SETS];
static size_t set_counts[PATCH_SETS];
static unsigned current_fps;
static int idle_on;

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

const pdc_patch_title_t *pdc_patch_manager_current(void)
{
	return current;
}

int pdc_patch_manager_idle_loops(void)
{
	return idle_on;
}

unsigned pdc_patch_manager_start(unsigned fps, int code_optimizations)
{
	unsigned percent = 100;
	size_t i;

	current = pdc_patch_manager_find(ip_meta.product_number,
			sizeof(ip_meta.product_number),
			ip_meta.product_version, sizeof(ip_meta.product_version));
	for (i = 0; i < PATCH_SETS; i++)
	{
		sets[i]       = NULL;
		set_counts[i] = 0;
	}
	current_fps = 0;
	idle_on     = 0;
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
	}
	for (i = 0; i < PATCH_SETS; i++)
		if (!sets[i])
			set_counts[i] = 0;
	spg_set_unlock_hz(current_fps);
	sh4_set_cycle_percent(percent);
	return current_fps;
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

void pdc_patch_manager_settle(void)
{
	if (current && current->settle)
		current->settle();
}

u8 *pdc_patch_ram(u32 address)
{
	return GetMemPtr(address, 1);
}

/* The tables' words that differ are written; whether any was */
static int tables_write(void)
{
	size_t s, i;
	int wrote = 0;

	for (s = 0; s < PATCH_SETS; s++)
	{
		/* (FPS Unlock's table, or the game's own words: not before the
		 * game's program is there) */
		if (s == 0 && current->ready && !current->ready())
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

int pdc_patch_manager_loaded(void)
{
	if (!current)
		return 0;
	if (current->loaded)
		current->loaded(current_fps);
	return !current_fps ? tables_write() : 0;
}

void pdc_patch_manager_vblank(void)
{
	if (!current)
		return;
	tables_write();
	if (current_fps && current->vblank)
		current->vblank(current_fps);
}
