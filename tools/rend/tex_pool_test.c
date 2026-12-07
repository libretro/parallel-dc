/* What the texture pool makes at the start (rend/tex_pool.h,
 * tex_pool_plan()): the images renders to a texture and textures
 * scaled up are drawn into, so that none is made while a game runs.
 *
 *   sh tools/rend/tex_pool_test.sh */
#include "rend/tex_pool.h"
#include <stdio.h>

/* (the core's log, which the pool speaks to: nowhere here) */
retro_log_printf_t log_cb = NULL;

static int fails;

static void expect(const char *what, u32 got, u32 want)
{
   if (got != want)
   {
      printf("FAIL: %s: %u, not %u\n", what, got, want);
      fails++;
   }
}

static void at_least(const char *what, u32 got, u32 least)
{
   if (got < least)
   {
      printf("FAIL: %s: %u, fewer than %u\n", what, got, least);
      fails++;
   }
}

/* 565, 5551, 4444, 8888, 8-bit, and the pictures rendered to */
enum { F565 = 0, F8888 = 3, TARGET = 5, FORMATS = 6 };
static const u32 texel[FORMATS] = { 2, 2, 2, 4, 1, 4 };
static const u32 use[FORMATS] = { 6, 8, 6, 4, 2, 0 };
static const u8 kind[FORMATS] = { 0, 0, 0, 0, 0, TEX_POOL_TARGETS };
static u32 counts[TEX_POOL_CLASSES];

static void plan(u32 budget_mib, u32 upscale, u32 upMax, u32 rtt)
{
   VramBudget budget;
   budget.budget_kib = budget_mib << 10;
   budget.usage_kib = 0;
   budget.exact = true;
   tex_pool_plan(&budget, texel, use, kind, FORMATS, counts, upscale, upMax, rtt);
}

static u32 target(u32 w, u32 h)
{
   return counts[tex_pool_class(TARGET, w, h, false)];
}

int main(void)
{
   u32 base64, base128, base512;

   /* A card with much memory: the shapes renders come in */
   plan(8192, 1, 0, 1);
   base64 = target(64, 64);
   base128 = target(128, 128);
   base512 = target(1024, 512);
   expect("64x64 targets", base64, 8);
   expect("128x128 targets", base128, 2);
   expect("1024x512 targets", base512, 4);

   /* A card with little memory (a sixteenth of it under 64 MB) has half as
    * many of the large ones, and all the small ones a game renders many of
    * at once (a state loaded every frame keeps five of 64 in use) */
   plan(512, 1, 0, 1);
   expect("64x64 targets, little memory", target(64, 64), 8);
   expect("128x128 targets, little memory", target(128, 128), 2);
   expect("1024x512 targets, little memory", target(1024, 512), 2);

   /* Renders to a texture twice as fine: those as large as they are drawn
    * too (the console's size is read back), up to 1024 */
   plan(8192, 1, 0, 2);
   expect("64x64 targets, renders 2x", target(64, 64), base64);
   expect("128x128 targets, renders 2x", target(128, 128), base128 + base64);
   expect("1024x1024 targets, renders 2x", target(1024, 1024), 1 + 2);
   plan(8192, 1, 0, 4);
   expect("256x256 targets, renders 4x", target(256, 256), 2 + base64);
   /* (three times: sizes no image of the pool's has) */
   plan(8192, 1, 0, 3);
   expect("128x128 targets, renders 3x", target(128, 128), base128);

   /* Textures scaled up twice: 32-bit, a size up, with their mipmaps (as
    * many as the same share has room for) */
   plan(8192, 1, 0, 1);
   {
      const u32 plain256 = counts[tex_pool_class(F8888, 256, 256, true)];
      plan(8192, 2, 256, 1);
      expect("565 128x128 mipmapped, scaled 2x", counts[tex_pool_class(F565, 128, 128, true)], 0);
      at_least("8888 256x256 mipmapped, scaled 2x", counts[tex_pool_class(F8888, 256, 256, true)], plain256 + 1);
   }

   /* The textures one frame asks for at once, as measured in heavy scenes
    * (a state loaded, every texture made in its first frame; a screen
    * full of explosions): with the formats and uses as the Vulkan
    * renderer has them, every one of them there from the start */
   {
      /* 5551, 565, 4444, 8888, 8-bit, 1555, 4444 planar, rendered to */
      static const u32 vkTexel[8] = { 2, 2, 2, 4, 1, 2, 2, 4 };
      static const u32 vkUse[8] = { 6, 8, 6, 4, 2, 1, 1, 0 };
      static const u8 vkKind[8] = { 0, 0, 0, 0, 0, 0, 0, TEX_POOL_TARGETS };
      static u32 vk[TEX_POOL_CLASSES];
      VramBudget budget;
      budget.budget_kib = 8192u << 10;
      budget.usage_kib = 0;
      budget.exact = true;
      tex_pool_plan(&budget, vkTexel, vkUse, vkKind, 8, vk, 1, 0, 1);
      at_least("565 16x16 without mipmaps", vk[tex_pool_class(1, 16, 16, false)], 23);
      at_least("565 32x32 without mipmaps", vk[tex_pool_class(1, 32, 32, false)], 25);
      at_least("565 64x64 without mipmaps", vk[tex_pool_class(1, 64, 64, false)], 40);
      at_least("565 128x128 without mipmaps", vk[tex_pool_class(1, 128, 128, false)], 15);
      at_least("565 64x128", vk[tex_pool_class(1, 64, 128, false)], 9);
      at_least("8888 8x128", vk[tex_pool_class(3, 8, 128, false)], 2);
      at_least("8888 256x64", vk[tex_pool_class(3, 256, 64, false)], 4);
      at_least("8888 256x256 without mipmaps", vk[tex_pool_class(3, 256, 256, false)], 18);
      at_least("5551 256x256 without mipmaps", vk[tex_pool_class(0, 256, 256, false)], 16);
      /* (the squares without mipmaps as many as those with) */
      at_least("565 256x256 without mipmaps, as with", vk[tex_pool_class(1, 256, 256, false)],
            vk[tex_pool_class(1, 256, 256, true)]);
   }

   if (fails)
   {
      printf("tex_pool_test: %d failed\n", fails);
      return 1;
   }
   printf("tex_pool_test: the pool's plan is as it should be\n");
   return 0;
}
