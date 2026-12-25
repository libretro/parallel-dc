#include "patch_cri.h"
#include "hw/sh4/sh4_if.h"

/* A load through CRI's file library finished in the call (patch_cri.h;
 * docs/patch-ct.md, "Fast I/O Enhancements").
 *
 * ADXF_ReadNw32 begins a read and returns; the library's servers take it
 * on one step a vertical blank: a request to the drive for 32 sectors,
 * then what it read and the next request. Two traps:
 * - in ADXF_ReadNw32 with the read begun, called for one of the game's
 *   loads: the library's own steps of that file are called from there
 *   until it has all of it (or a step leaves its request to the drive,
 *   and the vertical blank goes on from there as ever);
 * - in gdFsReqRd32, called by such a step (or by gdFsRead for a load):
 *   the sectors come from the image at once, and the handle is left as
 *   the library's server leaves it when the drive has done. It does not
 *   ask for the drive, so a stream's request under way is no hindrance.
 * Whose call it is is read from the return addresses on the stack:
 * nothing is kept on the host or in the game's memory, and streams never
 * qualify. */

/* The file library's handle */
#define GDFS_FAD      8u    /* its file's first sector */
#define GDFS_SIZE     16u   /* sectors */
#define GDFS_PLACE    20u   /* the next sector's place */
#define GDFS_BYTES    24u   /* what the last read brought */
#define GDFS_SECTORS  28u   /* what the last read asked for */
#define GDFS_END      36u   /* a function to call at a read's end */
#define GDFS_ID       60u   /* the request's number, 0 for none */
#define GDFS_DOING    72u   /* 16 bits: what is under way, 0 nothing */
#define GDFS_READ     74u   /* 16 bits: 2 read */
#define GDFS_DMA      78u   /* 16 bits: 1 by DMA */
#define GDFS_STATUS   80u   /* 16 bits: 1 done */
#define GDFS_LENGTH   84u

/* ADXF's handle: +1 its status, +2 set for a queue of the caller's, +4
 * its stream. The stream: +1 its status, +2 a request under way, +8 the
 * file library's handle */
#define ADXF_LENGTH   48u
#define STREAM_LENGTH 100u
#define CRI_READING   2u

/* gdFsReqRd32's end with the sectors asked for in r13, from its look for
 * a request under way; what it has on the stack there (a word of its own,
 * then pr, five registers); and the place in the stream's step after its
 * call, and that step's own pr below its variables */
#define REQUEST_END   0xB0u
#define REQUEST_FRAME 28u
#define STEP_ASKED    0x134u
#define STEP_VARS     20u

static u32 rd16(const u8 *p)
{
	return (u32)p[0] | (u32)p[1] << 8;
}

u32 pdc_cri_rd32(const u8 *p)
{
	return rd16(p) | rd16(p + 2) << 16;
}

static void wr16(u8 *p, u32 v)
{
	p[0] = (u8)v;
	p[1] = (u8)(v >> 8);
}

static void wr32(u8 *p, u32 v)
{
	wr16(p, v);
	wr16(p + 2, v >> 16);
}

u8 *pdc_cri_ram(u32 address, u32 bytes)
{
	const u32 region = address >> 29;

	if ((region != 0 && region != 4 && region != 5) || (address & 0x1C000003u) != 0x0C000000u
			|| (address & 0x01FFFFFFu) > RAM_SIZE - bytes)
		return NULL;
	return pdc_patch_ram(0x8C000000u | (address & 0x01FFFFFFu));
}

static int same(u32 a, u32 b)
{
	return ((a ^ b) & 0x1FFFFFFFu) == 0;
}

/* a word of the stack is this address */
static int back_to(u32 sp, u32 address)
{
	const u8 *p = pdc_cri_ram(sp, 4);

	return p && address && same(pdc_cri_rd32(p), address);
}

/* gdFsReqRd32 (r14 the handle, r13 sectors, r6 where to), its checks of
 * the handle made: whether the read was done */
