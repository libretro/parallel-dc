/* The sound chip's DSP's floating point, PACK() and UNPACK()
 * (core/hw/aica/dsp.c), on every input against the definition they had
 * before they were written without a loop: every 16-bit word, and every
 * 24-bit value, once as the DSP has it (the sign above it) and once with
 * anything above it. Built with PACK_INLINE, what is run is the code the
 * x86-64 compiler puts in a program in their place (dsp_x64.c).
 * tools/aica/pack_run.sh builds it for each way there is. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "hw/aica/dsp.h"

#ifdef PACK_INLINE
#include "../../core/hw/aica/dsp_x64.c"
#include <sys/mman.h>

unsigned ARAM_SIZE = 2 * 1024 * 1024;
unsigned ARAM_MASK = 2 * 1024 * 1024 - 1;
DSPData_struct *DSPData;
VArray2 aica_ram;
bool vmem_platform_prepare_jit_block(void *code_area, unsigned size, void **code_area_rwx)
{
   (void)code_area;
   (void)size;
   (void)code_area_rwx;
   return false;
}

static u32 (*run_unpack)(u32);
static u32 (*run_pack)(u32);
#define NEW_UNPACK(v) ((s32)run_unpack(v))
#define NEW_PACK(v) ((u16)run_pack((u32)(v)))

static int setup(void)
{
   u8 *code = (u8 *)mmap(NULL, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
   x86_emit e;

   if (code == (u8 *)MAP_FAILED)
      return 1;
   x86_init(&e, code, 2048);
   x86_mov_rr(&e, X86_EAX, X86_EDI);
   gen_unpack(&e);
   x86_ret(&e);
   run_unpack = (u32 (*)(u32))(uintptr_t)code;
   x86_init(&e, code + 2048, 2048);
   x86_mov_rr(&e, X86_EDX, X86_EDI);
   gen_pack(&e);
   x86_ret(&e);
   run_pack = (u32 (*)(u32))(uintptr_t)(code + 2048);
   return 0;
}
#else
#define NEW_UNPACK(v) UNPACK((u16)(v))
#define NEW_PACK(v) PACK(v)
static int setup(void) { return 0; }
#endif

retro_log_printf_t log_cb;
void os_DebugBreak(void) { abort(); }

static u16 old_pack(s32 val)
{
   const int sign = (val >> 23) & 0x1;
   u32 temp = ((u32)val ^ ((u32)val << 1)) & 0xFFFFFF;
   int exponent = 0;
   int k;

   for (k = 0; k < 12; k++)
   {
      if (temp & 0x800000)
         break;
      temp <<= 1;
      exponent += 1;
   }
   if (exponent < 12)
      val = (s32)((u32)val << exponent);
   else
      val = (s32)((u32)val << 11);
   val = (val >> 11) & 0x7FF;
   val |= sign << 15;
   val |= exponent << 11;
   return (u16)val;
}

static s32 old_unpack(u16 val)
{
   const int sign = (val >> 15) & 0x1;
   int exponent = (val >> 11) & 0xF;
   const int mantissa = val & 0x7FF;
   s32 uval = mantissa << 11;

   uval |= sign << 22;
   if (exponent > 11)
      exponent = 11;
   else
      uval ^= 1 << 22;
   uval |= sign << 23;
   uval = (s32)((u32)uval << 8);
   uval >>= 8;
   uval >>= exponent;
   return uval;
}

int main(void)
{
   u32 i, wrong = 0;

   if (setup())
   {
      printf("no memory to run code in\n");
      return 1;
   }
   for (i = 0; i < 0x10000; i++)
      if (NEW_UNPACK(i) != old_unpack((u16)i) && wrong++ < 5)
         printf("UNPACK(%04x) = %08x, not %08x\n", (unsigned)i,
               (unsigned)NEW_UNPACK(i), (unsigned)old_unpack((u16)i));
   for (i = 0; i < 0x1000000; i++)
   {
      const s32 v = (s32)(i << 8) >> 8;
      const s32 above = (s32)(i | (i * 2654435761u & 0xFF000000u));
      const u16 is = old_pack(v);

      if (NEW_PACK(v) != is && wrong++ < 5)
         printf("PACK(%08x) = %04x, not %04x\n", (unsigned)v, (unsigned)NEW_PACK(v), (unsigned)is);
      if (NEW_PACK(above) != is && wrong++ < 5)
         printf("PACK(%08x) = %04x, not %04x\n", (unsigned)above, (unsigned)NEW_PACK(above), (unsigned)is);
   }
   printf(wrong ? "%u wrong\n" : "as defined\n", (unsigned)wrong);
   return wrong != 0;
}
