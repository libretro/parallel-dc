#ifndef PDC_PATCH_MANAGER_H
#define PDC_PATCH_MANAGER_H

#include <stddef.h>
#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

struct Sh4Context;

/* The Patch Manager: enhancement patches built into the core for the
 * discs it knows, offered as core options while one of them runs.
 *
 * FPS Unlock raises the emulated vertical blank to the chosen rate
 * (spg_set_unlock_hz()) and the SH4's speed with it
 * (sh4_set_cycle_percent()), and writes the game's own program so that it
 * steps as far a second as it does at its own rate. */

/* One write, made at each vertical blank while what is there differs.
 * bits is 8, 16 or 32; address is the SH4's (0x8Cxxxxxx). */
typedef struct pdc_patch_write
{
	u32 address;
	u32 value;
	u8  bits;
} pdc_patch_write_t;

typedef struct pdc_patch_title
{
	/* IP.BIN's product number and version, without the spaces after */
	const char *product;
	const char *version;
	/* the FPS Unlock option's key, without the core's prefix; NULL for a
	 * title with Code Optimizations alone (its fps_unlock has no rate) */
	const char *option;
	/* The writes of FPS Unlock at fps (60, 90, 120) and how many. NULL
	 * and 0 for a rate there is none for. At 0, off, the game's own words
	 * at the places of its program the option patches (never a variable
	 * the game writes itself): they put a state right that was saved with
	 * the option on. */
	const pdc_patch_write_t *(*fps_unlock)(unsigned fps, size_t *count);
	/* The SH4's speed FPS Unlock needs at fps, in percent of its own:
	 * the game runs a turn of its loop in less emulated time. */
	unsigned (*cpu_percent)(unsigned fps);
	/* The game's idle loops (its waits for the vertical blank and the
	 * like, spun by the SH4) rewritten to wait without spinning: the
	 * writes when on, the game's own words at the same places when not,
	 * and how many. NULL (the member, or what it returns) for none.
	 * FPS Unlock and Code Optimizations both include them: the manager
	 * takes them once, whichever of the two is on, and no other table of
	 * the title may write a place of theirs. */
	const pdc_patch_write_t *(*idle_loops)(int on, size_t *count);
	/* the Code Optimizations option's key, without the core's prefix;
	 * NULL for a title with nothing for it */
	const char *option_code;
	/* Called at each vertical blank after the writes, with the machine
	 * standing still, for what a table of writes cannot do: with FPS
	 * Unlock on, or Expansion RAM Enhancements in force (fps 0 with FPS
	 * Unlock off). May be NULL.
	 * Reads and writes main memory with pdc_patch_ram(). */
	void (*vblank)(unsigned fps);
	/* Called when the game's program, as patched, writes value to the
	 * patch port (PDC_PATCH_PORT): the title's own code asking for what
	 * neither a write nor the vertical blank's hook can do, at a place of
	 * its own choosing in the game's turn. On the emulation thread, with
	 * the SH4 between two instructions. May be NULL. */
	void (*call)(unsigned fps, u32 value);
	/* Called when the SH4 runs the trap opcode (PDC_PATCH_TRAP) at pc,
	 * where the title's writes put it, with the SH4's registers in cpu:
	 * what a call of the game's is sent to, so that C runs in the middle
	 * of a frame. It sets cpu->pc, where the SH4 goes on, and returns nonzero;
	 * 0 for a pc that is not one of its own. fps is 0 with FPS Unlock
	 * off: a state saved with it on may still be on its way to a trap.
	 * May be NULL. */
	int (*trap)(unsigned fps, u32 pc, struct Sh4Context *cpu);
	/* Called before a state is saved: what the title has changed in main
	 * memory for the picture being drawn only is put back. May be NULL. */
	void (*settle)(void);
	/* Called when a state has been loaded, at every setting of the
	 * option (fps is 0 with it off): whatever the title keeps on the
	 * host about the game's memory (copies of the last steps, lists of
	 * words to put back, counts) is of another time and is dropped, so
	 * nothing of it is written into the state's game. A frontend that
	 * runs ahead loads a state every frame. May be NULL only for a title
	 * that keeps nothing. */
	void (*loaded)(unsigned fps);
	/* Whether the game's program is in main memory where the title's
	 * tables expect it (the BIOS has loaded it; a title looks at words
	 * of the program no table of its writes): every table of the title,
	 * at every setting (the game's own words, the idle loops' too), is
	 * written only while it says so, and vblank() is called only then.
	 * Before the game's program is loaded the BIOS, or a program the
	 * disc runs first, has that memory. NULL for the tests' title alone:
	 * its table is written from power-on. */
	int (*ready)(void);
	/* the Graphics Enhancements option's key, without the core's prefix;
	 * NULL for a title with nothing for it */
	const char *option_gfx;
	/* The writes of Graphics Enhancements at value (1 and up, the
	 * option's values after OFF, in order), and how many; at 0, the
	 * game's own words at the same places. They change what is drawn
	 * and nothing the game steps. Written at every setting, and only
	 * while ready() says so. */
	const pdc_patch_write_t *(*gfx)(unsigned value, size_t *count);
	/* the Widescreen option's key, without the core's prefix; NULL for a
	 * title with nothing for it */
	const char *option_wide;
	/* The writes of Widescreen at value (PDC_PATCH_WIDE_16_9 and on), and
	 * how many; at 0, the game's own words at the same places. The game
	 * draws the wider view, and the core shows it at that shape
	 * (pdc_patch_manager_wide()). Like Graphics Enhancements' they change
	 * what is drawn and nothing the game steps. */
	const pdc_patch_write_t *(*wide)(unsigned value, size_t *count);
	/* Whether the game's program is in main memory where the Widescreen
	 * table expects it, where that is not ready()'s answer: the table,
	 * at every setting, is written only while it says so. NULL: as
	 * ready() says. */
	int (*wide_ready)(void);
	/* the Expansion RAM Enhancements option's key, without the core's
	 * prefix; NULL for a title with nothing for it. On, the machine is
	 * made with a NAOMI's memory (32 MB main, 16 MB video: decided
	 * before it is, pdc_patch_manager_xram_wanted()) */
	const char *option_xram;
	/* The writes of Expansion RAM Enhancements on (1), and how many; at
	 * 0, the game's own words at the same places. In force only on a
	 * machine with the memory. Written at every setting, and only while
	 * ready() says so. */
	const pdc_patch_write_t *(*xram)(unsigned value, size_t *count);
	/* The rest of Code Optimizations: the game's own routines sent to
	 * faster ones (a trap, whose hook does the routine's work), the
	 * writes when on, the game's own words at the same places when not,
	 * and how many. In force with Code Optimizations or FPS Unlock, as
	 * the idle loops are, and written once; only while ready() says so.
	 * The hook keeps nothing and writes no code: its pages are not told
	 * (pdc_patch_manager_hooked()). NULL for none. */
	const pdc_patch_write_t *(*code)(int on, size_t *count);
	/* With FPS Unlock on, whether the render the game starts now is to be
	 * shown or the picture before kept, by what is in main memory now.
	 * May be NULL. */
	int (*held)(void);
	/* the Fast I/O Enhancements option's key, without the core's prefix;
	 * NULL for a title with nothing for it */
	const char *option_fast_io;
	/* The writes of Fast I/O Enhancements on (1): traps where the game's
	 * loads are made, whose hook (trap) does a load at once, in the call,
	 * from the image (pdc_patch_fast_io_read()); at 0, the game's own
	 * words at the same places. In force only with a disc that is an
	 * image whose files are known. Written at every setting, and only
	 * while ready() says so. The hook asks pdc_patch_fast_io() at every
	 * call, and where it says no (or the read cannot be made so) runs
	 * the game's own routine. */
	const pdc_patch_write_t *(*fast_io)(unsigned value, size_t *count);
} pdc_patch_title_t;

