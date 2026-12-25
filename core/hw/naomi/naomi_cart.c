/*
	This file is part of reicast.

    reicast is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 2 of the License, or
    (at your option) any later version.

    reicast is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with reicast.  If not, see <https://www.gnu.org/licenses/>.
*/
/* Naomi comm board emulation from mame
 * https://github.com/mamedev/mame/blob/master/src/mame/machine/m3comm.cpp
 * license:BSD-3-Clause
 * copyright-holders:MetalliC */

/* (strcasecmp() is not used: a NAOMI's names are ASCII, and compared
 * here; and the POSIX calls the image's files are mapped with) */
#ifndef _WIN32
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <streams/file_stream.h>
#include <compat/strl.h>
#include "paths.h"
#include "naomi_cart.h"
#include "naomi_periph.h"
#include "naomi_regs.h"
#include "naomi.h"
#include "decrypt.h"
#include "naomi_roms.h"
#include "hw/flashrom/flashrom.h"
#include "hw/holly/holly_intc.h"
#include "m1cartridge.h"
#include "m4cartridge.h"
#include "awcartridge.h"
#include "gdcartridge.h"
#include "archive/archive.h"
#include "naomi_interleave.h"
#include "file/file_path.h"
#include "hw/mem/_vmem.h"
cartridge *CurrentCartridge;

/* The cartridge is done with */
static void naomi_cart_Drop(void)
{
	if (CurrentCartridge != NULL)
		CurrentCartridge->ops->close(CurrentCartridge);
	CurrentCartridge = NULL;
}

bool naomi_cart_loaded(void)
{
	return CurrentCartridge != NULL;
}

bool naomi_cart_read(u32 offset, u32 size, void *dst)
{
	return CurrentCartridge != NULL && CurrentCartridge->ops->read(CurrentCartridge, offset, size, dst);
}
bool bios_loaded = false;

#ifdef _WIN32
#include <windows.h>
typedef HANDLE fd_t;
#define INVALID_FD INVALID_HANDLE_VALUE
#ifndef FILE_READ_ACCESS
#define FILE_READ_ACCESS        0x0001
#endif

#ifndef FILE_WRITE_ACCESS
#define FILE_WRITE_ACCESS       0x0002
#endif
#else
typedef int fd_t;
#define INVALID_FD -1

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

/* The files of a flat image's pieces, mapped where the list puts them:
 * open until the cartridge is closed */
static fd_t *RomCacheMap;
static u32 RomCacheMapCount;

/* Names, as the table and the archives have them: ASCII, of either case */
static int nc_tolower(int c)
{
	return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
}

static int nc_strncasecmp(const char *a, const char *b, size_t n)
{
	for (; n != 0; a++, b++, n--)
	{
		const int ca = nc_tolower((unsigned char)*a), cb = nc_tolower((unsigned char)*b);
		if (ca != cb)
			return ca - cb;
		if (ca == 0)
			break;
	}
	return 0;
}

static int nc_strcasecmp(const char *a, const char *b)
{
	return nc_strncasecmp(a, b, (size_t)-1);
}

char naomi_game_id[33];
char g_parent_name[128];

/* (an AtomisWave's BIOS is loaded into sys_nvmem_flash) */


InputDescriptors *naomi_game_inputs;
u8 *naomi_default_eeprom;
/* (whether it was allocated for this set, or is the game table's own) */
static bool naomi_default_eeprom_owned;
static RotationType game_rotation = ROT0;

/* Which member of @a is the ROM @filename of the set @set; -1 if none.
 *
 * In a set of one game the ROMs lie at the top of the archive under their
 * names. In a merged set - a game and its clones in one archive - the
 * clones' own ROMs are each in a folder of the clone's name
 * ("doa2a/epr-22121a.ic22"), since a clone's ROM may be named as the
 * parent's is and differ; and an archive made by hand often has everything
 * inside one folder, named as its owner liked. So: the member of that name
 * in the folder named for the set, wherever that folder is; failing that
 * the one nearest the top, if there is only one that near. Capitals are
 * not told from small letters, in a name or a folder's. */
static int naomi_find_named(const archive_t *a, const char *set, const char *filename)
{
   const size_t name_len = strlen(filename);
   const size_t set_len  = strlen(set);
   const unsigned count  = archive_num_entries(a);
   unsigned best_depth   = ~0u, best_count = 0;
   int best              = -1;
   unsigned i;

   for (i = 0; i < count; i++)
   {
      const archive_entry_t *e = archive_entry(a, i);
      const char *name, *c;
      size_t len;
      unsigned depth = 0;

      if (e->is_dir)
         continue;
      name = e->name;
      len  = strlen(name);
      if (len < name_len || nc_strcasecmp(name + len - name_len, filename))
         continue;
      if (len > name_len)
      {
         const size_t dir_len = len - name_len - 1;   /* without its '/' */

         if (name[dir_len] != '/')
            continue;                                 /* a longer name that ends the same */
         /* the set's own folder? */
         if (dir_len >= set_len && !nc_strncasecmp(name + dir_len - set_len, set, set_len)
               && (dir_len == set_len || name[dir_len - set_len - 1] == '/'))
            return (int)i;
         for (c = name; c < name + dir_len + 1; c++)
            if (*c == '/')
               depth++;
      }
      if (depth < best_depth)
      {
         best_depth = depth;
         best_count = 1;
         best       = (int)i;
      }
      else if (depth == best_depth)
         best_count++;
   }
   return best_count == 1 ? best : -1;
}

/* Where the blob is: the one with CRC @crc in the first of @archives
 * that has one, else the one that is @filename of the set @set in the
 * first that has it. Its index, with its archive in @in; -1 if there is
 * none. */
static int naomi_find_member(archive_t *const *archives, int count,
      u32 crc, const char *set, const char *filename, archive_t **in)
{
   int i;
   int idx;

   for (i = 0; i < count; i++)
   {
      if (archives[i] && (idx = archive_find_crc(archives[i], crc)) >= 0)
      {
         *in = archives[i];
         return idx;
      }
   }
   for (i = 0; i < count; i++)
   {
      if (archives[i] && (idx = naomi_find_named(archives[i], set, filename)) >= 0)
      {
         *in = archives[i];
         return idx;
      }
   }
   return -1;
}

/* How many of the game @g's ROMs @archive has, of how many (@files), and
 * whether the first of them, the program ROM, is among them (@first). */
static int naomi_count_roms(const archive_t *archive, int g, int *files, bool *first)
{
	int found = 0;
	int romid;

	*files = 0;
	*first = false;
	for (romid = 0; Games[g].blobs[romid].filename != NULL; romid++)
	{
		const u32 crc = Games[g].blobs[romid].crc;
		bool there;

		if (Games[g].blobs[romid].blob_type == Copy)
			continue;
		/* (by its checksum, else by its name: a ROM changed by a patch
		 * or dumped another way is still the set's) */
		there = (crc != 0 && archive_find_crc(archive, crc) >= 0)
				|| naomi_find_named(archive, Games[g].name, Games[g].blobs[romid].filename) >= 0;
		/* (an EEPROM's contents are not required: a set without them is whole) */
		if (!there && Games[g].blobs[romid].blob_type == Eeprom)
			continue;
		(*files)++;
		if (there)
		{
			found++;
			if (romid == 0)
				*first = true;
		}
	}
	return found;
}

