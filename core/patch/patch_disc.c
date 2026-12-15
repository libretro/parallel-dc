/* The Patch Manager's view of the disc in the drive: its files, from its
 * own directory (ISO9660), read once when the disc is put in, and a
 * title's Fast I/O read, one copy from the image to the game's memory
 * (patch_manager.h). C89. */
#include <stdlib.h>
#include <string.h>

#include "patch_manager.h"
#include "hw/sh4/sh4_mem.h"

/* (a disc's directories are a few sectors; what is read of one that is
 * damaged, or made to be, stops here) */
#define DISC_FILES_MAX   8192u
#define DISC_SECTORS_MAX 2048u
#define DISC_PVD         16u
#define DISC_FAD0        150u

static pdc_patch_file_t *files;
static u16 *by_fad;
static size_t file_count, file_room;
static u32 disc_first, disc_end;
static int (*disc_reader)(void *from, u8 *to, u32 fad);
static void *disc_from;
/* a sector not wanted whole (a directory's, a read's first or last) */
static u8 disc_sector[2048];

static u32 le32(const u8 *p)
{
	return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
}

static int name_same(const char *a, const char *b, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++)
	{
		char x = a[i], y = b[i];

		if (x >= 'a' && x <= 'z')
			x = (char)(x - 'a' + 'A');
		if (y >= 'a' && y <= 'z')
			y = (char)(y - 'a' + 'A');
		if (x != y)
			return 0;
	}
	return 1;
}

void pdc_patch_disc_closed(void)
{
	free(files);
	free(by_fad);
	files      = NULL;
	by_fad     = NULL;
	file_count = 0;
	file_room  = 0;
	disc_first = 0;
	disc_end   = 0;
	disc_reader = NULL;
	disc_from   = NULL;
}

static pdc_patch_file_t *file_new(void)
{
	if (file_count >= DISC_FILES_MAX)
		return NULL;
	if (file_count == file_room)
	{
		const size_t room = file_room ? file_room * 2 : 256;
		pdc_patch_file_t *grown = (pdc_patch_file_t *)realloc(files, room * sizeof(*files));

		if (!grown)
			return NULL;
		files     = grown;
		file_room = room;
	}
	return &files[file_count++];
}

static int by_fad_cmp(const void *a, const void *b)
{
	const pdc_patch_file_t *x = &files[*(const u16 *)a], *y = &files[*(const u16 *)b];

	if (x->fad != y->fad)
		return x->fad < y->fad ? -1 : 1;
	return *(const u16 *)a < *(const u16 *)b ? -1 : 1;
}

/* A directory's records (its @bytes from sector @fad) added to the list,
 * each in directory @parent; how many sectors were read, 0 for a sector
 * that could not be */
