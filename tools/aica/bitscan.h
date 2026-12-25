/* MSVC's _BitScanReverse(), for a compiler without it: pack_run.sh builds
 * the DSP's PACK() as MSVC takes it with this. */
#ifndef TOOLS_AICA_BITSCAN_H
#define TOOLS_AICA_BITSCAN_H
static unsigned char _BitScanReverse(unsigned long *bit, unsigned long v)
{
   unsigned long n = 0;

   if (!v)
      return 0;
   while (v >>= 1)
      n++;
   *bit = n;
   return 1;
}
#endif