/* Member order: product, version, option, fps_unlock, cpu_percent,
 * idle_loops, option_code, vblank, call, trap, settle, loaded, ready,
 * option_gfx, gfx, option_wide, wide, wide_ready, option_xram, xram, code,
 * held, option_fast_io, fast_io.
 * A title with a vblank, call or trap hook has settle and loaded.
 *
 * The code that writes the port or holds the trap opcode is in a page
 * one of the title's tables writes a word of (pdc_patch_manager_hooked()),
 * and nowhere else may a hook
 * change a word the code that called it goes on to read from its own
 * page. */

/* The patch port: the SH4's H-UDI data register, which no Dreamcast has
 * anything behind. A 32-bit write to it from a patched game is passed to
 * the title's call(). */
#define PDC_PATCH_PORT 0xFFF00008u

/* The opcode a title's trap is called by: the HLE BIOS's (reios.h) */
#define PDC_PATCH_TRAP 0x085B

/* The titles, each in a file of its own (patch_<title>.c) */
extern const pdc_patch_title_t pdc_patch_title_jgr;
extern const pdc_patch_title_t pdc_patch_title_sc;
extern const pdc_patch_title_t pdc_patch_title_ika;
extern const pdc_patch_title_t pdc_patch_title_ct;
extern const pdc_patch_title_t pdc_patch_title_chu;
extern const pdc_patch_title_t pdc_patch_title_doa2;

