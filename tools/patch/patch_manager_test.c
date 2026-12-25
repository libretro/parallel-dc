/* The Patch Manager (core/patch/), by itself: which disc is which title,
 * the rates an option's values give, the vertical blank's rate and the
 * SH4's speed a title's FPS Unlock sets, what is written at a vertical
 * blank at each rate, and that with the option off every place of the
 * program a rate writes has the game's own word put back; and the list
 * of a disc's files, read from a disc made here, a real disc's and a
 * damaged one's, and a Fast I/O read's bytes and bounds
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
	{ "T1401N", 0x8C046D20u, 0x2FB62FC6u }, { "T1401N", 0x8C0AC9C0u, 0x2FC62FD6u },
	{ "T1401N", 0x8C039EE4u, 0x2FB62FC6u },
	{ "T38706M", 0x8C011270u, 0xD32C2242u }, { "T38706M", 0x8C037080u, 0x2FD62FE6u },
	{ "T38706M", 0x8C0370B0u, 0x61F28B13u }, { "T38706M", 0x8C056CC0u, 0x8C066160u },
	{ "T38706M", 0x8C066B84u, 0x4F22D058u }, { "T38706M", 0x8C064BA0u, 0x8C0645E8u },
	{ "T38706M", 0x8C06700Cu, 0x8C040EF0u },
	{ "T38706M", 0x8C018F20u, 0xFFDBFFEBu }, { "T38706M", 0x8C019110u, 0x61F6F3F9u },
	{ "T38706M", 0x8C019700u, 0x63632F86u }, { "T38706M", 0x8C01B504u, 0x2FB62FA6u },
	{ "T38706M", 0x8C019894u, 0x67466346u }, { "T38706M", 0x8C019B64u, 0xFFCBFFDBu },
	{ "T38706M", 0x8C01BE9Cu, 0xFFCBFFDBu }, { "T38706M", 0x8C04101Cu, 0x2FD6E31Fu },
	{ "MK-51035", 0x8C1583F8u, 0x6232D321u }, { "MK-51035", 0x8C158438u, 0x6232D311u },
	{ "MK-51035", 0x8C156C30u, 0x0009000Bu }, { "MK-51035", 0x8C1566D8u, 0x22127210u },
	{ "MK-51035", 0x8C15E03Cu, 0x63E2E0F6u }, { "MK-51035", 0x8C150E2Cu, 0x1EC20009u },
	{ "MK-51035", 0x8C02EDC0u, 0x2FB62FC6u }, { "MK-51035", 0x8C081204u, 0xA08F8B00u },
	{ "MK-51049", 0x8C0FE598u, 0x6232D321u }, { "MK-51049", 0x8C0FE5B8u, 0x6232D318u },
	{ "MK-51049", 0x8C0ECB50u, 0x0009000Bu }, { "MK-51049", 0x8C0FE440u, 0x2FD62FE6u },
	{ "MK-51049", 0x8C0FBB6Cu, 0x67466346u }, { "MK-51049", 0x8C0FC098u, 0xFFCBFFDBu },
	{ "MK-51049", 0x8C0FC158u, 0x67466346u }, { "MK-51049", 0x8C0FBD24u, 0x67466346u },
	{ "MK-51049", 0x8C0FB8B4u, 0x63632F86u }, { "MK-51049", 0x8C0FB16Cu, 0xFFDBFFEBu },
	{ "MK-51049", 0x8C0FB390u, 0x2FB62FC6u }, { "MK-51049", 0x8C0F9CD0u, 0xFFCBFFDBu },
	{ "T3601N", 0x8C12F996u, 0x890D2338u }, { "T3601N", 0x8C12F99Cu, 0x63F2E407u },
	{ "T3601N", 0x8C12D2C0u, 0x7FF84F22u }, { "T3601N", 0x8C12BE60u, 0x0009000Bu },
	{ "T3601N", 0x8C1168F0u, 0x63E2E0F6u }, { "T3601N", 0x8C114AC8u, 0x1EC20009u }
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

/* ---- The disc's files and a Fast I/O read (core/patch/patch_disc.c) ----
 *
 * A disc made here: an ISO9660 volume at a GD-ROM's high-density area,
 * its root of two sectors (so many records the first is full) with a
 * directory in it and one in that; a file's byte is a number of its
 * sector and place, so any read can be told right from wrong. */