static int request(const pdc_cri_t *cri, Sh4Context *cpu)
{
	const u32 sp = cpu->r[15], to = cpu->r[6];
	u8 *h = pdc_cri_ram(cpu->r[14], GDFS_LENGTH);
	u32 n = cpu->r[13], place, size;

	if (!pdc_patch_fast_io() || !h)
		return 0;
	if (!(back_to(sp + 4, cri->stream_step + STEP_ASKED)
				&& back_to(sp + REQUEST_FRAME + STEP_VARS, cri->begun))
			&& !(back_to(sp + 4, cri->waited) && back_to(sp + REQUEST_FRAME, cri->wait_load)))
		return 0;
	place = pdc_cri_rd32(h + GDFS_PLACE);
	size  = pdc_cri_rd32(h + GDFS_SIZE);
	/* (what the routine refuses, or answers without a read, is its own) */
	if ((to & 31u) || pdc_cri_rd32(h + GDFS_ID) || pdc_cri_rd32(h + GDFS_END) || rd16(h + GDFS_DMA) != 1
			|| place >= size || n == 0 || n > 0x4000u)
		return 0;
	if (n > size - place)
		n = size - place;
	if (!pdc_patch_fast_io_read(to, pdc_cri_rd32(h + GDFS_FAD), place * 2048u, n * 2048u))
		return 0;
	wr32(h + GDFS_PLACE, place + n);
	wr32(h + GDFS_BYTES, n * 2048u);
	wr32(h + GDFS_SECTORS, n);
	wr16(h + GDFS_DOING, 0);
	wr16(h + GDFS_READ, 2);
	wr16(h + GDFS_STATUS, 1);
	cpu->r[13] = n;
	return 1;
}

/* ADXF_ReadNw32 (r14 the file), its read begun: the next step to call, 0
 * for none */
static u32 step(const pdc_cri_t *cri, u32 pc, const Sh4Context *cpu, u32 *of)
{
	const u8 *file = pdc_cri_ram(cpu->r[14], ADXF_LENGTH), *stream, *h;
	size_t i;

	if (!pdc_patch_fast_io() || !file || file[1] != CRI_READING || file[2] != 0)
		return 0;
	for (i = 0; i < cri->load_count && !back_to(cpu->r[15] + 4, cri->loads[i]); i++)
		;
	if (i == cri->load_count)
		return 0;
	*of    = pdc_cri_rd32(file + 4);
	stream = pdc_cri_ram(*of, STREAM_LENGTH);
	if (!stream)
		return 0;
	if (stream[1] != CRI_READING)
	{
		*of = cpu->r[14];
		return cri->file_step;
	}
	/* (come back from a step that asked for nothing, or whose request the
	 * drive has: the vertical blank goes on) */
	if (same(cpu->pr, pc))
	{
		h = pdc_cri_ram(pdc_cri_rd32(stream + 8), GDFS_LENGTH);
		if (stream[2] == 0 || !h || rd16(h + GDFS_STATUS) != 1)
			return 0;
	}
	return cri->stream_step;
}

int pdc_cri_trap(const pdc_cri_t *cri, u32 pc, Sh4Context *cpu)
{
	const u32 region = pc & 0xE0000000u;

	if (same(pc, cri->request))
	{
		if (request(cri, cpu))
			cpu->pc = pc + REQUEST_END;
		else
		{
			const u8 *p = pdc_cri_ram(cpu->r[3] + 28, 4);

			cpu->r[2] = p ? pdc_cri_rd32(p) : 0;
			cpu->pc   = pc + 2;
		}
		return 1;
	}
	if (same(pc, cri->begun))
	{
		u32 of        = 0;
		const u32 fn = step(cri, pc, cpu, &of);

		if (fn)
		{
			cpu->r[4] = of;
			cpu->pr   = pc;
			cpu->pc   = region | (fn & 0x1FFFFFFFu);
		}
		else
		{
			const u8 *p = pdc_cri_ram(((pc + 4u) & ~3u) + (PDC_CRI_BEGUN_OWN & 0xFFu) * 4u, 4);

			cpu->r[3] = p ? pdc_cri_rd32(p) : 0;
			cpu->pc   = pc + 2;
		}
		return 1;
	}
	return 0;
}