/* The pictures a second of an FPS Unlock option's value: 60, 90, 120, or
 * 0 for off and for anything else. */
unsigned pdc_patch_manager_fps(const char *value);

/* How many titles there are, and title index (NULL past the last) */
size_t pdc_patch_manager_titles(void);
const pdc_patch_title_t *pdc_patch_manager_title(size_t index);

/* The title the disc with this product number and version (as they are
 * in IP.BIN, spaces after them or not) is a pressing of, NULL for a disc
 * without patches or another pressing of one. */
const pdc_patch_title_t *pdc_patch_manager_find(const char *product,
		size_t product_len, const char *version, size_t version_len);

/* The disc in the drive is found, its FPS Unlock set to fps (0 for off)
 * and its Code Optimizations on or off: the vertical blank's rate and
 * the SH4's speed are set for it. What the two options share (the idle
 * loops) is in force once if either is on. Called with the machine
 * standing still, before it runs. Returns the rate in force, 0 for
 * none. */
unsigned pdc_patch_manager_start(unsigned fps, int code_optimizations);

/* The value of the Graphics Enhancements option (0 for off) the next
 * _start puts in force, for a title that has it */
void pdc_patch_manager_set_gfx(unsigned value);

/* The value of the Graphics Enhancements option in force (after _start) */
unsigned pdc_patch_manager_gfx(void);

/* The shapes a Widescreen option offers, its values after OFF */
#define PDC_PATCH_WIDE_16_9 1
#define PDC_PATCH_WIDE_21_9 2
#define PDC_PATCH_WIDE_32_9 3

/* A Widescreen option's value ("16:9", "21:9", "32:9") as one of those,
 * 0 for off and for anything else */
unsigned pdc_patch_manager_wide_value(const char *value);

/* The value of the Widescreen option (0 for off) the next _start puts in
 * force, for a title that has it */
void pdc_patch_manager_set_wide(unsigned value);

/* The shape the picture is drawn at for the Widescreen in force (after
 * _start), 0 for none: the core then shows it that wide, the game's 4:3
 * in the middle of it */
unsigned pdc_patch_manager_wide(void);

/* Main memory and video memory a machine with Expansion RAM has */
#define PDC_PATCH_XRAM_RAM  (32u * 1024u * 1024u)
#define PDC_PATCH_XRAM_VRAM (16u * 1024u * 1024u)

/* Whether the title with this product number and version (as in IP.BIN)
 * has Expansion RAM Enhancements, and it is wanted (@on, its option):
 * the machine is then made with a NAOMI's memory. Before it is made. */
int pdc_patch_manager_xram_wanted(const char *product, size_t product_len,
		const char *version, size_t version_len, int on);

/* The value of Expansion RAM Enhancements (0 for off) the next _start
 * puts in force, for a title that has it and a machine with the memory */
void pdc_patch_manager_set_xram(unsigned value);

/* The value of Expansion RAM Enhancements in force (after _start) */
unsigned pdc_patch_manager_xram(void);

/* The value of Fast I/O Enhancements (0 for off, 1 for on; 2 and up a
 * title's own for its tests, which no option a frontend is told of
 * gives) the next _start puts in force, for a title that has it and a
 * disc whose files are known */
void pdc_patch_manager_set_fast_io(unsigned value);

/* The value of Fast I/O Enhancements in force (after _start) */
unsigned pdc_patch_manager_fast_io(void);

/* Whether a load may be done at once now: Fast I/O Enhancements in force
 * and the disc in the drive now an image whose files are known (not a
 * real disc in a drive, not a disc without a directory: a disc put in
 * while the game runs is another disc). A title's hook asks at every
 * call. */
int pdc_patch_fast_io(void);

/* For the tests alone, in place of _start for a disc that is no title's:
 * the vertical blank at fps and the SH4 at percent with nothing written,
 * or with hook the tests' own title, whose call() makes the word the
 * program names to the port one more (tools/patch/fps_unlock_run.sh).
 * No option a frontend is told of leads here. */