#define IMG_VOLUME 45150u
#define IMG_END    60000u
#define IMG_ROOT   45200u            /* (sectors as the drive counts them) */
#define IMG_DIR    45210u
#define IMG_SUB    45211u
static const struct { const char *name; u32 fad, bytes; } img_root[] =
{
	{ "1ST_READ.BIN;1", 46000u, 5000u }, { "empty.dat;1", 46003u, 0u },
	{ "NOEXT.;1", 46003u, 2048u }, { "lower.txt;1", 46004u, 1u }
}, img_dir[] =
{
	{ "MUSIC.ADX;1", 47000u, 2048u * 40u }, { "STAGE.AFS;1", 47040u, 2048u * 100u + 7u },
	{ "LAST.BIN;1", 59990u, 2048u * 10u }
}, img_sub[] =
{
	{ "DEEP.BIN;1", 48000u, 4096u }
};
#define IMG_PAD 40u                  /* files that only fill the root's first sector */
static int img_damage;               /* 1 no volume, 2 a directory in itself, 3 records of nonsense */
static unsigned img_reads;

static u8 img_byte(u32 fad, u32 i)
{
	return (u8)(fad * 7u + i * 13u + (i >> 8));
}

static u32 img_record(u8 *r, const char *name, u32 fad, u32 bytes, int dir)
{
	const u32 n = name[0] > 1 ? (u32)strlen(name) : 1u, len = (33u + n + 1u) & ~1u, lba = fad - 150u;

	memset(r, 0, len);
	r[0] = (u8)len;
	r[2] = (u8)lba; r[3] = (u8)(lba >> 8); r[4] = (u8)(lba >> 16); r[5] = (u8)(lba >> 24);
	r[10] = (u8)bytes; r[11] = (u8)(bytes >> 8); r[12] = (u8)(bytes >> 16); r[13] = (u8)(bytes >> 24);
	r[25] = dir ? 2 : 0;
	r[32] = (u8)n;
	memcpy(r + 33, name, n);
	return len;
}

static int img_sector(void *from, u8 *to, u32 fad)
{
	u32 o = 0, i;
	char name[16];

	(void)from;
	img_reads++;
	memset(to, 0, 2048);
	if (fad == IMG_VOLUME + 16u)
	{
		if (img_damage == 1)
			return 1;
		to[0] = 1;
		memcpy(to + 1, "CD001", 5);
		img_record(to + 156, "\0", IMG_ROOT, 4096u, 1);
	}
	else if (fad == IMG_ROOT)
	{
		o += img_record(to + o, "\0", IMG_ROOT, 4096u, 1);
		o += img_record(to + o, "\1", IMG_ROOT, 4096u, 1);
		/* (the sector's end is left empty: the next record is in the next) */
		for (i = 0; i < IMG_PAD; i++)
		{
			sprintf(name, "PAD%02u.BIN;1", (unsigned)i);
			o += img_record(to + o, name, 50000u + i, 100u, 0);
		}
		if (img_damage == 3)
		{
			to[o] = 20;          /* shorter than a record is */
			to[o + 20] = 250;    /* longer than the sector has left */
		}
	}
	else if (fad == IMG_ROOT + 1u)
	{
		for (i = 0; i < sizeof(img_root) / sizeof(img_root[0]); i++)
			o += img_record(to + o, img_root[i].name, img_root[i].fad, img_root[i].bytes, 0);
		o += img_record(to + o, "GAME", IMG_DIR, 2048u, 1);
		if (img_damage == 2)
			o += img_record(to + o, "LOOP", IMG_ROOT, 4096u, 1);
	}
	else if (fad == IMG_DIR)
	{
		o += img_record(to + o, "\0", IMG_DIR, 2048u, 1);
		o += img_record(to + o, "\1", IMG_ROOT, 4096u, 1);
		for (i = 0; i < sizeof(img_dir) / sizeof(img_dir[0]); i++)
			o += img_record(to + o, img_dir[i].name, img_dir[i].fad, img_dir[i].bytes, 0);
		o += img_record(to + o, "SUB", IMG_SUB, 2048u, 1);
	}
	else if (fad == IMG_SUB)
	{
		o += img_record(to + o, "\0", IMG_SUB, 2048u, 1);
		o += img_record(to + o, "\1", IMG_DIR, 2048u, 1);
		o += img_record(to + o, img_sub[0].name, img_sub[0].fad, img_sub[0].bytes, 0);
	}
	else
		for (i = 0; i < 2048u; i++)
			to[i] = img_byte(fad, i);
	return 1;
}

