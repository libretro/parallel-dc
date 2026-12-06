/* The Patch Manager (core/patch/), by itself: which disc is which title,
 * the rates an option's values give, the vertical blank's rate and the
 * SH4's speed a title's FPS Unlock sets, what is written at a vertical
 * blank at each rate, and that with the option off every place of the
 * program a rate writes has the game's own word put back
 * (sh tools/patch/patch_manager_run.sh). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "patch/patch_manager.h"
#include "reios/reios.h"
#include "hw/mem/_vmem.h"
#include "hw/pvr/spg.h"
#include "hw/sh4/sh4_sched.h"

ip_meta_t ip_meta;

/* Main memory, at 0x8C000000 */
#define MEM_SIZE (16 * 1024 * 1024)
static u8 *mem;
static u8 *at(u32 a) { return &mem[(a - 0x8C000000) % MEM_SIZE]; }
u8 DYNACALL _vmem_ReadMem8(u32 a) { return *at(a); }
u16 DYNACALL _vmem_ReadMem16(u32 a) { u16 v; memcpy(&v, at(a), 2); return v; }
u32 DYNACALL _vmem_ReadMem32(u32 a) { u32 v; memcpy(&v, at(a), 4); return v; }
static unsigned writes_made;
void DYNACALL _vmem_WriteMem8(u32 a, u8 v) { *at(a) = v; writes_made++; }
void DYNACALL _vmem_WriteMem16(u32 a, u16 v) { memcpy(at(a), &v, 2); writes_made++; }
void DYNACALL _vmem_WriteMem32(u32 a, u32 v) { memcpy(at(a), &v, 4); writes_made++; }
u8 *GetMemPtr(u32 a, u32 size) { (void)size; return at(a); }

static u32 hz_set, percent_set;
void spg_set_unlock_hz(u32 hz) { hz_set = hz; }
void sh4_set_cycle_percent(u32 percent) { percent_set = percent; }

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void disc(const char *product, const char *version)
{
	memset(&ip_meta, ' ', sizeof(ip_meta));
	memcpy(ip_meta.product_number, product, strlen(product));
	memcpy(ip_meta.product_version, version, strlen(version));
}

static u32 word(const pdc_patch_write_t *w)
{
	return w->bits == 32 ? _vmem_ReadMem32(w->address)
		: w->bits == 16 ? _vmem_ReadMem16(w->address) : _vmem_ReadMem8(w->address);
}

/* @address, @bits is one of @list's */
static int listed(const pdc_patch_write_t *list, size_t count, const pdc_patch_write_t *w)
{
	size_t i;

	for (i = 0; i < count; i++)
		if (list[i].address == w->address && list[i].bits == w->bits)
			return 1;
	return 0;
}

static void title_check(const pdc_patch_title_t *title)
{
	static const unsigned rates[3] = { 60, 90, 120 };
	const pdc_patch_write_t *off, *on;
	size_t off_count = 0, on_count = 0, i, j;
	unsigned r;

	disc(title->product, title->version);
	CHECK(pdc_patch_manager_find(ip_meta.product_number, sizeof(ip_meta.product_number),
				ip_meta.product_version, sizeof(ip_meta.product_version)) == title);
	off = title->fps_unlock(0, &off_count);
	CHECK(off != NULL || off_count == 0);
	/* (no rate for anything else) */
	on = title->fps_unlock(75, &on_count);
	CHECK(on == NULL && on_count == 0);

	for (r = 0; r < 3; r++)
	{
		on_count = 0;
		on = title->fps_unlock(rates[r], &on_count);
		if (!on && !title->vblank)
		{
			/* a rate the title has nothing for: the game's own */
			CHECK(on_count == 0);
			CHECK(pdc_patch_manager_start(rates[r], 0) == 0);
			CHECK(hz_set == 0 && percent_set == 100);
			continue;
		}
		CHECK(title->cpu_percent(rates[r]) >= 100);
		for (i = 0; i < on_count; i++)
		{
			CHECK(on[i].bits == 8 || on[i].bits == 16 || on[i].bits == 32);
			CHECK(on[i].address >= 0x8C000000 && on[i].address + on[i].bits / 8 <= 0x8D000000);
			CHECK((on[i].address & (on[i].bits / 8 - 1)) == 0);
			/* (no place written twice) */
			for (j = 0; j < i; j++)
				CHECK(on[j].address + on[j].bits / 8 <= on[i].address
						|| on[i].address + on[i].bits / 8 <= on[j].address);
			/* (what a rate writes, off puts back) */
			CHECK(listed(off, off_count, &on[i]));
		}
		for (i = 0; i < off_count; i++)
			CHECK(listed(on, on_count, &off[i]));

		/* the option on: the rate, the speed, the words */
		memset(mem, 0xA5, MEM_SIZE);
		CHECK(pdc_patch_manager_start(rates[r], 0) == rates[r]);
		CHECK(hz_set == rates[r]);
		CHECK(percent_set == title->cpu_percent(rates[r]));
		if (!title->vblank)
		{
			pdc_patch_manager_vblank();
			for (i = 0; i < on_count; i++)
				CHECK(word(&on[i]) == (on[i].bits == 32 ? on[i].value
							: on[i].bits == 16 ? (u16)on[i].value : (u8)on[i].value));
			/* a state loaded with the option off: the game's own again */
			CHECK(pdc_patch_manager_start(0, 0) == 0);
			CHECK(hz_set == 0 && percent_set == 100);
			pdc_patch_manager_vblank();
			for (i = 0; i < off_count; i++)
				CHECK(word(&off[i]) == (off[i].bits == 32 ? off[i].value
							: off[i].bits == 16 ? (u16)off[i].value : (u8)off[i].value));
		}
	}
}