unsigned pdc_patch_manager_start_test(unsigned fps, unsigned percent, int hook);

/* The words the tables in force write, each told, where the title has a
 * hook its own code in the game calls (the port, the trap) and FPS
 * Unlock is on; none otherwise (after _start). The hook runs in the
 * middle of a block of that code and writes words the block goes on to
 * read: the recompiler compiles those pages as written to
 * (bm_HostPage()). */
void pdc_patch_manager_hooked(void (*tell)(u32 address));

/* Whether the idle loops' writes are in force (after _start) */
int pdc_patch_manager_idle_loops(void);

/* Whether the title's code table (its routines sent to faster ones) is
 * in force (after _start): its hook does the routine's work then, and
 * runs the game's own routine otherwise */
int pdc_patch_manager_code(void);

/* The title of the disc in the drive, NULL for none (after _start) */
const pdc_patch_title_t *pdc_patch_manager_current(void);

/* A state has been loaded, with the machine standing still. With FPS
 * Unlock off the game's own words are written now, before the state's
 * program runs a turn made for a title's code that is no longer there
 * (a state saved with the option on). With it on they are written at
 * the next vertical blank as ever, where a title's turn expects them.
 * Returns whether a word was written: the caller then has the
 * recompiler forget its code. */
int pdc_patch_manager_loaded(void);

/* The writes, at a vertical blank, on the emulation thread */
void pdc_patch_manager_vblank(void);
/* With FPS Unlock on, the title's held(): the render the game starts now
 * is not shown, and the picture before stays (rend_start_render()) */
int pdc_patch_manager_held(void);

/* A write to the patch port, from the SH4's registers (sh4_mmr.c) */
void pdc_patch_manager_call(u32 value);
/* The trap opcode run at pc, not the HLE BIOS's own (reios_trap()):
 * nonzero when the title of the disc in the drive has taken it. */
int pdc_patch_manager_trap(u32 pc, struct Sh4Context *cpu);

/* Whether a table of the title in force writes a word at an address from
 * lo up to hi (not included): HLE Emulation leaves such a routine to the
 * title (hle/hle.h) */
int pdc_patch_manager_writes_in(u32 lo, u32 hi);

/* A state is about to be saved */
void pdc_patch_manager_settle(void);

/* Main memory at an SH4 address (0x8Cxxxxxx), for a title's vblank().
 * Code must not be written through it: the recompilers do not see it. */
u8 *pdc_patch_ram(u32 address);

/* Video memory at an offset of its 64-bit area, and sound memory at an
 * offset, @bytes of it, for a title's hooks: NULL where the machine has
 * less. (Memory a game never uses, kept in a state with the rest.) */
u8 *pdc_patch_vram(u32 offset, u32 bytes);
u8 *pdc_patch_aram(u32 offset, u32 bytes);

/* The SH4's store queues, for a title's trap, as its stores and pref use
 * them with the MMU not emulated in full: pdc_patch_sq(), their 64 bytes
 * (a store to 0xE0000000-0xE3FFFFFF writes from byte (address & 63) on),
 * or NULL where they are not used so; pdc_patch_sq_send(address), what a
 * pref of such an address does (with MMUCR.AT on, sent where the UTLB's
 * entries for the store queues say, as the SH4's own pref is: nothing is
 * raised). Set by sh4_mmr.c; NULL in a build that has no SH4. */
extern u8 *(*pdc_patch_sq)(void);
extern void (*pdc_patch_sq_send)(u32 address);

/* The emulated time a title's trap did the game's work of, in the SH4's
 * cycles (the recompilers': one an instruction, none for the FPU's), so
 * that what the game does next it does when it would have: the devices go
 * on, whole time slices, and an interrupt they raise comes at the end of
 * the one under way. The last thing a trap does, its registers and pc set.
 * Nothing is kept: the part of a slice left over is counted or not by how
 * far the SH4 is into its own. Set by sh4_mmr.c; NULL in a build that has
 * no SH4. */
extern void (*pdc_patch_spend)(u32 cycles);

/* Blocks of 32 bytes to the tile accelerator's input, as the game's own
 * store queue or a DMA to it gives them: for a title's call() alone,
 * which runs as the game's store to the patch port does. Set by the
 * PowerVR (libPvr_Reset()); NULL in a build that has none. */
