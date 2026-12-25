#ifndef PDC_PATCH_CRI_H
#define PDC_PATCH_CRI_H

#include "types.h"
#include "patch_manager.h"

struct Sh4Context;

/* Fast I/O Enhancements for a game whose files CRI's library reads
 * (ADXT Ver.5.66 with ADXF Ver.5.53, over the console's file library,
 * gdFs 1.08 and 1.09): patch_cri.c; docs/patch-ct.md, "Fast I/O
 * Enhancements". The games built with it have its code word for word but
 * for the addresses in it, which a title gives here. */
typedef struct pdc_cri
{
	u32 request;     /* gdFsReqRd32's look for a request under way: mov.l @(28,r3),r2 */
	u32 begun;       /* ADXF_ReadNw32 with its read begun, the interrupts masked:
	                  * mov.l (the unlock),r3 */
	u32 stream_step; /* the stream's step (adxstmf_stat_exec) */
	u32 file_step;   /* the file's step (adxf_ExecOne) */
	const u32 *loads;  /* where the game goes on after ADXF_ReadNw32, */
	size_t load_count; /* for its loads alone */
	u32 waited;      /* where gdFsRead goes on after gdFsReqRd32, and */
	u32 wait_load;   /* the game after gdFsRead: 0, 0 for none */
} pdc_cri_t;

/* The words the traps stand for */
#define PDC_CRI_REQUEST_OWN 0x5237u /* mov.l @(28,r3),r2 */
#define PDC_CRI_BEGUN_OWN   0xD341u /* mov.l @(0x104,pc),r3 */

/* The trap at pc: 1 when it is one of the library's two (cpu->pc set) */
int pdc_cri_trap(const pdc_cri_t *cri, u32 pc, struct Sh4Context *cpu);

/* bytes of main memory at the SH4's address of a word, in any region it
 * is seen in: NULL for any other; and a word of it */
u8 *pdc_cri_ram(u32 address, u32 bytes);
u32 pdc_cri_rd32(const u8 *p);

#endif