/* Which game of the table the romset at @path is; -1 if none.
 *
 * By its name, when that is a set's name: the MAME short name the table
 * goes by. A set is not always called that - named after the game by its
 * owner, or by another collection's rules - so otherwise by what is in it:
 * the game most of whose ROMs the archive has, by checksum where the table
 * has one and by file name where it has not. A set that has under half of
 * a game's ROMs has to have its first one, the program ROM, which is what
 * tells a game from the others that share its data ROMs.
 *
 * A merged set has all of a game's ROMs and all of its clones': it is the
 * game's, the parent's, whichever of them has the most ROMs. (A clone is
 * asked for by name: a file named for it - the merged set itself, or
 * anything at all, an empty file - with the merged set under the parent's
 * name beside it. naomi_cart_LoadZip() looks in both.) */
static char found_path[4096];
static bool found;
static int found_game = -1;

static int naomi_find_game(const char *path)
{
	char game_name[128];
	int gameid, g;

	if (found && !strcmp(found_path, path))
		return found_game;
	strncpy(game_name, path_basename(path), sizeof(game_name) - 1);
	game_name[sizeof(game_name) - 1] = '\0';
	path_remove_extension(game_name);

	for (gameid = 0; Games[gameid].name != NULL; gameid++)
		if (!nc_strcasecmp(Games[gameid].name, game_name))
			break;
	if (Games[gameid].name != NULL && Games[gameid].parent_name == NULL)
	{
		/* A set's name has been given to another version of the game more
		 * than once (Death Crimson OX, Project Justice), and the version
		 * that had it is now a clone of that name. A set made before that
		 * is the clone's: it has not got the game's program ROM, and has
		 * all of the clone's. */
		archive_t *archive = archive_open(path);

		if (archive != NULL)
		{
			int files;
			bool first;

			naomi_count_roms(archive, gameid, &files, &first);
			for (g = 0; !first && Games[g].name != NULL; g++)
			{
				int clone_files;
				bool clone_first;

				if (Games[g].parent_name == NULL || nc_strcasecmp(Games[g].parent_name, Games[gameid].name)
						|| naomi_count_roms(archive, g, &clone_files, &clone_first) != clone_files || !clone_first)
					continue;
				NOTICE_LOG(NAOMI, "%s has the ROMs of %s (%s), not of the game of that name\n", game_name,
						Games[g].name, Games[g].description);
				gameid = g;
				break;
			}
			archive_close(archive);
		}
	}
	if (Games[gameid].name == NULL)
	{
		archive_t *archive = archive_open(path);
		int best = -1, best_found = 0;

		gameid = -1;
		if (archive != NULL)
		{
			for (g = 0; Games[g].name != NULL; g++)
			{
				int files;
				bool first;
				const int count = naomi_count_roms(archive, g, &files, &first);

				if (count > best_found && (first || count * 2 >= files))
				{
					best = g;
					best_found = count;
				}
			}
			if (best >= 0 && Games[best].parent_name != NULL)
			{
				/* a clone: of a parent that is all there too? */
				for (g = 0; Games[g].name != NULL; g++)
				{
					int files;
					bool first;

					if (nc_strcasecmp(Games[g].name, Games[best].parent_name))
						continue;
					if (naomi_count_roms(archive, g, &files, &first) == files)
					{
						best = g;
						best_found = files;
					}
					break;
				}
			}
			archive_close(archive);
		}
		gameid = best;
		if (gameid >= 0)
			NOTICE_LOG(NAOMI, "%s is not a set's name: by its %d ROMs it is %s (%s)\n", game_name, best_found,
					Games[gameid].name, Games[gameid].description);
	}
	/* (a path too long to be kept is looked for again the next time) */
	found = strlcpy(found_path, path, sizeof(found_path)) < sizeof(found_path);
	found_game = gameid;
	return gameid;
}

/* Whether @archive is a merged set with the clone @clone of the game
 * @parent in it: every ROM of the clone's is there, and one of them at
 * least is the clone's own - in the clone's folder, or under a name (a
 * checksum, where the table has one and the archive has it) that no ROM
 * of the parent's has. A clone with no ROM of its own to show - one that
 * differs from its parent in its disc alone - is in every set of the
 * parent's by that count, and is not taken to be. */
static bool naomi_clone_in(const archive_t *archive, int clone, int parent)
{
	bool own = false;
	int romid, i;

	for (romid = 0; Games[clone].blobs[romid].filename != NULL; romid++)
	{
		const char *filename = Games[clone].blobs[romid].filename;
		const u32 crc = Games[clone].blobs[romid].crc;
		bool parents = false;

		if (Games[clone].blobs[romid].blob_type == Copy)
			continue;
		if (crc != 0 && archive_find_crc(archive, crc) >= 0)
		{
			for (i = 0; Games[parent].blobs[i].filename != NULL && !parents; i++)
				parents = Games[parent].blobs[i].crc == crc;
		}
		else
		{
			const int idx = naomi_find_named(archive, Games[clone].name, filename);

			if (idx < 0)
			{
				/* (an EEPROM's contents are not required: the set loads without them) */
				if (Games[clone].blobs[romid].blob_type == Eeprom)
					continue;
				return false;
			}
			for (i = 0; Games[parent].blobs[i].filename != NULL && !parents; i++)
				parents = Games[parent].blobs[i].blob_type != Copy
					&& !nc_strcasecmp(Games[parent].blobs[i].filename, filename);
			/* (named as one of the parent's, and the very same member?) */
			if (parents && naomi_find_named(archive, Games[parent].name, filename) != idx)
				parents = false;
		}
		if (!parents)
			own = true;
	}
	return own;
}

/* The game the core option asks for from a merged set: see
 * naomi_cart_MergedSets(). */
static char naomi_set_wanted[64];

void naomi_cart_WantSet(const char *name)
{
	strncpy(naomi_set_wanted, name ? name : "", sizeof(naomi_set_wanted) - 1);
	naomi_set_wanted[sizeof(naomi_set_wanted) - 1] = '\0';
}

/* The games that can be started from the romset at @path, when it is a
 * merged set under its game's name or under no set's: the game first,
 * then each of its clones that is in it. Up to @max of them to @sets;
 * how many. 0 for anything else - a set of one game, a set named for a
 * clone (which is that clone's), a file that is no romset.
 *
 * A file named for a clone says which game is wanted; a merged set under
 * the game's own name cannot, and for that there is a core option, which
 * the frontend is given these to choose from. */
