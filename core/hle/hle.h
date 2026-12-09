#ifndef PDC_HLE_H
#define PDC_HLE_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

struct Sh4Context;

/* HLE Emulation: routines of the Katana SDK's libraries (and of the SH C
 * compiler's run-time library they come with) done in C on the host in
 * place of the SH4's code, wherever a game has them: docs/hle.md.
 *
 * A routine is known by its code, every byte of it but the literal words
 * the linker relocates (a FLIRT-style signature, kept here as a hash), at
 * the place the recompiler is about to compile from, and by its library's
 * version string in the game's memory. Nothing of the game's memory is
 * written: the recompiler compiles the routine's first instruction as the
 * trap (the Patch Manager's, PDC_PATCH_TRAP), and the block it makes of it
 * stands for the routine's every byte, so that a write to any of them
 * drops it as a write to compiled code does. The hook leaves memory,
 * registers, T, Q, M, FPSCR, FPUL, MACL and the stack words as the SH4's
 * code does, and returns to pr; where it does not take a call (memory it
 * does not reach as main memory) it does the routine's first instruction
 * and the SH4 goes on with the rest. */

/* On or off (the core option), for what is compiled from now on: the
 * caller has the recompiler forget what it has compiled */
void pdc_hle_set(int on);
int pdc_hle_on(void);

/* A game is loaded, or the machine reset: nothing known of its memory */
void pdc_hle_forget(void);

/* The recompiler is about to compile a block at pc (main memory, the MMU
 * off): nonzero if it is a routine HLE does, *bytes then how many bytes
 * from pc the routine's code and literals have (what the block is to
 * stand for), and *cycles the instructions the routine runs on its usual
 * path, which the block is charged (what the SH4's code takes with the
 * core's legacy timing, an instruction a cycle). The routine's first
 * instruction is then compiled as the trap. */
int pdc_hle_claim(u32 pc, u32 *bytes, u32 *cycles);

/* The trap run at pc (reios_trap(), after the Patch Manager's titles):
 * nonzero when it is a routine claimed here, cpu->pc then set */
int pdc_hle_trap(u32 pc, struct Sh4Context *cpu);

/* For the tests: the routines' table, and a claim against a given image
 * of memory (ram at SH4 address base, bytes long) with the version
 * strings looked for there */
typedef struct pdc_hle_sig
{
	const char *name;
	u16 first;      /* the first instruction, a quick refusal */
	u16 bytes;      /* code and literal pool */
	u32 hash_lo;    /* FNV-1a of the bytes from two bases, masked words as 0 */
	u32 hash_hi;
	u16 masked[4];  /* offsets of the relocated literal words, 0xFFFF none */
	u8  lib;        /* PDC_HLE_LIB_* */
	u8  hook;       /* PDC_HLE_HOOK_* */
	u8  cycles;     /* instructions run on the usual path */
} pdc_hle_sig_t;

enum
{
	PDC_HLE_LIB_SHC = 0,  /* the SH C compiler's run-time, as the Katana SDK links it */
	PDC_HLE_LIBS
};

enum
{
	PDC_HLE_HOOK_DIVLU = 0, /* unsigned 32-bit quotient, r1 / r0 */
	PDC_HLE_HOOK_DIVLS,     /* signed 32-bit quotient */
	PDC_HLE_HOOK_MODLU,     /* unsigned 32-bit remainder */
	PDC_HLE_HOOK_MODLS,     /* signed 32-bit remainder */
	PDC_HLE_HOOK_DIVWS,     /* signed 16-bit quotient */
	PDC_HLE_HOOKS
};

size_t pdc_hle_sigs(const pdc_hle_sig_t **sigs);

/* the signature's hash of @bytes at @code (the masked words as 0) */
void pdc_hle_hash(const u8 *code, const pdc_hle_sig_t *sig, u32 *lo, u32 *hi);

/* A routine's work on a context and main memory (ram, the whole of it,
 * mask RAM_SIZE - 1), as the trap does it: whether it took the call. For
 * the tests. */
int pdc_hle_run(unsigned hook, u32 entry, struct Sh4Context *cpu, u8 *ram, u32 mask);

#ifdef __cplusplus
}
#endif

#endif