/* (the drive's read, as a title's hooks have it) */
static int img_read(u8 *to, u32 fad, u32 n)
{
	u32 s;

	for (s = 0; s < n; s++)
		img_sector(NULL, to + s * 2048u, fad + s);
	return 1;
}

/* @bytes at @address are the disc's from byte @offset of sector @fad, and
 * the bytes before and after them are still @guard */
static int img_has(u32 address, u32 fad, u32 offset, u32 bytes, u8 guard)
{
	u32 i;

	for (i = 0; i < bytes; i++)
		if (*at(address + i) != img_byte(fad + (offset + i) / 2048u, (offset + i) % 2048u))
			return 0;
	for (i = 1; i <= 64; i++)
		if (*at(address - i) != guard || *at(address + bytes - 1 + i) != guard)
			return 0;
	return 1;
}

static void disc_check(void)
{
	const pdc_patch_file_t *f, *g;
	size_t i, n;
	unsigned reads;

	/* no disc: no list, and no Fast I/O whatever is wanted */
	pdc_patch_disc_closed();
	CHECK(pdc_patch_disc_files() == 0 && pdc_patch_disc_file(0) == NULL);
	CHECK(pdc_patch_disc_find("GAME/STAGE.AFS") == NULL && pdc_patch_disc_at(47040u) == NULL);
	pdc_patch_manager_set_fast_io(1);
	pdc_patch_manager_start_test(60, 100, 0);
	CHECK(pdc_patch_manager_fast_io() == 0 && !pdc_patch_fast_io());

	/* a real disc in a drive: none either, and nothing read of it */
	img_reads = 0;
	pdc_patch_disc_opened(img_sector, NULL, IMG_VOLUME, IMG_END, 1);
	CHECK(pdc_patch_disc_files() == 0 && img_reads == 0);
	pdc_patch_manager_start_test(60, 100, 0);
	CHECK(pdc_patch_manager_fast_io() == 0 && !pdc_patch_fast_io());

	/* an image: the directory walked once, every file and directory found */
	img_reads = 0;
	pdc_patch_disc_opened(img_sector, NULL, IMG_VOLUME, IMG_END, 0);
	n = pdc_patch_disc_files();
	CHECK(n == IMG_PAD + sizeof(img_root) / sizeof(img_root[0]) + sizeof(img_dir) / sizeof(img_dir[0]) + 1 + 2);
	CHECK(img_reads == 5);
	reads = img_reads;
	CHECK(pdc_patch_disc_file(n) == NULL);
	f = pdc_patch_disc_find("1ST_READ.BIN");
	CHECK(f && f->fad == 46000u && f->size == 5000u && !f->dir && f->parent == PDC_PATCH_FILE_ROOT);
	CHECK(f && !strcmp(f->name, "1ST_READ.BIN"));
	/* (in any case, with a slash before it; its version is not its name) */
	CHECK(pdc_patch_disc_find("/1st_read.bin") == f && pdc_patch_disc_find("1ST_READ.BIN;1") == NULL);
	CHECK(pdc_patch_disc_find("LOWER.TXT") && pdc_patch_disc_find("NOEXT") && pdc_patch_disc_find("PAD39.BIN"));
	g = pdc_patch_disc_find("GAME");
	CHECK(g && g->dir && g->fad == IMG_DIR);
	f = pdc_patch_disc_find("game/Stage.afs");
	CHECK(f && f->fad == 47040u && f->size == 2048u * 100u + 7u && pdc_patch_disc_file(f->parent) == g);
	f = pdc_patch_disc_find("GAME/SUB/DEEP.BIN");
	CHECK(f && f->fad == 48000u && f->size == 4096u);
	CHECK(!pdc_patch_disc_find("STAGE.AFS") && !pdc_patch_disc_find("GAME/DEEP.BIN")
			&& !pdc_patch_disc_find("GAME/STAGE.AFS/X") && !pdc_patch_disc_find("") && !pdc_patch_disc_find(NULL)
			&& !pdc_patch_disc_find("GAME/") && !pdc_patch_disc_find("NONE/STAGE.AFS"));
	/* the file a sector is in: its first, its last (a part of a sector),
	 * none past it, none in a directory or between files; an empty file
	 * has no sector */
	f = pdc_patch_disc_find("GAME/STAGE.AFS");
	CHECK(pdc_patch_disc_at(47040u) == f && pdc_patch_disc_at(47140u) == f && pdc_patch_disc_at(47141u) == NULL);
	CHECK(pdc_patch_disc_at(47039u) == pdc_patch_disc_find("GAME/MUSIC.ADX"));
	CHECK(pdc_patch_disc_at(46003u) == pdc_patch_disc_find("NOEXT") && pdc_patch_disc_at(46002u) == pdc_patch_disc_find("1ST_READ.BIN"));
	CHECK(pdc_patch_disc_at(IMG_DIR) == NULL && pdc_patch_disc_at(0) == NULL && pdc_patch_disc_at(0xFFFFFFFFu) == NULL);
	CHECK(pdc_patch_disc_at(59999u) == pdc_patch_disc_find("GAME/LAST.BIN") && pdc_patch_disc_at(60000u) == NULL);
	/* (every one of them findable by its place) */
	for (i = 0; i < n; i++)
	{
		f = pdc_patch_disc_file(i);
		CHECK(f->dir || !f->size || pdc_patch_disc_at(f->fad) == f);
	}
	/* (nothing more is read of the directory for any of it) */
	CHECK(img_reads == reads);

	/* A Fast I/O read. Not while the option is off, not without what
	 * reads the drive */
	pdc_patch_disc_read = img_read;
	memset(mem, 0xEE, MEM_SIZE);
	pdc_patch_manager_set_fast_io(0);
	pdc_patch_manager_start_test(60, 100, 0);
	CHECK(!pdc_patch_fast_io() && !pdc_patch_fast_io_read(0x8C100000u, 47040u, 0, 2048u));
	/* (a disc that is no title's has no Fast I/O) */
	disc("T0000X", "V1.000");
	pdc_patch_manager_set_fast_io(1);
	pdc_patch_manager_start(0, 0);
	CHECK(pdc_patch_manager_fast_io() == 0 && !pdc_patch_fast_io_read(0x8C100000u, 47040u, 0, 2048u));
	/* (the tests' own title has it, with nothing written) */
	pdc_patch_manager_start_test(60, 100, 0);
	CHECK(pdc_patch_manager_fast_io() == 1 && pdc_patch_fast_io());
	pdc_patch_disc_read = NULL;
	CHECK(!pdc_patch_fast_io_read(0x8C100000u, 47040u, 0, 2048u));
	pdc_patch_disc_read = img_read;
	for (i = 0; i < MEM_SIZE; i++)
		if (mem[i] != 0xEE)
			break;
	CHECK(i == MEM_SIZE);
	/* whole sectors, by any name of main memory; nothing beside them */
	CHECK(pdc_patch_fast_io_read(0x8C100000u, 47040u, 0, 2048u * 9u) && img_has(0x8C100000u, 47040u, 0, 2048u * 9u, 0xEE));
	CHECK(pdc_patch_fast_io_read(0x0C200000u, 47050u, 0, 2048u) && img_has(0x8C200000u, 47050u, 0, 2048u, 0xEE));
	CHECK(pdc_patch_fast_io_read(0xAC300000u, 47051u, 0, 4096u) && img_has(0x8C300000u, 47051u, 0, 4096u, 0xEE));
	/* from the middle of a sector, to the middle of one; less than a
	 * sector; an offset of sectors and more; one byte; across two files */
	CHECK(pdc_patch_fast_io_read(0x8C400001u, 47040u, 100u, 5000u) && img_has(0x8C400001u, 47040u, 100u, 5000u, 0xEE));
	CHECK(pdc_patch_fast_io_read(0x8C410000u, 47040u, 300u, 200u) && img_has(0x8C410000u, 47040u, 300u, 200u, 0xEE));
	CHECK(pdc_patch_fast_io_read(0x8C420000u, 47040u, 2048u * 3u + 2047u, 2050u)
			&& img_has(0x8C420000u, 47043u, 2047u, 2050u, 0xEE));
	CHECK(pdc_patch_fast_io_read(0x8C430000u, 47040u, 2047u, 1u) && img_has(0x8C430000u, 47040u, 2047u, 1u, 0xEE));
	CHECK(pdc_patch_fast_io_read(0x8C440000u, 47038u, 0, 2048u * 4u) && img_has(0x8C440000u, 47038u, 0, 2048u * 4u, 0xEE));
	/* no bytes: done, and nothing written */
	CHECK(pdc_patch_fast_io_read(0x8C450000u, 47040u, 0, 0) && *at(0x8C450000u) == 0xEE);
	/* the last sectors of the volume, and to the last bytes of memory */
	CHECK(pdc_patch_fast_io_read(0x8C460000u, 59998u, 0, 4096u) && img_has(0x8C460000u, 59998u, 0, 4096u, 0xEE));
	CHECK(pdc_patch_fast_io_read(0x8CFFF800u, 47040u, 0, 2048u));
	/* not past the volume's end, not before it, not to anything but main
	 * memory (past it, video memory, a register, the BIOS), not more than
	 * there is of it: nothing written, the read is the game's to make */
	memset(mem, 0xEE, MEM_SIZE);
	CHECK(!pdc_patch_fast_io_read(0x8C100000u, 59999u, 0, 4096u));
	CHECK(!pdc_patch_fast_io_read(0x8C100000u, 60000u, 0, 1u));
	CHECK(!pdc_patch_fast_io_read(0x8C100000u, 59999u, 2048u, 1u));
	CHECK(!pdc_patch_fast_io_read(0x8C100000u, 45149u, 0, 2048u));
	CHECK(!pdc_patch_fast_io_read(0x8C100000u, 0xFFFFFFF0u, 0, 2048u * 64u));
	CHECK(!pdc_patch_fast_io_read(0x8CFFF801u, 47040u, 0, 2048u));
	CHECK(!pdc_patch_fast_io_read(0x8D000000u, 47040u, 0, 2048u));
	CHECK(!pdc_patch_fast_io_read(0xA5000000u, 47040u, 0, 2048u));
	CHECK(!pdc_patch_fast_io_read(0xFF000000u, 47040u, 0, 2048u));
	CHECK(!pdc_patch_fast_io_read(0x80000000u, 47040u, 0, 2048u));
	CHECK(!pdc_patch_fast_io_read(0x8C000000u, 47040u, 0, 0xFFFFFFFFu));
	CHECK(!pdc_patch_fast_io_read(0x8C000000u, 47040u, 0xFFFFFFFFu, 0xFFFFFFFFu));
	for (i = 0; i < MEM_SIZE; i++)
		if (mem[i] != 0xEE)
			break;
	CHECK(i == MEM_SIZE);

	/* another disc put in while the game runs is another disc: a real
	 * one, and every read is the drive's; an image again, and none is */
	pdc_patch_disc_opened(img_sector, NULL, IMG_VOLUME, IMG_END, 1);
	CHECK(pdc_patch_manager_fast_io() == 1 && !pdc_patch_fast_io());
	CHECK(!pdc_patch_fast_io_read(0x8C100000u, 47040u, 0, 2048u) && *at(0x8C100000u) == 0xEE);
	pdc_patch_disc_opened(img_sector, NULL, IMG_VOLUME, IMG_END, 0);
	CHECK(pdc_patch_fast_io() && pdc_patch_fast_io_read(0x8C100000u, 47040u, 0, 2048u));
	pdc_patch_disc_closed();
	CHECK(!pdc_patch_fast_io() && !pdc_patch_fast_io_read(0x8C100000u, 47040u, 0, 2048u));

	/* A disc with no volume there has no list; one whose directory is in
	 * itself, or whose records are nonsense, is read to an end */
	img_damage = 1;
	pdc_patch_disc_opened(img_sector, NULL, IMG_VOLUME, IMG_END, 0);
	CHECK(pdc_patch_disc_files() == 0);
	img_damage = 2;
	img_reads  = 0;
	pdc_patch_disc_opened(img_sector, NULL, IMG_VOLUME, IMG_END, 0);
	CHECK(pdc_patch_disc_files() != 0 && pdc_patch_disc_files() <= 8192 && img_reads <= 2048 + 1);
	CHECK(pdc_patch_disc_find("LOOP/LOOP/GAME/STAGE.AFS") != NULL);
	img_damage = 3;
	pdc_patch_disc_opened(img_sector, NULL, IMG_VOLUME, IMG_END, 0);
	CHECK(pdc_patch_disc_find("PAD39.BIN") && pdc_patch_disc_find("GAME/STAGE.AFS"));
	img_damage = 0;
	/* (a volume that ends before its directory, or has no room for one) */
	pdc_patch_disc_opened(img_sector, NULL, IMG_VOLUME, IMG_ROOT, 0);
	CHECK(pdc_patch_disc_files() == 0);
	pdc_patch_disc_opened(img_sector, NULL, IMG_VOLUME, IMG_VOLUME + 16u, 0);
	CHECK(pdc_patch_disc_files() == 0);
	pdc_patch_disc_opened(NULL, NULL, IMG_VOLUME, IMG_END, 0);
	CHECK(pdc_patch_disc_files() == 0);

	pdc_patch_disc_closed();
	pdc_patch_disc_read = NULL;
	pdc_patch_manager_set_fast_io(0);
	pdc_patch_manager_start(0, 0);
	memset(mem, 0, MEM_SIZE);
}