int naomi_cart_MergedSets(const char *path, NaomiSet *sets, int max)
{
	const int gameid = naomi_find_game(path);
	archive_t *archive;
	int count = 0, g;

	if (gameid < 0 || Games[gameid].parent_name != NULL || max < 2)
		return 0;
	if ((archive = archive_open(path)) == NULL)
		return 0;
	sets[count].name          = Games[gameid].name;
	sets[count++].description = Games[gameid].description;
	for (g = 0; Games[g].name != NULL && count < max; g++)
	{
		if (Games[g].parent_name == NULL || nc_strcasecmp(Games[g].parent_name, Games[gameid].name)
				|| !naomi_clone_in(archive, g, gameid))
			continue;
		sets[count].name          = Games[g].name;
		sets[count++].description = Games[g].description;
	}
	archive_close(archive);
	return count > 1 ? count : 0;
}

/* That blob's bytes, which belong to its archive. */
static const u8 *naomi_find_blob(archive_t *const *archives, int count,
      u32 crc, const char *set, const char *filename, size_t *len)
{
   archive_t *in = NULL;
   int idx = naomi_find_member(archives, count, crc, set, filename, &in);

   return idx >= 0 ? archive_entry_data(in, (unsigned)idx, len) : NULL;
}

static bool naomi_LoadBios(const char *filename, archive_t *child_archive, archive_t *parent_archive, int region)
{
	static char path[1024 + 256];
	int biosid = 0, romid;
	MemChip *rom_chip;
	struct BIOS_t *bios;
	const char *arch_name;
	archive_t *bios_archive;
	archive_t *archives[3];
	bool found_region = false;

	for (; BIOS[biosid].name != NULL; biosid++)
		if (!nc_strcasecmp(BIOS[biosid].name, filename))
			break;
	if (BIOS[biosid].name == NULL)
	{
		WARN_LOG(NAOMI, "Unknown BIOS %s\n", filename);
		return false;
	}

	if (SYSTEM_IS_NAOMI())
	   rom_chip = &sys_rom;
	else
	   rom_chip = &sys_nvmem_flash;

	bios = &BIOS[biosid];
	arch_name = bios->filename != NULL ? bios->filename : bios->name;

	strlcpy(path, game_dir_no_slash, sizeof(path));
	strlcat(path, PATH_DEFAULT_SLASH(), sizeof(path));
	strlcat(path, arch_name, sizeof(path));
	bios_archive = archive_open(path);

	archives[0] = child_archive;
	archives[1] = parent_archive;
	archives[2] = bios_archive;

	for (romid = 0; bios->blobs[romid].filename != NULL; romid++)
	{
	   if (region != -1 && bios->blobs[romid].region != (u32)region)
		  continue;
	   if (bios->blobs[romid].blob_type == Normal)
	   {
		  /* The table has a region's BIOS revisions newest first: the
		   * first of them that is there, the next if it is not. (With
		   * no region asked for, the first of any region's.) */
		  size_t blob_len = 0;
		  const u8 *blob;
		  u32 read;

		  if (found_region)
			 continue;
		  /* decoded straight into the BIOS when it fits its place */
		  {
			 archive_t *in = NULL;
			 const int idx = naomi_find_member(archives, 3, bios->blobs[romid].crc,
				   arch_name, bios->blobs[romid].filename, &in);
			 const archive_entry_t *entry = idx >= 0 ? archive_entry(in, (unsigned)idx) : NULL;

			 if (entry && entry->usable && entry->size <= bios->blobs[romid].length)
			 {
				if (bios->blobs[romid].offset + entry->size > rom_chip->size)
				   goto error;
				if (!archive_entry_read(in, (unsigned)idx, rom_chip->data + bios->blobs[romid].offset,
						 bios->blobs[romid].length, &blob_len))
				{
				   WARN_LOG(NAOMI, "%s: Cannot open %s\n", filename, bios->blobs[romid].filename);
				   continue;
				}
				region = bios->blobs[romid].region;
				found_region = true;
				continue;
			 }
		  }
		  blob = naomi_find_blob(archives, 3, bios->blobs[romid].crc,
				arch_name, bios->blobs[romid].filename, &blob_len);
		  if (!blob)
		  {
			 WARN_LOG(NAOMI, "%s: Cannot open %s\n", filename, bios->blobs[romid].filename);
			 continue;
		  }
		  read = bios->blobs[romid].length;
		  if (read > blob_len)
			 read = (u32)blob_len;
		  if (bios->blobs[romid].offset + read > rom_chip->size)
			 goto error;
		  memcpy(rom_chip->data + bios->blobs[romid].offset, blob, read);
		  region = bios->blobs[romid].region;
		  found_region = true;
		  continue;
	   }
	   found_region = true;

	    if (bios->blobs[romid].blob_type == Copy)
		{
			verify(bios->blobs[romid].offset + bios->blobs[romid].length <= rom_chip->size);
			verify(bios->blobs[romid].src_offset + bios->blobs[romid].length <= rom_chip->size);
			memcpy(rom_chip->data + bios->blobs[romid].offset, rom_chip->data + bios->blobs[romid].src_offset, bios->blobs[romid].length);
		}
		else
		{
			size_t blob_len = 0;
			const u8 *blob;
			u32 read;
			verify(bios->blobs[romid].offset + bios->blobs[romid].length <= rom_chip->size);
			/* One of two ROMs that share a range: spread out as it is
			 * decoded, when it fits its place. */
			if (bios->blobs[romid].blob_type == InterleavedWord)
			{
				archive_t *in = NULL;
				const int idx = naomi_find_member(archives, 3, bios->blobs[romid].crc,
						bios->name, bios->blobs[romid].filename, &in);
				const archive_entry_t *entry = idx >= 0 ? archive_entry(in, (unsigned)idx) : NULL;

				if (entry && entry->usable && entry->size <= bios->blobs[romid].length)
				{
					if (!archive_entry_stream(in, (unsigned)idx, naomi_interleave_piece,
								rom_chip->data + bios->blobs[romid].offset))
					{
						WARN_LOG(NAOMI, "%s: Cannot open %s\n", filename, bios->blobs[romid].filename);
						goto error;
					}
					continue;
				}
			}
			blob = naomi_find_blob(archives, 3, bios->blobs[romid].crc,
					bios->name, bios->blobs[romid].filename, &blob_len);
			if (!blob) {
				WARN_LOG(NAOMI, "%s: Cannot open %s\n", filename, bios->blobs[romid].filename);
				goto error;
			}
			read = bios->blobs[romid].length;
			if (read > blob_len)
				read = (u32)blob_len;
			verify(bios->blobs[romid].offset + bios->blobs[romid].length <= rom_chip->size);
			if (bios->blobs[romid].blob_type == Normal)
				memcpy(rom_chip->data + bios->blobs[romid].offset, blob, read);
			else if (bios->blobs[romid].blob_type == InterleavedWord)
				naomi_copy_interleaved((u16 *)(rom_chip->data + bios->blobs[romid].offset), blob, read);
			else if (bios->blobs[romid].blob_type == EepromBE16)
			{
				/* The default EEPROM of a board that has one in its BIOS
				 * (System SP), its 16-bit words big-endian */
				u8 *eeprom = (u8 *)calloc(1, bios->blobs[romid].length);
				if (eeprom != NULL)
				{
					u32 i;
					for (i = 0; i + 1 < read; i += 2)
					{
						eeprom[i] = blob[i + 1];
						eeprom[i + 1] = blob[i];
					}
					if (naomi_default_eeprom_owned)
						free(naomi_default_eeprom);
					naomi_default_eeprom = eeprom;
					naomi_default_eeprom_owned = true;
				}
			}
			else
				die("Unknown blob type");
		}
	}

	archive_close(bios_archive);

	if (settings.System == DC_PLATFORM_ATOMISWAVE)
	   /* Reload the writeable portion of the FlashROM */
	   memchip_reload(&sys_nvmem_flash);

	return found_region;

error:
	archive_close(bios_archive);
	return false;
}