static u32 dir_walk(int (*read)(void *from, u8 *to, u32 fad), void *from,
		u32 fad, u32 bytes, u16 parent, u32 budget)
{
	u32 s, sectors = (bytes + 2047u) / 2048u;

	if (sectors > budget)
		sectors = budget;
	for (s = 0; s < sectors; s++)
	{
		u32 at = 0;

		if (fad + s < disc_first || fad + s >= disc_end || !read(from, disc_sector, fad + s))
			return 0;
		while (at + 34u <= 2048u && disc_sector[at] >= 34u && at + disc_sector[at] <= 2048u)
		{
			const u8 *r = &disc_sector[at];
			u32 len = r[32], i;
			pdc_patch_file_t *f;

			at += r[0];
			if (len == 0 || 33u + len > r[0] || (len == 1 && r[33] <= 1))
				continue;
			f = file_new();
			if (!f)
				return s + 1;
			f->fad    = le32(r + 2) + DISC_FAD0;
			f->size   = le32(r + 10);
			f->parent = parent;
			f->dir    = (r[25] & 2) != 0;
			if (len > sizeof(f->name) - 1)
				len = sizeof(f->name) - 1;
			for (i = 0; i < len && r[33 + i] != ';'; i++)
			{
				const u8 c = r[33 + i];

				f->name[i] = (char)(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
			}
			/* ("NAME." is NAME) */
			if (i && f->name[i - 1] == '.')
				i--;
			memset(&f->name[i], 0, sizeof(f->name) - i);
		}
	}
	return sectors;
}

void pdc_patch_disc_opened(int (*read)(void *from, u8 *to, u32 fad), void *from,
		u32 volume_fad, u32 end_fad, int real)
{
	u32 budget = DISC_SECTORS_MAX, used;
	size_t i;

	pdc_patch_disc_closed();
	/* (a real disc in a drive: every read stays the emulated drive's) */
	if (real || !read || end_fad <= volume_fad + DISC_PVD)
		return;
	disc_first  = volume_fad;
	disc_end    = end_fad;
	disc_reader = read;
	disc_from   = from;
	if (!read(from, disc_sector, volume_fad + DISC_PVD)
			|| disc_sector[0] != 1 || memcmp(&disc_sector[1], "CD001", 5) != 0)
	{
		pdc_patch_disc_closed();
		return;
	}
	/* the root's record, then every directory found, in the order found */
	used = dir_walk(read, from, le32(&disc_sector[156 + 2]) + DISC_FAD0,
			le32(&disc_sector[156 + 10]), PDC_PATCH_FILE_ROOT, budget);
	budget -= used;
	for (i = 0; i < file_count && budget; i++)
		if (files[i].dir)
		{
			/* (the list may move as it grows) */
			const u32 fad = files[i].fad, size = files[i].size;

			budget -= dir_walk(read, from, fad, size, (u16)i, budget);
		}
	if (!file_count || !(by_fad = (u16 *)malloc(file_count * sizeof(*by_fad))))
	{
		pdc_patch_disc_closed();
		return;
	}
	for (i = 0; i < file_count; i++)
		by_fad[i] = (u16)i;
	qsort(by_fad, file_count, sizeof(*by_fad), by_fad_cmp);
}

size_t pdc_patch_disc_files(void)
{
	return file_count;
}

const pdc_patch_file_t *pdc_patch_disc_file(size_t index)
{
	return index < file_count ? &files[index] : NULL;
}

const pdc_patch_file_t *pdc_patch_disc_find(const char *path)
{
	u16 parent = PDC_PATCH_FILE_ROOT;
	size_t i;

	if (!path)
		return NULL;
	while (*path == '/')
		path++;
	for (;;)
	{
		const char *end = strchr(path, '/');
		const size_t len = end ? (size_t)(end - path) : strlen(path);

		for (i = 0; i < file_count; i++)
			if (files[i].parent == parent && strlen(files[i].name) == len
					&& name_same(files[i].name, path, len))
				break;
		if (i == file_count || len == 0)
			return NULL;
		if (!end)
			return &files[i];
		if (!files[i].dir)
			return NULL;
		parent = (u16)i;
		path   = end + 1;
	}
}

const pdc_patch_file_t *pdc_patch_disc_at(u32 fad)
{
	size_t lo = 0, hi = file_count;

	/* the last file that begins at or before fad */
	while (lo < hi)
	{
		const size_t mid = lo + (hi - lo) / 2;

		if (files[by_fad[mid]].fad <= fad)
			lo = mid + 1;
		else
			hi = mid;
	}
	while (lo > 0)
	{
		const pdc_patch_file_t *f = &files[by_fad[--lo]];

		if (!f->dir && fad - f->fad < (f->size + 2047u) / 2048u)
			return f;
		/* (an empty file's sector is the next file's) */
		if (f->size && !f->dir)
			break;
	}
	return NULL;
}

int pdc_patch_disc_sector(u8 *to, u32 fad)
{
	return file_count && fad >= disc_first && fad < disc_end && disc_reader(disc_from, to, fad);
}

int pdc_patch_fast_io_read(u32 address, u32 fad, u32 offset, u32 bytes)
{
	const u32 at = address & 0x1FFFFFFFu;
	u32 sectors, done = 0;
	u8 *to;

	fad    += offset / 2048u;
	offset %= 2048u;
	sectors = (offset + bytes + 2047u) / 2048u;
	if (!pdc_patch_fast_io() || !pdc_patch_disc_read
			|| bytes > RAM_SIZE || at < 0x0C000000u || at - 0x0C000000u > RAM_SIZE - bytes
			|| fad < disc_first || fad >= disc_end || sectors > disc_end - fad)
		return 0;
	to = pdc_patch_ram(at | 0x80000000u);
	/* (a sector not wanted whole comes by the sector's buffer: its other
	 * bytes are not the game's to have) */
	if (offset && bytes)
	{
		const u32 n = bytes < 2048u - offset ? bytes : 2048u - offset;

		if (!pdc_patch_disc_read(disc_sector, fad, 1))
			return 0;
		memcpy(to, &disc_sector[offset], n);
		done = n;
		fad++;
	}
	/* the whole sectors: from the image to where the game has them, once */
	if (bytes - done >= 2048u)
	{
		const u32 n = (bytes - done) / 2048u;

		if (!pdc_patch_disc_read(to + done, fad, n))
			return 0;
		done += n * 2048u;
		fad  += n;
	}
	if (bytes - done)
	{
		if (!pdc_patch_disc_read(disc_sector, fad, 1))
			return 0;
		memcpy(to + done, disc_sector, bytes - done);
	}
	return 1;
}