/* A title's Fast I/O Enhancements: its table in force only with the
 * option on and a disc whose files are known, the game's own words
 * otherwise; on and off write the same places, none of another table's */
static void fast_check(const pdc_patch_title_t *title)
{
	const pdc_patch_write_t *on, *off, *t;
	size_t on_n = 0, off_n = 0, n = 0, i, k;
	unsigned v;

	CHECK(!title->fast_io == !title->option_fast_io);
	disc(title->product, title->version);
	pdc_patch_disc_opened(img_sector, NULL, IMG_VOLUME, IMG_END, 0);
	pdc_patch_manager_set_fast_io(1);
	pdc_patch_manager_start(0, 0);
	CHECK((pdc_patch_manager_fast_io() != 0) == (title->fast_io != NULL));
	CHECK(pdc_patch_fast_io() == (title->fast_io != NULL));
	pdc_patch_disc_closed();
	CHECK(!pdc_patch_fast_io());
	pdc_patch_manager_start(0, 0);
	CHECK(pdc_patch_manager_fast_io() == 0);
	pdc_patch_manager_set_fast_io(0);
	pdc_patch_disc_opened(img_sector, NULL, IMG_VOLUME, IMG_END, 0);
	pdc_patch_manager_start(0, 0);
	CHECK(pdc_patch_manager_fast_io() == 0 && !pdc_patch_fast_io());
	if (!title->fast_io)
	{
		pdc_patch_disc_closed();
		return;
	}
	on  = title->fast_io(1, &on_n);
	off = title->fast_io(0, &off_n);
	CHECK(on && off && on_n == off_n);
	for (i = 0; on && off && i < on_n && i < off_n; i++)
	{
		CHECK(on[i].address == off[i].address && on[i].bits == off[i].bits);
		CHECK((on[i].address & 0xFF000000u) == 0x8C000000u);
		/* (no place of another table of the title's) */
		for (v = 0; v < 2; v++)
		{
			t = title->fps_unlock(v ? 120 : 0, &n);
			for (k = 0; t && k < n; k++)
				CHECK(t[k].address + (t[k].bits >> 3) <= on[i].address || on[i].address + (on[i].bits >> 3) <= t[k].address);
			t = title->idle_loops ? title->idle_loops((int)v, &n) : NULL;
			for (k = 0; t && k < n; k++)
				CHECK(t[k].address + (t[k].bits >> 3) <= on[i].address || on[i].address + (on[i].bits >> 3) <= t[k].address);
			t = title->code ? title->code((int)v, &n) : NULL;
			for (k = 0; t && k < n; k++)
				CHECK(t[k].address + (t[k].bits >> 3) <= on[i].address || on[i].address + (on[i].bits >> 3) <= t[k].address);
			t = title->gfx ? title->gfx(v, &n) : NULL;
			for (k = 0; t && k < n; k++)
				CHECK(t[k].address + (t[k].bits >> 3) <= on[i].address || on[i].address + (on[i].bits >> 3) <= t[k].address);
			t = title->wide ? title->wide(v, &n) : NULL;
			for (k = 0; t && k < n; k++)
				CHECK(t[k].address + (t[k].bits >> 3) <= on[i].address || on[i].address + (on[i].bits >> 3) <= t[k].address);
			t = title->xram ? title->xram(v, &n) : NULL;
			for (k = 0; t && k < n; k++)
				CHECK(t[k].address + (t[k].bits >> 3) <= on[i].address || on[i].address + (on[i].bits >> 3) <= t[k].address);
		}
	}
	/* in memory: the game's own words with the option off, its writes
	 * with it on, and the game's own again when a state made with it on
	 * is loaded with it off; nothing before the game's program is there */
	memset(mem, 0, MEM_SIZE);
	pdc_patch_manager_set_fast_io(1);
	pdc_patch_manager_start(0, 0);
	pdc_patch_manager_vblank();
	for (i = 0; i < MEM_SIZE; i++)
		if (mem[i])
			break;
	CHECK(i == MEM_SIZE || !title->ready);
	loaded(title);
	pdc_patch_manager_vblank();
	for (i = 0; i < on_n; i++)
		CHECK(word(&on[i]) == (on[i].bits == 32 ? on[i].value : on[i].value & ((1u << on[i].bits) - 1u)));
	pdc_patch_manager_set_fast_io(0);
	pdc_patch_manager_start(0, 0);
	pdc_patch_manager_loaded();
	for (i = 0; i < off_n; i++)
		CHECK(word(&off[i]) == (off[i].bits == 32 ? off[i].value : off[i].value & ((1u << off[i].bits) - 1u)));
	pdc_patch_disc_closed();
	memset(mem, 0, MEM_SIZE);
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
		fast_check(title);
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
	disc_check();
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