/* The BIOS whose archive the BIOS @name is kept in, when that is another
 * one's: NULL if none. */
static const char *naomi_BiosArchive(const char *name)
{
	int biosid;
	for (biosid = 0; BIOS[biosid].name != NULL; biosid++)
		if (!nc_strcasecmp(BIOS[biosid].name, name))
			return BIOS[biosid].filename;
	return NULL;
}

static bool naomi_cart_LoadZip(const char *filename)
{
	static char parent_path[4096 + 128];
	const int gameid = naomi_find_game(filename);
	struct Game *game;
	archive_t *archive;
	archive_t *parent_archive = NULL;
	const char *bios = "naomi";
	u32 region_flag;
	bool systemsp;
	int g, romid;

	if (gameid < 0)
	{
		WARN_LOG(NAOMI, "Unknown game %s\n", path_basename(filename));
		return false;
	}

	game = &Games[gameid];

	archive = archive_open(filename);
	if (archive != NULL)
		INFO_LOG(NAOMI, "Opened %s\n", filename);

	/* A merged set under its game's name: the clone the core option asks
	 * for, if it is one of this game's and is in the set. (An option left
	 * at another romset's choice is not, and is the game.) */
	if (archive != NULL && game->parent_name == NULL && naomi_set_wanted[0] != '\0'
			&& nc_strcasecmp(naomi_set_wanted, game->name))
	{
		for (g = 0; Games[g].name != NULL; g++)
		{
			if (nc_strcasecmp(Games[g].name, naomi_set_wanted))
				continue;
			if (Games[g].parent_name != NULL && !nc_strcasecmp(Games[g].parent_name, game->name)
					&& naomi_clone_in(archive, g, gameid))
			{
				NOTICE_LOG(NAOMI, "%s is a merged set: %s is asked for, by the core option\n", game->name, Games[g].name);
				game = &Games[g];
			}
			break;
		}
	}

	if (game->parent_name != NULL)
		NOTICE_LOG(NAOMI, "The set is %s (%s), a clone of %s\n", game->name, game->description, game->parent_name);
	else
		NOTICE_LOG(NAOMI, "The set is %s (%s)\n", game->name, game->description);

	if (game->parent_name != NULL)
	{
	   strncpy(g_parent_name, game->parent_name, sizeof(g_parent_name));
	   strlcpy(parent_path, g_roms_dir, sizeof(parent_path));
	   strlcat(parent_path, PATH_DEFAULT_SLASH(), sizeof(parent_path));
	   strlcat(parent_path, game->parent_name, sizeof(parent_path));
	   parent_archive = archive_open(parent_path);
	   if (parent_archive != NULL)
		  INFO_LOG(NAOMI, "Opened %s\n", game->parent_name);
	}

	if (archive == NULL && parent_archive == NULL)
	{
		if (game->parent_name != NULL)
			WARN_LOG(NAOMI, "Cannot open %s or %s\n", filename, game->parent_name);
		else
			WARN_LOG(NAOMI, "Cannot open %s\n", filename);
		return false;
	}

	if (game->bios != NULL)
	   bios = game->bios;
	region_flag = settings.dreamcast.region;
	if (region_flag > game->region_flag)
	   region_flag = game->region_flag;
	if (game->region_flag == REGION_EXPORT_ONLY)
	   region_flag = REGION_EXPORT;
	/* A System SP: its BIOS has a Japanese, an American and an export
	 * EEPROM, and nothing else differs. It is required, as an Atomiswave's
	 * is: a game in flash or on a CompactFlash card is not started without
	 * it. */
	systemsp = game->bios != NULL && !strcmp(game->bios, "segasp");
	if (systemsp && region_flag > REGION_EXPORT)
	   region_flag = REGION_EXPORT;
	/* A NAOMI or NAOMI 2 game can be started without its BIOS (reios_boot()
	 * does what the BIOS does to hand over to it), so the BIOS is used if it
	 * is there and "Use Real BIOS (If Available)" is on, and is not required.
	 * An Atomiswave game cannot: that BIOS has to be found. */
	if (game->cart_type != AW && !systemsp && !settings.bios.UseRealBios)
	{
	   bios_loaded = false;
	   NOTICE_LOG(NAOMI, "The BIOS is not to be used: the game is started without one\n");
	}
	else if (naomi_LoadBios(bios, archive, parent_archive, region_flag))
	   bios_loaded = true;
	else
	{
	   const char *other;

	   WARN_LOG(NAOMI, "Warning: Region %d bios not found in %s\n", settings.dreamcast.region, bios);
	   if (naomi_LoadBios(bios, archive, parent_archive, -1))
		  bios_loaded = true;
	   /* The revision of a BIOS that the game asks for is not there:
	    * the BIOS of the archive it is kept in, as the game had before. */
	   else if ((other = naomi_BiosArchive(bios)) != NULL
			 && (naomi_LoadBios(other, archive, parent_archive, region_flag)
				|| naomi_LoadBios(other, archive, parent_archive, -1)))
		  bios_loaded = true;
	   else if (systemsp)
	   {
		  ERROR_LOG(NAOMI, "Error: cannot load the System SP BIOS (%s.zip). Exiting\n", bios);
		  goto error;
	   }
	   else if (game->cart_type == AW)
	   {
		  if (!bios_loaded)
		  {
			 ERROR_LOG(NAOMI, "Error: cannot load BIOS. Exiting\n");
			 goto error;
		  }
		  /* otherwise use the default BIOS */
	   }
	   else if (!bios_loaded)
		  NOTICE_LOG(NAOMI, "No BIOS in %s.zip or %s.7z: the game is started without one\n", bios, bios);
	}

	switch (game->cart_type)
	{
	case M1:
		CurrentCartridge = m1_cart_open(game->size);
		break;
	case M2:
		CurrentCartridge = m2_cart_open(game->size);
		break;
	case M4:
		if (systemsp)
			CurrentCartridge = systemsp_cart_open(game->size, game->name, game->gdrom_name, game->parent_name);
		else
			CurrentCartridge = m4_cart_open(game->size);
		break;
	case AW:
		CurrentCartridge = aw_cart_open(game->size);
		break;
	case GD:
	    {
	       /* (these have the network DIMM board, firmware 3.17) */
	       CurrentCartridge = gd_cart_open(game->size, game->gdrom_name, true, strncmp(game->name, "vf4", 3) == 0
	             || strcmp(game->name, "mj1") == 0 || strncmp(game->name, "wccf", 4) == 0);
	    }
	    break;
	default:
		die("Unsupported cartridge type");
		break;
	}
	if (CurrentCartridge->rom_size != game->size)
	{
		ERROR_LOG(NAOMI, "malloc failed\n");
		goto error;
	}
	CurrentCartridge->ops->set_key(CurrentCartridge, game->key);
	naomi_game_inputs = game->inputs;

	for (romid = 0; game->blobs[romid].filename != NULL; romid++)
	{
		u32 len = game->blobs[romid].length;

		if (game->blobs[romid].blob_type == Copy)
		{
			u8 *dst = (u8 *)CurrentCartridge->ops->get_ptr(CurrentCartridge, game->blobs[romid].offset, &len);
			u8 *src = (u8 *)CurrentCartridge->ops->get_ptr(CurrentCartridge, game->blobs[romid].src_offset, &len);
			if (dst == NULL || src == NULL)
				goto error;
			memcpy(dst, src, game->blobs[romid].length);
			DEBUG_LOG(NAOMI, "Copied: %x bytes from %07x to %07x\n", game->blobs[romid].length, game->blobs[romid].src_offset, game->blobs[romid].offset);
		}
		else
		{
			archive_t *archives[2];
			size_t blob_len = 0;
			const u8 *blob;
			u32 read;
			archives[0] = archive;
			archives[1] = parent_archive;
			if (game->blobs[romid].blob_type == Normal)
			{
				/* A ROM of the cartridge: decoded straight into the
				 * cartridge's memory when it is no longer than its place
				 * there. It used to be decoded into a buffer of the
				 * archive's - kept, with every other ROM's, until the set
				 * was loaded: the whole set twice over in memory - and
				 * copied across. */
				archive_t *in = NULL;
				const int idx = naomi_find_member(archives, 2, game->blobs[romid].crc,
						game->name, game->blobs[romid].filename, &in);
				const archive_entry_t *entry = idx >= 0 ? archive_entry(in, (unsigned)idx) : NULL;

				if (entry && entry->usable && entry->size <= len)
				{
					u8 *dst = (u8 *)CurrentCartridge->ops->get_ptr(CurrentCartridge, game->blobs[romid].offset, &len);

					if (dst == NULL)
						goto error;
					if (!archive_entry_read(in, (unsigned)idx, dst, len, &blob_len))
					{
						WARN_LOG(NAOMI, "%s: Cannot open %s\n", filename, game->blobs[romid].filename);
						goto error;
					}
					DEBUG_LOG(NAOMI, "Mapped %s: %x bytes at %07x\n", game->blobs[romid].filename, (u32)blob_len, game->blobs[romid].offset);
					continue;
				}
			}
			if (game->blobs[romid].blob_type == InterleavedWord)
			{
				/* One of two ROMs that share a range: spread into the
				 * cartridge a piece at a time as it is decoded, or from
				 * where it lies. */
				archive_t *in = NULL;
				const int idx = naomi_find_member(archives, 2, game->blobs[romid].crc,
						game->name, game->blobs[romid].filename, &in);
				const archive_entry_t *entry = idx >= 0 ? archive_entry(in, (unsigned)idx) : NULL;

				if (entry && entry->usable && entry->size <= len)
				{
					u16 *to = (u16 *)CurrentCartridge->ops->get_ptr(CurrentCartridge, game->blobs[romid].offset, &len);
					if (to == NULL)
						goto error;
					if (!archive_entry_stream(in, (unsigned)idx, naomi_interleave_piece, to))
					{
						WARN_LOG(NAOMI, "%s: Cannot open %s\n", filename, game->blobs[romid].filename);
						goto error;
					}
					blob_len = (size_t)entry->size;
					DEBUG_LOG(NAOMI, "Mapped %s: %x bytes (interleaved word) at %07x\n", game->blobs[romid].filename, (u32)blob_len, game->blobs[romid].offset);
					continue;
				}
			}
			blob = naomi_find_blob(archives, 2, game->blobs[romid].crc,
					game->name, game->blobs[romid].filename, &blob_len);
			if (!blob) {
				WARN_LOG(NAOMI, "%s: Cannot open %s\n", filename, game->blobs[romid].filename);
				if (game->blobs[romid].blob_type != Eeprom)
				   /* Default eeprom file is optional */
				   goto error;
				else
				   continue;
			}
			read = len;
			if (read > blob_len)
				read = (u32)blob_len;
			if (game->blobs[romid].blob_type == Normal)
			{
				u8 *dst = (u8 *)CurrentCartridge->ops->get_ptr(CurrentCartridge, game->blobs[romid].offset, &len);
				if (dst == NULL)
					goto error;
				memcpy(dst, blob, read);
				DEBUG_LOG(NAOMI, "Mapped %s: %x bytes at %07x\n", game->blobs[romid].filename, read, game->blobs[romid].offset);
			}
			else if (game->blobs[romid].blob_type == InterleavedWord)
			{
				u16 *to = (u16 *)CurrentCartridge->ops->get_ptr(CurrentCartridge, game->blobs[romid].offset, &len);
				if (to == NULL)
					goto error;
				naomi_copy_interleaved(to, blob, read);
				DEBUG_LOG(NAOMI, "Mapped %s: %x bytes (interleaved word) at %07x\n", game->blobs[romid].filename, read, game->blobs[romid].offset);
			}
			else if (game->blobs[romid].blob_type == Key)
			{
				u8 *buf = (u8 *)malloc(len);
				if (buf == NULL)
				{
					ERROR_LOG(NAOMI, "malloc failed\n");
					goto error;
				}
				memcpy(buf, blob, read);
				CurrentCartridge->ops->set_key_data(CurrentCartridge, buf);
				DEBUG_LOG(NAOMI, "Loaded %s: %x bytes cart key\n", game->blobs[romid].filename, read);
			}
			else if (game->blobs[romid].blob_type == Eeprom && len == 0x84)
			{
				/* the X76F100 on the ROM board */
				if (read == len)
					naomi_serial_id_load(blob);
				else
					WARN_LOG(NAOMI, "%s: %s is too short\n", filename, game->blobs[romid].filename);
				DEBUG_LOG(NAOMI, "Loaded %s: %x bytes ROM board serial EEPROM\n", game->blobs[romid].filename, read);
			}
			else if (game->blobs[romid].blob_type == Eeprom)
			{
			    naomi_default_eeprom = (u8 *)malloc(len);
			    if (naomi_default_eeprom == NULL)
			    {
					ERROR_LOG(NAOMI, "malloc failed\n");
			       goto error;
			    }
			    naomi_default_eeprom_owned = true;
				memcpy(naomi_default_eeprom, blob, read);
				DEBUG_LOG(NAOMI, "Loaded %s: %x bytes default eeprom\n", game->blobs[romid].filename, read);
			}
			else
				die("Unknown blob type");
		}
	}
	if (naomi_default_eeprom == NULL && game->eeprom_dump != NULL)
		naomi_default_eeprom = game->eeprom_dump;
	game_rotation = game->rotation_flag;
	archive_close(archive);
	archive_close(parent_archive);

	if (!CurrentCartridge->ops->init(CurrentCartridge))
	{
		naomi_cart_Drop();
		return false;
	}
	if (systemsp)
	{
		/* The game's header says which regions it runs in, and the BIOS's
		 * EEPROM for the one it is started in is the one to start with. */
		const int region = systemsp_cart_region();
		if (region != (int)region_flag)
		{
			if (naomi_default_eeprom_owned)
				free(naomi_default_eeprom);
			naomi_default_eeprom = NULL;
			naomi_default_eeprom_owned = false;
			if (!naomi_LoadBios(bios, NULL, NULL, region))
				WARN_LOG(NAOMI, "The System SP BIOS for region %d is not in %s.zip\n", region, bios);
		}
		systemsp_cart_load_eeprom();
	}

	CurrentCartridge->ops->game_id(CurrentCartridge, naomi_game_id);
	if (naomi_game_id[0] == '\0')
		strcpy(naomi_game_id, game->name);
	NOTICE_LOG(NAOMI, "NAOMI GAME ID [%s]\n", naomi_game_id);
	/* (some of a game's devices go by its set: naomi_periph_init()) */
	strlcpy(naomi_set_name, game->name, 32);

	return true;

error:
	archive_close(archive);
	archive_close(parent_archive);
	naomi_cart_Drop();
	return false;
}

