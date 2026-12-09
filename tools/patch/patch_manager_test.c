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
u64 sh4_sched_now64(void) { return 0; }
/* the machine's memory: a Dreamcast's, or with Expansion RAM a NAOMI's */
unsigned RAM_SIZE = 16u * 1024u * 1024u, VRAM_SIZE = 8u * 1024u * 1024u;
/* video and sound memory (none here but jgr_test's) */
VArray2 vram, aica_ram;

/* The pages the recompiler is told a hook writes under running code */
#define PAGES (MEM_SIZE / 4096)
static u8 host_pages[PAGES];
static void host_page(u32 a) { host_pages[(a - 0x8C000000) % MEM_SIZE / 4096] = 1; }
static void host_tell(void) { memset(host_pages, 0, sizeof(host_pages)); pdc_patch_manager_hooked(host_page); }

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

/* Words of each title's program, as its ready() looks for them: the
 * game's program loaded */
static const struct { const char *product; u32 address, word; } program[] =
{
	{ "MK-51058", 0x8C014340u, 0x400BD00Eu }, { "MK-51058", 0x8C0D9378u, 0x6002D00Fu },
	{ "MK-51058", 0x8C28D66Cu, 0x00027FFCu }, { "MK-51058", 0x8C2336C0u, 0x67466346u },
	{ "MK-51058", 0x8C2337B8u, 0xFFCBFFDBu }, { "MK-51058", 0x8C232150u, 0x63632F86u },
	{ "MK-51058", 0x8C235DFCu, 0x03836746u }, { "MK-51058", 0x8C235D20u, 0x6E732FD6u },
	{ "MK-51058", 0x8C2956E4u, 0xFFCBFFDBu }, { "MK-51058", 0x8C2944ECu, 0x2FC62FD6u },
	{ "MK-51058", 0x8C294370u, 0x2FA62FB6u },
	{ "MK-51058", 0x8C232D64u, 0xFFDBFFEBu }, { "MK-51058", 0x8C232F88u, 0x2FB62FC6u },
	{ "MK-51058", 0x8C2335D8u, 0x67466346u }, { "MK-51058", 0x8C233938u, 0x67466346u },
	{ "T1401N", 0x8C03A9A0u, 0x8B114615u }, { "T1401N", 0x8C070460u, 0x64F2DE2Fu },
	{ "T1401N", 0x8C08D8F0u, 0xF129F029u }, { "T1401N", 0x8C0203B0u, 0x430B6503u },
	{ "T1401N", 0x8C1366DCu, 0x43480000u }, { "T1401N", 0x8C13C744u, 0x44F06277u },
	{ "T1401N", 0x8C031440u, 0xDB31DA30u }, { "T1401N", 0x8C031510u, 0x8C24A494u },
	{ "T1401N", 0x8C2247F8u, 0x6232D321u }, { "T1401N", 0x8C229F8Cu, 0xD212890Bu },
	{ "T1401N", 0x8C0EE770u, 0x2FB62FA6u }, { "T1401N", 0x8C03C924u, 0x65526755u },
	{ "T1401N", 0x8C03C99Cu, 0xF609F509u }, { "T1401N", 0x8C03C9F0u, 0x4615E71Fu },
	{ "T1401N", 0x8C03CAA0u, 0x2FB62FA6u }, { "T1401N", 0x8C03CC1Cu, 0x2F962F86u },
	{ "T1401N", 0x8C046D20u, 0x2FB62FC6u },
	{ "T38706M", 0x8C011270u, 0xD32C2242u }, { "T38706M", 0x8C037080u, 0x2FD62FE6u },
	{ "T38706M", 0x8C0370B0u, 0x61F28B13u }, { "T38706M", 0x8C056CC0u, 0x8C066160u },
	{ "T38706M", 0x8C066B84u, 0x4F22D058u }, { "T38706M", 0x8C064BA0u, 0x8C0645E8u },
	{ "T38706M", 0x8C06700Cu, 0x8C040EF0u },
	{ "T38706M", 0x8C018F20u, 0xFFDBFFEBu }, { "T38706M", 0x8C019110u, 0x61F6F3F9u },
	{ "T38706M", 0x8C019700u, 0x63632F86u }, { "T38706M", 0x8C01B504u, 0x2FB62FA6u },
	{ "T38706M", 0x8C019894u, 0x67466346u }, { "T38706M", 0x8C019B64u, 0xFFCBFFDBu },
	{ "T38706M", 0x8C01BE9Cu, 0xFFCBFFDBu },
	{ "MK-51035", 0x8C1583F8u, 0x6232D321u }, { "MK-51035", 0x8C158438u, 0x6232D311u },
	{ "MK-51035", 0x8C156C30u, 0x0009000Bu }, { "MK-51035", 0x8C1566D8u, 0x22127210u },
	{ "MK-51049", 0x8C0FE598u, 0x6232D321u }, { "MK-51049", 0x8C0FE5B8u, 0x6232D318u },
	{ "MK-51049", 0x8C0ECB50u, 0x0009000Bu }, { "MK-51049", 0x8C0FE440u, 0x2FD62FE6u },
	{ "MK-51049", 0x8C0FBB6Cu, 0x67466346u }, { "MK-51049", 0x8C0FC098u, 0xFFCBFFDBu },
	{ "MK-51049", 0x8C0FC158u, 0x67466346u }, { "MK-51049", 0x8C0FBD24u, 0x67466346u },
	{ "MK-51049", 0x8C0FB8B4u, 0x63632F86u }, { "MK-51049", 0x8C0FB16Cu, 0xFFDBFFEBu },
	{ "MK-51049", 0x8C0FB390u, 0x2FB62FC6u }, { "MK-51049", 0x8C0F9CD0u, 0xFFCBFFDBu },
	{ "T3601N", 0x8C12F996u, 0x890D2338u }, { "T3601N", 0x8C12F99Cu, 0x63F2E407u },
	{ "T3601N", 0x8C12D2C0u, 0x7FF84F22u }, { "T3601N", 0x8C12BE60u, 0x0009000Bu }
};

