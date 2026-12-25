/* A fault in the middle of code that has something in every register: all of
 * it is there afterwards but x17 (nx_resume(), core/rec-ARM64/ngen_arm64.S,
 * by way of core/libretro/switch_host.c and system.c). See run.sh. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

#include "switch_host.h"
#include "hw/mem/_vmem.h"

/* void probe(uint64_t out[1 + 29 + 64], void *page): x2 to x28 are 0x1000
 * and their number, v0 to v31 0x2000 and theirs in both halves, the flags N
 * and C, and the page is written to */
void probe(uint64_t *out, void *page);
__asm__(
".text\n.globl probe\nprobe:\n"
"  stp x29, x30, [sp, #-160]!\n  stp x19, x20, [sp, #16]\n  stp x21, x22, [sp, #32]\n"
"  stp x23, x24, [sp, #48]\n  stp x25, x26, [sp, #64]\n  stp x27, x28, [sp, #80]\n"
"  stp d8, d9, [sp, #96]\n  stp d10, d11, [sp, #112]\n  stp d12, d13, [sp, #128]\n  stp d14, d15, [sp, #144]\n"
".irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\n"
"  mov x2, #(0x2000 + \\n)\n  dup v\\n\\().2d, x2\n.endr\n"
"  mov x2, #0xA0000000\n  msr nzcv, x2\n"
".irp n,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28\n"
"  mov x\\n, #(0x1000 + \\n)\n.endr\n"
"  str x2, [x1]\n"
".irp n,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28\n"
"  str x\\n, [x0, #(8 + 8 * \\n)]\n.endr\n"
"  mrs x2, nzcv\n  str x2, [x0]\n  add x2, x0, #240\n"
".irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\n"
"  str q\\n, [x2], #16\n.endr\n"
"  ldp d14, d15, [sp, #144]\n  ldp d12, d13, [sp, #128]\n  ldp d10, d11, [sp, #112]\n  ldp d8, d9, [sp, #96]\n"
"  ldp x27, x28, [sp, #80]\n  ldp x25, x26, [sp, #64]\n  ldp x23, x24, [sp, #48]\n"
"  ldp x21, x22, [sp, #32]\n  ldp x19, x20, [sp, #16]\n  ldp x29, x30, [sp], #160\n  ret\n");

static char *pages;
static int opened;

bool nx_page_fault(void *address)
{
   if ((char *)address < pages || (char *)address >= pages + 3 * PAGE_SIZE)
      return false;
   opened++;
   /* what a fault handler has of its own */
   __asm__ volatile("movi v0.16b, #255\n movi v31.16b, #255\n cmp xzr, xzr\n mov x9, #-1\n mov x15, #-1"
      : : : "v0", "v31", "x9", "x15", "cc");
   mem_region_unlock(pages, 3 * PAGE_SIZE);
   return true;
}

int main(void)
{
   uint64_t out[1 + 29 + 64];
   uint64_t was;
   int i, wrong = 0;

   pages = (char *)mem_region_reserve(NULL, 3 * PAGE_SIZE);
   if (!nx_faults_install() || pages[0] || pages[3 * PAGE_SIZE - 1])
      wrong++;
   /* pages that are not all alike are set as well */
   mem_region_lock(pages + PAGE_SIZE, PAGE_SIZE);
   mem_region_noaccess(pages, 3 * PAGE_SIZE);

   memset(out, 0, sizeof(out));
   probe(out, pages + PAGE_SIZE + 8);
   memcpy(&was, pages + PAGE_SIZE + 8, 8);
   if (opened != 1 || was != 0x1002 || out[0] != 0xA0000000u || out[2] != (uintptr_t)(pages + PAGE_SIZE + 8))
      wrong++;
   for (i = 2; i < 29; i++)
      if (i != 17 && out[1 + i] != 0x1000u + (unsigned)i)
      {
         printf("x%d is %lx\n", i, (unsigned long)out[1 + i]);
         wrong++;
      }
   for (i = 0; i < 64; i++)
      if (out[30 + i] != 0x2000u + (unsigned)i / 2)
      {
         printf("v%d is %lx\n", i / 2, (unsigned long)out[30 + i]);
         wrong++;
      }
   mem_region_release(pages, 3 * PAGE_SIZE);
   printf("resume: %d wrong\n", wrong);
   return wrong != 0;
}