/* An archive that is no romset may hold a flat image, the kind a .bin
 * file is: one member named .bin or .dat, whose first bytes say which
 * board it is for. It is found when the archive is looked at to tell the
 * machine, and kept until the loader takes it - 180 MB of RAR take
 * seconds to decode, and are decoded once. */
static archive_t *flat_archive;
static const u8 *flat_data;
static size_t flat_len;
static char flat_path[4096];

/* The archive looked at is @path's */
static bool naomi_FlatArchiveIs(const char *path)
{
	return flat_archive != NULL && !strcmp(flat_path, path);
}

static void naomi_FlatArchiveDrop(void)
{
	archive_close(flat_archive);
	flat_archive = NULL;
	flat_data = NULL;
	flat_len = 0;
	flat_path[0] = '\0';
}

static bool naomi_FlatArchiveOpen(const char *path)
{
	archive_t *a;
	int found = -1;
	unsigned i;
	size_t len = 0;
	const u8 *data;

	if (naomi_FlatArchiveIs(path))
		return true;
	naomi_FlatArchiveDrop();

	/* (a path too long to be kept is not an image's here) */
	if (strlen(path) >= sizeof(flat_path))
		return false;
	a = archive_open(path);
	if (!a)
		return false;
	for (i = 0; i < archive_num_entries(a); i++)
	{
		const archive_entry_t *e = archive_entry(a, i);
		const char *ext = strrchr(e->name, '.');
		if (!e->usable || !ext || (nc_strcasecmp(ext, ".bin") && nc_strcasecmp(ext, ".dat")))
			continue;
		if (found >= 0)
		{
			/* more than one: not an image by itself */
			found = -1;
			break;
		}
		found = (int)i;
	}
	data = found >= 0 ? archive_entry_data(a, found, &len) : NULL;
	if (!data || len < 0x500 || len > 0xFFFFFFFFu
			|| (memcmp(data, "NAOMI", 5) && memcmp(data, "Naomi2", 6)))
	{
		archive_close(a);
		return false;
	}
	flat_archive = a;
	flat_data = data;
	flat_len = len;
	strlcpy(flat_path, path, sizeof(flat_path));
	return true;
}