/* @title's program in memory; how many of its words there are */
static size_t loaded(const pdc_patch_title_t *title)
{
	size_t i, n = 0;

	for (i = 0; i < sizeof(program) / sizeof(program[0]); i++)
		if (!strcmp(program[i].product, title->product))
		{
			_vmem_WriteMem32(program[i].address, program[i].word);
			n++;
		}
	return n;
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
		loaded(title);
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
			loaded(title);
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

/* The rest of Code Optimizations (a title's routines sent to its trap):
 * on with FPS Unlock, with Code Optimizations and with both, written
 * once; the game's own words with neither; no place of FPS Unlock's, the
 * idle loops' or a drawing table's; and none of its pages told to the
 * recompiler as one a hook writes in (pdc_patch_manager_hooked()). */
static void code_check(const pdc_patch_title_t *title)
{
	static const unsigned rates[4] = { 0, 60, 90, 120 };
	const pdc_patch_write_t *on, *off, *other[4];
	size_t on_n = 0, off_n = 0, other_n[4], i, j, k;
	unsigned r, code;

	if (!title->code)
		return;
	CHECK(title->option_code != NULL && title->trap != NULL);
	on  = title->code(1, &on_n);
	off = title->code(0, &off_n);
	CHECK(on && off && on_n == off_n && on_n > 0);
	other[0] = title->fps_unlock(120, &other_n[0]);
	other[1] = title->fps_unlock(0, &other_n[1]);
	other[2] = title->idle_loops ? title->idle_loops(1, &other_n[2]) : NULL;
	other[3] = title->wide ? title->wide(PDC_PATCH_WIDE_32_9, &other_n[3]) : NULL;
	for (i = 0; on && off && i < on_n; i++)
	{
		CHECK(listed(off, off_n, &on[i]));
		for (k = 0; k < 4; k++)
			for (j = 0; other[k] && j < other_n[k]; j++)
				CHECK(other[k][j].address + other[k][j].bits / 8 <= on[i].address
						|| on[i].address + on[i].bits / 8 <= other[k][j].address);
	}
	for (r = 0; r < 4; r++)
		for (code = 0; code < 2; code++)
		{
			const unsigned got = (disc(title->product, title->version),
					pdc_patch_manager_start(rates[r], (int)code));
			const int want = got != 0 || code != 0;
			const pdc_patch_write_t *now = want ? on : off;

			CHECK(pdc_patch_manager_code() == want);
			host_tell();
			for (i = 0; i < on_n; i++)
				CHECK(!host_pages[(on[i].address - 0x8C000000) % MEM_SIZE / 4096]
						|| (other[2] && listed(other[2], other_n[2], &on[i])));
			if (title->vblank && got)
				continue;
			memset(mem, 0xA5, MEM_SIZE);
			loaded(title);
			pdc_patch_manager_vblank();
			for (i = 0; i < on_n; i++)
				CHECK(word(&now[i]) == (now[i].bits == 32 ? now[i].value
							: now[i].bits == 16 ? (u16)now[i].value : (u8)now[i].value));
			writes_made = 0;
			pdc_patch_manager_vblank();
			CHECK(writes_made == 0);
			/* (a state loaded: written at once) */
			_vmem_WriteMem16(on[0].address & ~1u, 0);
			CHECK(pdc_patch_manager_loaded());
			CHECK(word(&now[0]) == (now[0].bits == 32 ? now[0].value
						: now[0].bits == 16 ? (u16)now[0].value : (u8)now[0].value));
		}
	pdc_patch_manager_start(0, 0);
}

/* A title whose hook is called from its own code in the game (the port,
 * the trap) has the recompiler told every page its tables in force write,
 * and no other; with the option off, and for a title with no such hook,
 * none is told. (A block of such a page compiled as read-only took a word
 * the hook writes for a constant.) */
static void hooked_check(const pdc_patch_title_t *title)
{
	static const unsigned rates[] = { 0, 60, 90, 120 };
	static u8 want[PAGES];
	size_t r, i, count;

	for (r = 0; r < sizeof(rates) / sizeof(rates[0]); r++)
	{
		const pdc_patch_write_t *list;
		unsigned fps;

		disc(title->product, title->version);
		fps = pdc_patch_manager_start(rates[r], 0);
		host_tell();
		memset(want, 0, sizeof(want));
		if (fps && (title->call || title->trap))
		{
			list = title->fps_unlock(fps, &count);
			for (i = 0; list && i < count; i++)
				want[(list[i].address - 0x8C000000) % MEM_SIZE / 4096] = 1;
			list = title->idle_loops ? title->idle_loops(1, &count) : NULL;
			for (i = 0; list && i < count; i++)
				want[(list[i].address - 0x8C000000) % MEM_SIZE / 4096] = 1;
		}
		CHECK(memcmp(want, host_pages, sizeof(want)) == 0);
	}
}

/* The tests' own title: a rate and a speed for a disc that is no
 * title's, and with its hook a word written and a call. */
/* A title's Graphics Enhancements and Widescreen: each value's table
 * writes the places OFF's does, none of them FPS Unlock's or the idle
 * loops', and past the last value there is none; the Widescreen in force
 * is the value asked for, with an option for it */
static void drawing_check(const pdc_patch_title_t *title)
{
	const pdc_patch_write_t *(*table[2])(unsigned value, size_t *count);
	const pdc_patch_write_t *fps, *idle = NULL;
	size_t fps_n = 0, idle_n = 0, s;

	table[0] = title->gfx;
	table[1] = title->wide;
	CHECK(!title->gfx == !title->option_gfx);
	CHECK(!title->wide == !title->option_wide);
	fps = title->fps_unlock(120, &fps_n);
	if (title->idle_loops)
		idle = title->idle_loops(1, &idle_n);
	for (s = 0; s < 2; s++)
	{
		const pdc_patch_write_t *off, *t;
		size_t off_n = 0, n = 0, i;
		unsigned v;

		if (!table[s])
			continue;
		off = table[s](0, &off_n);
		CHECK(off && off_n > 0);
		for (v = 1; (t = table[s](v, &n)) != NULL; v++)
		{
			CHECK(n == off_n);
			for (i = 0; i < n && i < off_n; i++)
				CHECK(t[i].address == off[i].address && t[i].bits == off[i].bits);
		}
		CHECK(v >= 2 && n == 0);
		if (s == 1)
			CHECK(v - 1 == PDC_PATCH_WIDE_32_9);
		for (i = 0; off && i < off_n; i++)
		{
			size_t k;

			for (k = 0; k < fps_n; k++)
				CHECK(fps[k].address != off[i].address);
			for (k = 0; k < idle_n; k++)
				CHECK((idle[k].address & ~3u) != (off[i].address & ~3u));
		}
	}
	if (title->wide)
	{
		disc(title->product, title->version);
		pdc_patch_manager_set_wide(PDC_PATCH_WIDE_21_9);
		pdc_patch_manager_start(0, 0);
		CHECK(pdc_patch_manager_wide() == PDC_PATCH_WIDE_21_9);
		pdc_patch_manager_set_wide(0);
		pdc_patch_manager_start(0, 0);
		CHECK(pdc_patch_manager_wide() == 0);
	}
	else
	{
		/* (asked for of a title that has none, there is none) */
		disc(title->product, title->version);
		pdc_patch_manager_set_wide(PDC_PATCH_WIDE_16_9);
		pdc_patch_manager_start(0, 0);
		CHECK(pdc_patch_manager_wide() == 0);
		pdc_patch_manager_set_wide(0);
	}
}

/* A title's Expansion RAM Enhancements: wanted (the machine made with a
 * NAOMI's memory) only for its title with the option on; its table in
 * force only on a machine with that memory, the game's own words
 * otherwise; on and off write the same places, none of another table's */
static void xram_check(const pdc_patch_title_t *title)
{
	const pdc_patch_write_t *on, *off, *t;
	size_t on_n = 0, off_n = 0, n = 0, i, k;
	unsigned v;

	CHECK(!title->xram == !title->option_xram);
	CHECK(!pdc_patch_manager_xram_wanted(title->product, strlen(title->product),
			title->version, strlen(title->version), 0));
	CHECK(!pdc_patch_manager_xram_wanted(title->product, strlen(title->product),
			"V9.999", 6, 1));
	CHECK(!pdc_patch_manager_xram_wanted(title->product, strlen(title->product),
			title->version, strlen(title->version), 1) == !title->xram);
	if (!title->xram)
	{
		disc(title->product, title->version);
		pdc_patch_manager_set_xram(1);
		RAM_SIZE  = PDC_PATCH_XRAM_RAM;
		VRAM_SIZE = PDC_PATCH_XRAM_VRAM;
		pdc_patch_manager_start(0, 0);
		CHECK(pdc_patch_manager_xram() == 0);
		pdc_patch_manager_set_xram(0);
		RAM_SIZE  = 16u * 1024u * 1024u;
		VRAM_SIZE = 8u * 1024u * 1024u;
		return;
	}
	off = title->xram(0, &off_n);
	on  = title->xram(1, &on_n);
	CHECK(off && on && on_n == off_n && on_n > 0);
	for (i = 0; on && off && i < on_n && i < off_n; i++)
		CHECK(on[i].address == off[i].address && on[i].bits == off[i].bits);
	/* (and the tests' own: on, as many places) */
	for (v = 2; (t = title->xram(v, &n)) != NULL && v < 8; v++)
		CHECK(n == on_n);
	CHECK(t == NULL && n == 0);
	{
		/* (no place of another table's) */
		const pdc_patch_write_t *others[6];
		size_t others_n[6], s;

		memset(others_n, 0, sizeof(others_n));
		others[0] = title->fps_unlock(120, &others_n[0]);
		others[1] = title->idle_loops ? title->idle_loops(1, &others_n[1]) : NULL;
		others[2] = title->gfx ? title->gfx(1, &others_n[2]) : NULL;
		others[3] = title->wide ? title->wide(PDC_PATCH_WIDE_32_9, &others_n[3]) : NULL;
		others[4] = title->gfx ? title->gfx(2, &others_n[4]) : NULL;
		others[5] = title->wide ? title->wide(PDC_PATCH_WIDE_16_9, &others_n[5]) : NULL;
		for (s = 0; s < 6; s++)
			for (k = 0; others[s] && k < others_n[s]; k++)
				for (i = 0; i < on_n; i++)
					CHECK((others[s][k].address & ~3u) != (on[i].address & ~3u));
	}
	/* a Dreamcast's memory: the game's own words, whatever is asked */
	disc(title->product, title->version);
	pdc_patch_manager_set_xram(1);
	pdc_patch_manager_start(0, 0);
	CHECK(pdc_patch_manager_xram() == 0);
	loaded(title);
	pdc_patch_manager_vblank();
	for (i = 0; i < off_n; i++)
		CHECK(word(&off[i]) == off[i].value);
	/* a NAOMI's: its own, and only while asked */
	RAM_SIZE  = PDC_PATCH_XRAM_RAM;
	VRAM_SIZE = PDC_PATCH_XRAM_VRAM;
	pdc_patch_manager_start(0, 0);
	CHECK(pdc_patch_manager_xram() == 1);
	pdc_patch_manager_vblank();
	for (i = 0; i < on_n; i++)
		CHECK(word(&on[i]) == on[i].value);
	/* (a state loaded: written at once, as the drawing tables are) */
	for (i = 0; i < on_n; i++)
		_vmem_WriteMem32(on[i].address & ~3u, 0);
	CHECK(pdc_patch_manager_loaded());
	for (i = 0; i < on_n; i++)
		CHECK(word(&on[i]) == on[i].value);
	pdc_patch_manager_set_xram(0);
	pdc_patch_manager_start(0, 0);
	CHECK(pdc_patch_manager_xram() == 0);
	pdc_patch_manager_vblank();
	for (i = 0; i < off_n; i++)
		CHECK(word(&off[i]) == off[i].value);
	RAM_SIZE  = 16u * 1024u * 1024u;
	VRAM_SIZE = 8u * 1024u * 1024u;
}

/* Before the game's program is loaded (the BIOS starting, a film the
 * disc plays first), the memory is not the game's: no table of a title
 * is written, at any setting of any of its options (the game's own words
 * included), and its vertical blank's hook does nothing; once the program
 * is there, the tables are written. Every title has ready() to say so. */
static void before_program(const pdc_patch_title_t *title)
{
	static const unsigned rates[4] = { 0, 60, 90, 120 };
	unsigned r, code, gfx, wide;
	size_t i;

	CHECK(title->ready != NULL);
	CHECK(loaded(title) >= 3);
	disc(title->product, title->version);
	/* (on a machine with Expansion RAM, and its table on) */
	RAM_SIZE  = PDC_PATCH_XRAM_RAM;
	VRAM_SIZE = PDC_PATCH_XRAM_VRAM;
	pdc_patch_manager_set_xram(1);
	for (r = 0; r < 4; r++)
		for (code = 0; code < 2; code++)
			for (gfx = 0; gfx < 2; gfx++)
				for (wide = 0; wide < 2; wide++)
				{
					pdc_patch_manager_set_gfx(gfx);
					pdc_patch_manager_set_wide(wide ? PDC_PATCH_WIDE_32_9 : 0);
					pdc_patch_manager_start(rates[r], (int)code);
					memset(mem, 0xA5, MEM_SIZE);
					writes_made = 0;
					pdc_patch_manager_vblank();
					pdc_patch_manager_vblank();
					CHECK(!pdc_patch_manager_loaded());
					pdc_patch_manager_settle();
					CHECK(writes_made == 0);
					for (i = 0; i < MEM_SIZE; i++)
						if (mem[i] != 0xA5)
							break;
					CHECK(i == MEM_SIZE);
					/* the program there: the tables are */
					loaded(title);
					writes_made = 0;
					pdc_patch_manager_vblank();
					CHECK(writes_made > 0);
				}
	pdc_patch_manager_set_gfx(0);
	pdc_patch_manager_set_wide(0);
	pdc_patch_manager_set_xram(0);
	RAM_SIZE  = 16u * 1024u * 1024u;
	VRAM_SIZE = 8u * 1024u * 1024u;
	pdc_patch_manager_start(0, 0);
}

static void test_title_check(void)
{
	size_t i;
	unsigned pages = 0;

	disc("T0000X", "V1.000");
	memset(mem, 0, MEM_SIZE);
	CHECK(pdc_patch_manager_start_test(90, 150, 0) == 90);
	CHECK(pdc_patch_manager_current() == NULL);
	CHECK(hz_set == 90 && percent_set == 150);
	pdc_patch_manager_vblank();
	pdc_patch_manager_call(0x8C010030u);
	for (i = 0; i < MEM_SIZE; i++)
		if (mem[i] != 0)
			break;
	CHECK(i == MEM_SIZE);
	host_tell();
	for (i = 0; i < PAGES; i++)
		pages += host_pages[i];
	CHECK(pages == 0);

	CHECK(pdc_patch_manager_start_test(120, 200, 1) == 120);
	CHECK(pdc_patch_manager_current() == NULL);
	CHECK(hz_set == 120 && percent_set == 200);
	host_tell();
	for (i = 0, pages = 0; i < PAGES; i++)
		pages += host_pages[i];
	CHECK(pages == 1 && host_pages[0x10]);
	pdc_patch_manager_vblank();
	CHECK(_vmem_ReadMem32(0x8C010FFCu) == 0x00090009u);
	pdc_patch_manager_call(0x8C010030u);
	pdc_patch_manager_call(0x8C010030u);
	CHECK(_vmem_ReadMem32(0x8C010030u) == 2);
	/* (what is no word of main memory is no call) */
	pdc_patch_manager_call(1);
	pdc_patch_manager_call(0x8C010031u);
	CHECK(_vmem_ReadMem32(0x8C010030u) == 2);
	/* (below the SH4's own speed there is nothing) */
	pdc_patch_manager_start_test(60, 50, 0);
	CHECK(percent_set == 100);
	CHECK(pdc_patch_manager_start(0, 0) == 0);
	host_tell();
	for (i = 0, pages = 0; i < PAGES; i++)
		pages += host_pages[i];
	CHECK(pages == 0);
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
	CHECK(pdc_patch_manager_wide_value("16:9") == PDC_PATCH_WIDE_16_9);
	CHECK(pdc_patch_manager_wide_value("21:9") == PDC_PATCH_WIDE_21_9);
	CHECK(pdc_patch_manager_wide_value("32:9") == PDC_PATCH_WIDE_32_9);
	CHECK(pdc_patch_manager_wide_value("disabled") == 0 && pdc_patch_manager_wide_value(NULL) == 0);

	CHECK(pdc_patch_manager_titles() >= 1);
	CHECK(pdc_patch_manager_title(pdc_patch_manager_titles()) == NULL);
	for (i = 0; i < pdc_patch_manager_titles(); i++)
	{
		const pdc_patch_title_t *title = pdc_patch_manager_title(i);
		size_t j;

		CHECK(title && title->product && title->version && (title->option || title->option_code));
		CHECK(title->fps_unlock && title->cpu_percent);
		/* (a title that changes the game's memory between two vertical
		 * blanks puts it back before a state is saved, and forgets what
		 * it kept when one is loaded) */
		if (title->vblank || title->call || title->trap)
			CHECK(title->settle && title->loaded);
		for (j = 0; j < i && title->option; j++)
			CHECK(!pdc_patch_manager_title(j)->option
					|| strcmp(pdc_patch_manager_title(j)->option, title->option) != 0);
		/* (Code Optimizations alone: no rate) */
		if (!title->option)
		{
			size_t n = 1;
			CHECK(title->fps_unlock(60, &n) == NULL && n == 0 && title->fps_unlock(120, &n) == NULL && n == 0);
		}
		title_check(title);
		idle_check(title);
		code_check(title);
		hooked_check(title);
		drawing_check(title);
		xram_check(title);
		before_program(title);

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
	test_title_check();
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
