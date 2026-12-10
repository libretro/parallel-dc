/* The PowerVR's entry points: its registers, the sync generator, the tile
 * accelerator and the renderer, together */

#include "elan_host.h"
#include "spg.h"
#include "pvr_regs.h"
#include "pvr_mem.h"
#include "ta.h"
#include "ta_ctx.h"
#include "Renderer_if.h"
#include "rend/texconv.h"
#include "patch/patch_manager.h"
#include "rend/vram_lock.h"

/* pdc_patch_ta_input(): the tile accelerator's input of the list being
 * given, as it keeps it */
static u32 ta_input(const u32 **blocks)
{
   if (!ta_ctx || !ta_tad.thd_root || ta_tad.thd_data < ta_tad.thd_root)
   {
      *blocks = NULL;
      return 0;
   }
   *blocks = (const u32 *)ta_tad.thd_root;
   return (u32)(ta_tad.thd_data - ta_tad.thd_root) / 32;
}

/* pdc_patch_ta_keep() and pdc_patch_ta_kept(): video memory as the chip's
 * 32-bit view has it, a word at a time (the two banks are interleaved) */
static u32 *ta_vram_word(u32 at)
{
   return (u32 *)&vram.data[pvr_map32(at)];
}

static u32 ta_mix(u32 sum, u32 word)
{
   return ((sum << 5) | (sum >> 27)) + word;
}

/* (does [at, at + bytes) leave [from, from + size) alone) */
static int ta_clear_of(u32 at, u32 bytes, u32 from, u32 size)
{
   return from >= at + bytes || from + size <= at;
}

static int ta_keep(const u32 *blocks, u32 count, u32 *where, u32 *sum)
{
   const u32 base  = TA_ISP_BASE & 0x7FFFE0u;
   const u32 limit = TA_ISP_LIMIT & 0x7FFFE0u;
   /* the background's parameters (FillBGP()), and the region array */
   const u32 bg    = ((TA_ISP_BASE & 0xF00000u) + ISP_BACKGND_T.tag_address * 4) & 0x7FFFFFu;
   const u32 words = count * 8;
   u32 at, s = 0, i;

   if (!vram.data || !count || count > 0x100000u || limit > vram.size
         || limit <= base || limit - base < count * 32)
      return 0;
   at = limit - count * 32;
   if (!ta_clear_of(at, count * 32, bg, 0x100)
         || !ta_clear_of(at, count * 32, REGION_BASE & 0x7FFFFCu, 0x10000))
      return 0;
   for (i = 0; i < words; i++)
   {
      *ta_vram_word(at + i * 4) = blocks[i];
      s = ta_mix(s, blocks[i]);
   }
   *where = at;
   *sum   = s;
   return 1;
}

static int ta_kept(u32 where, u32 count, u32 sum)
{
   const u32 words = count * 8;
   u32 s = 0, i;
   u32 *room;

   if (!vram.data || !count || count > 0x100000u || (where & 31)
         || where >= vram.size || vram.size - where < count * 32)
      return 0;
   for (i = 0; i < words; i++)
      s = ta_mix(s, *ta_vram_word(where + i * 4));
   if (s != sum)
      return 0;
   /* made where the accelerator's input takes them, not copied again */
   room = (u32 *)ta_vtx_room(count);
   if (room)
   {
      for (i = 0; i < words; i++)
         room[i] = *ta_vram_word(where + i * 4);
      ta_vtx_data(room, count);
   }
   else
      for (i = 0; i < count; i++)
      {
         u32 block[8];
         u32 k;

         for (k = 0; k < 8; k++)
            block[k] = *ta_vram_word(where + (i * 8 + k) * 4);
         ta_vtx_data(block, 1);
      }
   return 1;
}

void libPvr_Reset(bool hard)
{
   KillTex = true;
   Regs_Reset(hard);
   spg_Reset(hard);
   /* what the last run left half sent to the tile accelerator is not this run's */
   tactx_Reset();
   ta_vtx_Reset();
   pdc_patch_ta = ta_vtx_data;
   pdc_patch_ta_input = ta_input;
   pdc_patch_ta_keep  = ta_keep;
   pdc_patch_ta_kept  = ta_kept;
   pdc_patch_vram_write = VramBlockWrite;
   elan_host_reset(hard);
   if (hard)
      YUV_reset();
   else
   {
      /* The registers keep what the game set the YUV converter up with,
       * and so does the converter; a macroblock the last run left half
       * sent is not the start of this run's first. */
      YUV_index = 0;
   }
}


s32 libPvr_Init(void)
{
   /* the tile accelerator's state machine, and its lists' log */
   ta_fsm_fill();
   ta_ctx_log_init();
   /* the texture converters' twiddle tables */
   texconv_init();
   if (!spg_Init())
   {
      /* failed */
      return -1;
   }
   elan_host_init();

	return 0;
}

/* called when exiting from sh4 thread, from the new thread context (for any thread specific de init) */
void libPvr_Term(void)
{
   custom_texture_terminate();	/* Avoid deadlock on exit (win32) */
   rend_term();
   spg_Term();
   elan_host_term();
}