static bool naomi_IsArchive(const char *ext)
{
	return !nc_strcasecmp(ext, "zip") || !nc_strcasecmp(ext, "7z") || !nc_strcasecmp(ext, "rar");
}

/* The region of the BIOS for a flat image: the one asked for if the image
 * runs there, or else the first it does run in. Its header says where
 * (0x428: Japan 1, USA 2, export 4, Korea 8), and a board of any other
 * region answers "this game is not acceptable by main board". */
static int naomi_FlatRegion(const u8 *rom, size_t size)
{
	int region = settings.dreamcast.region, r;
	if (size > 0x428 && region >= 0 && region < 4 && !(rom[0x428] & (1 << region)))
		for (r = 0; r < 4; r++)
			if (rom[0x428] & (1 << r))
			{
				region = r;
				break;
			}
	return region;
}

static bool naomi_FlatBios(const u8 *rom, size_t size)
{
	/* From naomi.zip, or naomi2.zip for a NAOMI 2 */
	const char *bios = settings.System == DC_PLATFORM_NAOMI2 ? "naomi2" : "naomi";
	int region = naomi_FlatRegion(rom, size);
	if (!settings.bios.UseRealBios)
	{
		/* "Use Real BIOS (If Available)" is off: not the one in the
		 * archive, and not a naomi_boot.bin that was loaded already */
		bios_loaded = false;
		NOTICE_LOG(NAOMI, "The BIOS is not to be used: the game is started without one\n");
		return true;
	}
	if (naomi_LoadBios(bios, NULL, NULL, region))
		bios_loaded = true;
	else
	{
		WARN_LOG(NAOMI, "Warning: Region %d bios not found in %s.zip\n", region, bios);
		if (naomi_LoadBios(bios, NULL, NULL, -1))
			bios_loaded = true;
		else if (!bios_loaded)
		{
			/* A flat image says where it is loaded and where it starts:
			 * it is started without one (reios_boot()) */
			NOTICE_LOG(NAOMI, "No BIOS in %s.zip or %s.7z: the game is started without one\n", bios, bios);
		}
	}
	return true;
}

int naomi_cart_GetSystemType(const char* file)
{
	const char *ext = path_get_extension(file);
	int gameid;

   naomi_cart_systemsp = false;

   if (!naomi_IsArchive(ext))
   {
	  /* Not a ZIP or 7z file so it has to be a Naomi game: the board it
	   * is for is the first thing in its header */
	  char board[8];
	  int system = DC_PLATFORM_NAOMI;
	  RFILE *fp = filestream_open(file, RETRO_VFS_FILE_ACCESS_READ, RETRO_VFS_FILE_ACCESS_HINT_NONE);
	  if (fp)
	  {
		 if (filestream_read(fp, board, 6) == 6 && !memcmp(board, "Naomi2", 6))
			system = DC_PLATFORM_NAOMI2;
		 filestream_close(fp);
	  }
	  return system;
   }

   gameid = naomi_find_game(file);
   if (gameid < 0)
   {
	  /* Not a romset. A flat image, archived? */
	  if (!naomi_FlatArchiveOpen(file))
		 return -1;
	  return memcmp(flat_data, "Naomi2", 6) ? DC_PLATFORM_NAOMI : DC_PLATFORM_NAOMI2;
   }

   if (Games[gameid].cart_type == AW)
	  return DC_PLATFORM_ATOMISWAVE;
   /* a System SP runs as a NAOMI, with its own ROM board (systemsp.c) */
   if (Games[gameid].bios != NULL && !strcmp(Games[gameid].bios, "segasp"))
	  naomi_cart_systemsp = true;
   /* a NAOMI 2 game is one whose BIOS is the NAOMI 2's */
   if (Games[gameid].bios != NULL && !strcmp(Games[gameid].bios, "naomi2"))
	  return DC_PLATFORM_NAOMI2;
   return DC_PLATFORM_NAOMI;
}