/* The idle loops: on with FPS Unlock, with Code Optimizations and with
 * both, written once; the game's own words with neither; and no place
 * of theirs in a rate's table. */
static void idle_check(const pdc_patch_title_t *title)
{
	static const unsigned rates[4] = { 0, 60, 90, 120 };
	const pdc_patch_write_t *on, *off, *fps;
	size_t on_count = 0, off_count = 0, fps_count, i, j;
	unsigned r, code;

	CHECK((title->idle_loops != NULL) || (title->option_code == NULL));
	if (!title->idle_loops)
		return;
	on  = title->idle_loops(1, &on_count);
	off = title->idle_loops(0, &off_count);
	CHECK(on && off && on_count == off_count && on_count > 0);
	for (i = 0; on && off && i < on_count && i < off_count; i++)
	{
		CHECK(listed(off, off_count, &on[i]));
		for (j = 0; j < i; j++)
			CHECK(on[j].address + on[j].bits / 8 <= on[i].address
					|| on[i].address + on[i].bits / 8 <= on[j].address);
	}
	disc(title->product, title->version);
	for (r = 0; r < 4; r++)
	{
		fps_count = 0;
		fps = title->fps_unlock(rates[r], &fps_count);
		for (i = 0; fps && i < fps_count; i++)
			for (j = 0; j < on_count; j++)
				CHECK(fps[i].address + fps[i].bits / 8 <= on[j].address
						|| on[j].address + on[j].bits / 8 <= fps[i].address);
		for (code = 0; code < 2; code++)
		{
			const unsigned got = pdc_patch_manager_start(rates[r], (int)code);
			const int want = got != 0 || code != 0;
			const pdc_patch_write_t *now = want ? on : off;

			CHECK(pdc_patch_manager_idle_loops() == want);
			if (title->vblank && got)
				continue;
			memset(mem, 0xA5, MEM_SIZE);
			pdc_patch_manager_vblank();
			for (i = 0; i < on_count; i++)
				CHECK(word(&now[i]) == (now[i].bits == 32 ? now[i].value
							: now[i].bits == 16 ? (u16)now[i].value : (u8)now[i].value));
			/* (written once: a second vertical blank finds nothing to do) */
			writes_made = 0;
			pdc_patch_manager_vblank();
			CHECK(writes_made == 0);
		}
	}
}

int main(void)
{
	size_t i;

	mem = (u8 *)malloc(MEM_SIZE);
	if (!mem)
		return 1;

	CHECK(pdc_patch_manager_fps("60") == 60);
	CHECK(pdc_patch_manager_fps("90") == 90);
	CHECK(pdc_patch_manager_fps("120") == 120);
	CHECK(pdc_patch_manager_fps("disabled") == 0);
	CHECK(pdc_patch_manager_fps("30") == 0);
	CHECK(pdc_patch_manager_fps(NULL) == 0);

	CHECK(pdc_patch_manager_titles() >= 1);
	CHECK(pdc_patch_manager_title(pdc_patch_manager_titles()) == NULL);
	for (i = 0; i < pdc_patch_manager_titles(); i++)
	{
		const pdc_patch_title_t *title = pdc_patch_manager_title(i);
		size_t j;

		CHECK(title && title->product && title->version && title->option);
		CHECK(title->fps_unlock && title->cpu_percent);
		/* (a title that changes the game's memory between two vertical
		 * blanks puts it back before a state is saved, and forgets what
		 * it kept when one is loaded) */
		if (title->vblank || title->call || title->trap)
			CHECK(title->settle && title->loaded);
		for (j = 0; j < i; j++)
			CHECK(strcmp(pdc_patch_manager_title(j)->option, title->option) != 0);
		title_check(title);
		idle_check(title);

		/* another pressing of it is not it */
		disc(title->product, "V9.999");
		CHECK(pdc_patch_manager_start(120, 1) == 0);
		CHECK(pdc_patch_manager_current() == NULL);
		CHECK(hz_set == 0 && percent_set == 100);
	}

	/* a disc without patches */
	disc("T0000X", "V1.000");
	memset(mem, 0xA5, MEM_SIZE);
	CHECK(pdc_patch_manager_start(120, 1) == 0);
	CHECK(pdc_patch_manager_current() == NULL);
	pdc_patch_manager_vblank();
	for (i = 0; i < MEM_SIZE; i++)
		if (mem[i] != 0xA5)
			break;
	CHECK(i == MEM_SIZE);
	/* (a product number that only starts as a title's does) */
	CHECK(pdc_patch_manager_find("T1401NX   ", 10, "V1.000", 6) == NULL);

	free(mem);
	if (fails)
	{
		printf("patch_manager_test: %d FAILED\n", fails);
		return 1;
	}
	printf("patch_manager_test: ok\n");
	return 0;
}
