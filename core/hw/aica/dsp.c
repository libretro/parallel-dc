#include "dsp.h"

/*
	DSP rec_v1

	Tries to emulate a guesstimation of the aica dsp, by directly emitting x86 opcodes.

	This was my first dsp implementation, as implemented for nullDC 1.0.3. 
	
	This was derived from a schematic I drew for the dsp, based on 
	liberal interpretation of known specs, the saturn dsp, digital 
	electronics assumptions, as well as "best-fitted" my typical 
	test game suite.


	Initial code by skmp, now part of the reicast project.
	See LICENSE & COPYRIGHT files further details
*/

DECL_ALIGN(4096) dsp_t dsp;

/* The delay memory's 16-bit floating point: bit 15 is the sign, bits 14 to
 * 11 the exponent (12 and up: a denormal, shifted as 11 is), bits 10 to 0
 * the mantissa. A program can read or write it at every other step, so both
 * ways are without a loop or a branch on what the sound is. */

/* Which way the highest bit is found: tools/aica/pack_run.sh tries each */
#define DSP_SCAN_PLAIN 0
#define DSP_SCAN_GNUC 1
#define DSP_SCAN_MSVC 2
#ifndef DSP_SCAN
#if defined(__GNUC__)
#define DSP_SCAN DSP_SCAN_GNUC
#elif defined(_MSC_VER) && _MSC_VER >= 1400
#define DSP_SCAN DSP_SCAN_MSVC
#else
#define DSP_SCAN DSP_SCAN_PLAIN
#endif
#endif

#if DSP_SCAN == DSP_SCAN_MSVC && defined(_MSC_VER)
#include <intrin.h>
#pragma intrinsic(_BitScanReverse)
#endif

/* the number of the highest bit set in @v, which has one */
static INLINE int highest_bit(u32 v)
{
#if DSP_SCAN == DSP_SCAN_GNUC
	return 31 - __builtin_clz(v);
#elif DSP_SCAN == DSP_SCAN_MSVC
	unsigned long bit;
	_BitScanReverse(&bit, v);
	return (int)bit;
#else
	int bit = 0;
	if (v >> 16) { v >>= 16; bit += 16; }
	if (v >> 8)  { v >>= 8;  bit += 8; }
	if (v >> 4)  { v >>= 4;  bit += 4; }
	if (v >> 2)  { v >>= 2;  bit += 2; }
	return bit + (int)(v >> 1);
#endif
}

u16 DYNACALL PACK(s32 val)
{
	const u32 v = (u32)val;
	/* how many bits below the sign are the same as it, 12 at the most */
	const int exponent = 23 - highest_bit(((v ^ (v << 1)) & 0xFFFFFF) | 0x800);
	const u32 mantissa = ((v << (exponent < 12 ? exponent : 11)) >> 11) & 0x7FF;

	return (u16)(((v >> 23) & 1) << 15 | (u32)exponent << 11 | mantissa);
}

const dsp_unpack_t dsp_unpack =
{
	{
		0x400000, 0x200000, 0x100000, 0x80000, 0x40000, 0x20000, 0x10000, 0x8000,
		0x4000, 0x2000, 0x1000, 0x800, 0, 0, 0, 0,
		-0x800000, -0x400000, -0x200000, -0x100000, -0x80000, -0x40000, -0x20000, -0x10000,
		-0x8000, -0x4000, -0x2000, -0x1000, -0x800, -0x800, -0x800, -0x800
	},
	{
		11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0, 0, 0, 0, 0,
		11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0, 0, 0, 0, 0
	}
};

s32 DYNACALL UNPACK(u16 val)
{
	const u32 kind = (u32)val >> 11;
	return dsp_unpack.base[kind] + (s32)(((u32)val & 0x7FF) << dsp_unpack.shift[kind]);
}

void DecodeInst(const u32 *IPtr, _INST *i)
{
	i->TRA = (IPtr[0] >> 9) & 0x7F;
	i->TWT = (IPtr[0] & 0x100) != 0;
	i->TWA = (IPtr[0] >> 1) & 0x7F;

	i->XSEL = (IPtr[1] & 0x8000) != 0;
	i->YSEL = (IPtr[1] >> 13) & 3;
	i->IRA = (IPtr[1] >> 7) & 0x3F;
	i->IWT = (IPtr[1] & 0x40) != 0;
	i->IWA = (IPtr[1] >> 1) & 0x1F;

	i->TABLE = (IPtr[2] & 0x8000) != 0;
	i->MWT = (IPtr[2] & 0x4000) != 0;
	i->MRD = (IPtr[2] & 0x2000) != 0;
	i->EWT = (IPtr[2] & 0x1000) != 0;
	i->EWA = (IPtr[2] >> 8) & 0x0F;
	i->ADRL = (IPtr[2] & 0x80) != 0;
	i->FRCL = (IPtr[2] & 0x40) != 0;
	i->SHIFT = (IPtr[2] >> 4) & 3;
	i->YRL = (IPtr[2] & 8) != 0;
	i->NEGB = (IPtr[2] & 4) != 0;
	i->ZERO = (IPtr[2] & 2) != 0;
	i->BSEL = (IPtr[2] & 1) != 0;

	i->NOFL = (IPtr[3] & 0x8000) != 0;
	i->MASA = (IPtr[3] >> 9) & 0x3f;
	i->ADREB = (IPtr[3] & 0x100) != 0;
	i->NXADR = (IPtr[3] & 0x80) != 0;
}