int naomi_cart_GetRotation(void)
{
	return game_rotation;
}

/* The header's title is the game's (GetGameId() has it without the spaces after it) */
static bool naomi_header_is_game(const u8 *header)
{
	const size_t len = strlen(naomi_game_id);
	size_t i;
	if (len == 0 || len > 0x20 || memcmp(header + 0x30, naomi_game_id, len))
		return false;
	for (i = len; i < 0x20; i++)
		if (header[0x30 + i] != ' ')
			return false;
	return true;
}

/* The game's header, @size bytes of it: the ROM board's first 0x500 bytes
 * (an M2 board with none there has it at 8 MB), a GD-ROM game's program's.
 * The BIOS sets the EEPROM up from it. Read() has no side effect on a ROM,
 * M2 or GD-ROM cartridge, which is what the callers' games have (an M1 or
 * M4 board's moves its decryption on). False if what is there is not this
 * game's. */
bool naomi_cart_GetBootHeader(u8 *header, u32 size)
{
	if (CurrentCartridge == NULL || size < 0x50)
		return false;
	memset(header, 0, size);
	CurrentCartridge->ops->read(CurrentCartridge, 0, size, header);
	if (naomi_header_is_game(header))
		return true;
	if (CurrentCartridge->rom_size >= 0x800000 + size)
	{
		u32 len = size;
		const void *p = CurrentCartridge->ops->get_ptr(CurrentCartridge, 0x800000, &len);
		if (p != NULL && len == size)
		{
			memcpy(header, p, size);
			if (naomi_header_is_game(header))
				return true;
		}
	}
	return false;
}

#ifdef _WIN32
#define CloseFile(f)	CloseHandle(f)
#else
#define CloseFile(f)	close(f)
#endif

/* The pieces of a flat image, mapped where the list puts them (one: the
 * whole of a .bin file) */
typedef struct
{
	char name[512];
	u32 start;
	u32 size;
} naomi_piece;

/* The image's pieces' files, closed */
static void naomi_CloseFiles(void)
{
	u32 i;
	if (RomCacheMap == NULL)
		return;
	for (i = 0; i < RomCacheMapCount; i++)
		if (RomCacheMap[i] != INVALID_FD)
			CloseFile(RomCacheMap[i]);
	RomCacheMapCount = 0;
	free(RomCacheMap);
	RomCacheMap = NULL;
}

void naomi_cart_Close(void)
{
	found = false;		/* the set there may be another by the next time */
	naomi_set_name[0] = '\0';
	naomi_cart_Drop();
	naomi_CloseFiles();
	bios_loaded = false;
	/* The settings a game starts with are that game's: the next one, in a
	 * frontend the core stays loaded in, was given the last one's if it
	 * had none of its own. (And the copy made of a set's own was never
	 * freed.) */
	if (naomi_default_eeprom_owned)
		free(naomi_default_eeprom);
	naomi_default_eeprom = NULL;
	naomi_default_eeprom_owned = false;
}

/* A .lst file's pieces, into @*pieces (allocated, @*count of them), with
 * the cartridge's size in @*rom_size and the pieces' in @*set_size */
static bool naomi_ReadList(const char *file, naomi_piece **pieces, u32 *count, u32 *rom_size, u32 *set_size)
{
	/* (a line of a list. The path, which may be longer, is not put here.) */
	char t[512];
	char *line, *eon;
	u32 cap = 0;
	RFILE *fl = filestream_open(file, RETRO_VFS_FILE_ACCESS_READ, RETRO_VFS_FILE_ACCESS_HINT_NONE);

	*pieces = NULL;
	*count = 0;
	*rom_size = 0;
	*set_size = 0;
	if (!fl)
		return false;

	line = filestream_gets(fl, t, 512);
	if (!line)
	{
		filestream_close(fl);
		return false;
	}

	eon = strstr(line, "\n");
	if (!eon)
	{
		ERROR_LOG(NAOMI, "+Parsing was unsuccessful, there is something wrong with your lst file\n");
		filestream_close(fl);
		return false;
	}
	*eon = 0;
	eon = strstr(line, "\r");
	if (eon)
		*eon = 0;

	DEBUG_LOG(NAOMI, "+Loading naomi rom : %s\n", line);

	line = filestream_gets(fl, t, 512);
	if (!line)
	{
		filestream_close(fl);
		return false;
	}

	while (line)
	{
		static char filename[512];
		u32 addr, sz;
		if (sscanf(line, "\"%[^\"]\",%x,%x", filename, &addr, &sz) == 3)
		{
			/* A cartridge's addresses have 29 bits. A piece past them is
			 * not mapped: it would be mapped outside the range that is
			 * set aside for the cartridge, over whatever is there. */
			if (addr > 0x20000000 || sz > 0x20000000 - addr)
			{
				WARN_LOG(NAOMI, "Warning: .lst file: %s is outside the cartridge (%x, %x bytes)\n", filename, addr, sz);
				line = filestream_gets(fl, t, 512);
				continue;
			}
			if (*count == cap)
			{
				naomi_piece *more;
				cap = cap ? cap * 2 : 16;
				more = (naomi_piece *)realloc(*pieces, cap * sizeof(naomi_piece));
				if (more == NULL)
				{
					filestream_close(fl);
					free(*pieces);
					*pieces = NULL;
					*count = 0;
					return false;
				}
				*pieces = more;
			}
			strlcpy((*pieces)[*count].name, filename, sizeof((*pieces)[*count].name));
			(*pieces)[*count].start = addr;
			(*pieces)[*count].size = sz;
			(*count)++;
			*set_size += sz;
			if (*rom_size < addr + sz)
				*rom_size = addr + sz;
		}
		else if (line[0] != 0 && line[0] != '\n' && line[0] != '\r')
			WARN_LOG(NAOMI, "Warning: invalid line in .lst file: %s\n", line);

		line = filestream_gets(fl, t, 512);
	}
	filestream_close(fl);
	return true;
}