extern void (*pdc_patch_ta)(u32 *blocks, u32 count);

/* What the tile accelerator has been given of the list it is being
 * given now: how many blocks of 32 bytes, and where they are (*blocks;
 * NULL, and 0, while it is given none). The same blocks are where they
 * were for as long as that list is given. Set as pdc_patch_ta is. */
extern u32 (*pdc_patch_ta_input)(const u32 **blocks);

/* Blocks kept for a later turn in video memory, in a state with the rest
 * of it: at the top of where the console's tile accelerator puts the
 * parameters of the frame being written (TA_ISP_BASE to TA_ISP_LIMIT),
 * which this one's never writes, clear of the background's parameters and
 * the region array. Returns whether they fit; *where (the chip's 32-bit
 * view) and *sum are what pdc_patch_ta_kept() takes. Set as pdc_patch_ta
 * is. */
extern int (*pdc_patch_ta_keep)(const u32 *blocks, u32 count, u32 *where, u32 *sum);

/* Those blocks to the tile accelerator's input, as pdc_patch_ta() gives
 * them, if they are still what was kept (their sum): whether they were */
extern int (*pdc_patch_ta_kept)(u32 where, u32 count, u32 sum);

/* For a title's vblank(): @n sectors (2048 bytes) of the disc from @fad
 * read to @to, nonzero once read (with no disc, what the drive gives: a
 * title checks what it reads; set by the GD-ROM drive, NULL in a build
 * that has none); and video memory from @offset (its
 * 64-bit area), @bytes of it, about to be written, whatever was made
 * from it made again (set by the PowerVR; NULL in a build that has none) */
extern int (*pdc_patch_disc_read)(u8 *to, u32 fad, u32 n);
extern void (*pdc_patch_vram_write)(u32 offset, u32 bytes);

/* ---- The disc's files (patch_disc.c) ----
 *
 * The directory of the disc in the drive (ISO9660), read once from the
 * image when the disc is put in (the core's start, a disc changed, a
 * state's disc put back): nothing is read or allocated for it during
 * play, and it is not in a state (the same disc gives the same list). */
#define PDC_PATCH_FILE_ROOT 0xFFFFu
typedef struct pdc_patch_file
{
	u32 fad;        /* its first sector */
	u32 size;       /* bytes */
	u16 parent;     /* the directory it is in (pdc_patch_disc_file()'s
	                 * index), PDC_PATCH_FILE_ROOT for the root */
	u8  dir;        /* a directory */
	char name[41];  /* upper case, without its version (";1") */
} pdc_patch_file_t;

/* The core's, when a disc is put in: @read gives sector @fad's 2048 bytes
 * of user data (nonzero when read); the volume begins at @volume_fad (a
 * GD-ROM's high-density area, 45150; a CD's last session) and the disc
 * ends before @end_fad; @real, a real disc in a drive, which has no
 * list: every read of such a disc is the emulated drive's. And when the
 * disc is taken out. */
void pdc_patch_disc_opened(int (*read)(void *from, u8 *to, u32 fad), void *from,
		u32 volume_fad, u32 end_fad, int real);
void pdc_patch_disc_closed(void);

/* How many files and directories the disc has (0: no list), file @index
 * (NULL past the last), the file at @path ("DIR/NAME.EXT", in any case;
 * NULL for none) and the file sector @fad is in (NULL for none) */
size_t pdc_patch_disc_files(void);
const pdc_patch_file_t *pdc_patch_disc_file(size_t index);
const pdc_patch_file_t *pdc_patch_disc_find(const char *path);
const pdc_patch_file_t *pdc_patch_disc_at(u32 fad);

/* For a title's fast_io(), as the content starts: sector @fad's 2048
 * bytes from the image to @to, through what the list was made with
 * (nonzero when read; 0 with no list) */
int pdc_patch_disc_sector(u8 *to, u32 fad);

/* A title's Fast I/O read: @bytes of the disc from byte @offset of sector
 * @fad on (any offset; any length) to main memory at @address (the SH4's,
 * any region), in one copy from the image, inside the call. Nonzero when
 * done; 0, with nothing written, where pdc_patch_fast_io() says no, the
 * sectors are not the volume's or the memory is not main memory: the
 * hook then runs the game's own routine. (pdc_patch_disc_read does the
 * reading.) */
int pdc_patch_fast_io_read(u32 address, u32 fad, u32 offset, u32 bytes);

#ifdef __cplusplus
}
#endif

#endif