static bool naomi_cart_LoadRom(const char *file)
{
	/* (a piece of a list is beside the list) */
	static char piece[4096 + 512];
	naomi_piece *pieces = NULL;
	u32 count = 0, setsize = 0, RomSize, i;
	bool raw_bin_file = false;
	bool load_error = false;
	size_t folder_pos;
	const char *ext;
	u8 *RomPtr;

	INFO_LOG(NAOMI, "nullDC-Naomi rom loader v1.2\n");
	/* (the serial EEPROMs' default contents: a set may give the ROM board's) */
	naomi_serial_id_load(NULL);

	naomi_cart_Close();

	folder_pos = strlen(file) - 1;
	while (folder_pos > 1 && (file[folder_pos] != '\\' && file[folder_pos] != '/'))
		folder_pos--;
	folder_pos++;

	ext = path_get_extension(file);

	if (flat_archive && !naomi_FlatArchiveIs(file))
		naomi_FlatArchiveDrop();	/* one that was looked at and not loaded */

	if (naomi_IsArchive(ext))
	{
		/* A flat image in an archive (found when the machine was told), or a romset */
		if (naomi_FlatArchiveIs(file))
		{
			if (!naomi_FlatBios(flat_data, flat_len))
			{
				naomi_FlatArchiveDrop();
				return false;
			}
			/* The cartridge has the archive from here, and closes it */
			CurrentCartridge = archived_cart_open(flat_data, (u32)flat_len, flat_archive);
			flat_archive = NULL;
			naomi_FlatArchiveDrop();
			CurrentCartridge->ops->game_id(CurrentCartridge, naomi_game_id);
			NOTICE_LOG(NAOMI, "NAOMI GAME ID [%s]\n", naomi_game_id);
			return true;
		}
		return naomi_cart_LoadZip(file);
	}

	if (!nc_strcasecmp(ext, "lst"))
	{
		if (!naomi_ReadList(file, &pieces, &count, &RomSize, &setsize))
			return false;
	}
	else
	{
		/* BIN loading */
		int64_t whole_size;
		u32 file_size;
		RFILE *fp = filestream_open(file, RETRO_VFS_FILE_ACCESS_READ, RETRO_VFS_FILE_ACCESS_HINT_NONE);
		if (fp == NULL)
			return false;
		whole_size = filestream_get_size(fp);
		filestream_close(fp);
		/* (a size that is not known is no image; one past a cartridge's 29
		 * bits of address is read as far as those go) */
		if (whole_size <= 0)
			return false;
		file_size = whole_size > 0x20000000 ? 0x20000000 : (u32)whole_size;
		pieces = (naomi_piece *)malloc(sizeof(naomi_piece));
		if (pieces == NULL)
			return false;
		pieces[0].name[0] = '\0';	/* (the file itself) */
		pieces[0].start = 0;
		pieces[0].size = file_size;
		count = 1;
		setsize = file_size;
		RomSize = file_size;
		raw_bin_file = true;
	}

	INFO_LOG(NAOMI, "+%u romfiles, %.2f MB set size, %.2f MB set address space\n", (unsigned)count, setsize / 1024.f / 1024.f, RomSize / 1024.f / 1024.f);

	naomi_CloseFiles();

	RomCacheMapCount = count;
	RomCacheMap = (fd_t *)malloc((count ? count : 1) * sizeof(fd_t));
	if (RomCacheMap == NULL)
	{
		RomCacheMapCount = 0;
		free(pieces);
		return false;
	}
	/* (none is open yet: 0 is a file of the frontend's, and would be closed for one of these) */
	for (i = 0; i < count; i++)
		RomCacheMap[i] = INVALID_FD;

	/* Allocate space for the ram, so we are sure we have a segment of continuous ram */
	RomPtr = (u8 *)mem_region_reserve(NULL, RomSize);
	if (RomPtr == NULL)
	{
		/* The pieces would be mapped where their addresses in the
		 * cartridge are taken as the host's: over whatever is there. */
		ERROR_LOG(NAOMI, "-Cannot reserve %x bytes for the cartridge\n", RomSize);
		free(pieces);
		return false;
	}

	/* Create File Mapping Objects */
	for (i = 0; i < count; i++)
	{
		const char *t;
		fd_t RomCache;

		if (raw_bin_file)
			t = file;
		else
		{
			strlcpy(piece, file, folder_pos + 1 < sizeof(piece) ? folder_pos + 1 : sizeof(piece));
			strlcat(piece, pieces[i].name, sizeof(piece));
			t = piece;
		}

		if (strcmp(raw_bin_file ? file : pieces[i].name, "null") == 0)
		{
			RomCacheMap[i] = INVALID_FD;
			continue;
		}
#ifdef _WIN32
		RomCache = CreateFile(t, FILE_READ_ACCESS, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
#else
		RomCache = open(t, O_RDONLY);
#endif
		if (RomCache == INVALID_FD)
		{
			ERROR_LOG(NAOMI, "-Unable to read file %s: error %d\n", t, errno);
			RomCacheMap[i] = INVALID_FD;
			load_error = true;
			break;
		}

#ifdef _WIN32
		RomCacheMap[i] = CreateFileMapping(RomCache, 0, PAGE_READONLY, 0, pieces[i].size, 0);
		verify(CloseHandle(RomCache));
#else
		RomCacheMap[i] = RomCache;
		{
			/* A file shorter than the list says: the pages past its end
			 * cannot be read, and reading them stops the program. */
			struct stat st;
			if (fstat(RomCache, &st) != 0 || (((u64)st.st_size + 4095) & ~(u64)4095) < pieces[i].size)
			{
				ERROR_LOG(NAOMI, "-File %s is shorter than %x bytes\n", t, pieces[i].size);
				load_error = true;
				break;
			}
		}
#endif

		verify(RomCacheMap[i] != INVALID_FD);
	}

	/* Release the segment we reserved so we can map the files there */
#ifdef HOST_SWITCH
	/* (it is memory already there, which the files are read to) */
	if (load_error)
#endif
		mem_region_release(RomPtr, RomSize);

	/* (the files that were opened are closed with the cartridge, once:
	 * naomi_cart_Close()) */
	if (load_error)
	{
		free(pieces);
		return false;
	}

	/* Map the files into the segment of the ram that was reserved */
	for (i = 0; i < RomCacheMapCount; i++)
	{
		u8 *RomDest = RomPtr + pieces[i].start;

		if (RomCacheMap[i] == INVALID_FD)
		{
			if (RomDest != (u8 *)mem_region_reserve(RomDest, pieces[i].size))
			{
				ERROR_LOG(NAOMI, "-Mapping RAM FAILED @ %08x size %x\n", pieces[i].start, pieces[i].size);
				free(pieces);
				return false;
			}
		}
		else if (RomDest != (u8 *)mem_region_map_file((void *)(uintptr_t)RomCacheMap[i], RomDest, pieces[i].size, 0, false))
		{
			ERROR_LOG(NAOMI, "-Mapping ROM FAILED: %s @ %08x size %x\n", raw_bin_file ? file : pieces[i].name, pieces[i].start, pieces[i].size);
#ifdef HOST_SWITCH
			mem_region_release(RomPtr, RomSize);
#endif
			free(pieces);
			return false;
		}
	}
	free(pieces);

	INFO_LOG(NAOMI, "Mapped ROM Successfully !\n");

	/* (the BIOS goes by the image's header: after the image is there) */
	if (!naomi_FlatBios(RomPtr, RomSize))
	{
		mem_region_release(RomPtr, RomSize);
		return false;
	}

	CurrentCartridge = decrypted_cart_open(RomPtr, RomSize);
	CurrentCartridge->ops->game_id(CurrentCartridge, naomi_game_id);
	NOTICE_LOG(NAOMI, "NAOMI GAME ID [%s]\n", naomi_game_id);

	return true;
}

bool naomi_cart_SelectFile(void)
{
	if (!naomi_cart_LoadRom(game_data))
	{
	   ERROR_LOG(NAOMI, "Cannot load %s: error %d\n", game_data, errno);
	   return false;
	}

	INFO_LOG(NAOMI, "EEPROM file : %s\n", eeprom_file);

	return true;
}
