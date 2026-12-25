/* A deko3d frontend with no console, for the deko3d renderer
 * (tools/deko3d/dk_same.sh).
 *
 *   dk_frames core content out.raw frames [key=value ...]
 *
 * Loads the core as RetroArch's deko3d video driver does (its device's
 * flags, its sync indexes and when they move on: gfx/drivers/deko3d.c),
 * serves each key=value as a core option, runs the content for the given
 * number of frames and writes the last picture handed over as vk_hdr does:
 * "VKHR", 37 (VK_FORMAT_R8G8B8A8_UNORM), width, height, then the pixels.
 * The library is dk_mock.h's, which draws in software with the shaders' own
 * machine code, as late as it may, and counts every use the API, the GPU or
 * the frontend's interface does not allow: one fails the run.
 *
 *   dk_frames --none core content
 *
 * The frontend asks for deko3d, but has no library (this one, built with
 * DKF_NO_LIBRARY): the core must not ask it for the context.
 *
 *   dk_frames --compare a.raw b.raw [step [pixels]]
 *
 * Fails where more than PIXELS (0) pixels have a channel more than STEP (1)
 * away, or the sizes differ.
 *
 * DKF_DIR is the system and save directory. And:
 *   DKF_INDEXES=n    sync indexes (3)
 *   DKF_DRAW_FROM=n  draws left out before frame n: what is drawn once and
 *                    kept is then missing
 *   DKF_RESET_AT=n   the context taken away before frame n and given back,
 *                    on a new device
 *   DKF_SKIP=n       every n-th picture is not shown (fast-forward): the
 *                    index stays, as RetroArch's does
 *   DKF_ALL=file     every picture, shown again or not, appended to file
 *   DKF_AHEAD=n      from frame n on, as a frontend's run-ahead runs them: the
 *                    frame, a state saved, the frame after it and the state
 *                    loaded back
 *   DKF_ALLOCS=n     what the core allocates from frame n on (AGENTS.md, "No
 *                    allocations during play"): the GPU's memory, one block of
 *                    which fails the run, and, built with -DALLOC_COUNT
 *                    -rdynamic and tools/rend/alloc_count.c, the heap's, one
 *                    of which does too
 *   DKF_OPTS_AT=n:key=value   an option changed before frame n
 *   DKF_AGAIN=n      the renderer made again before each of the first n frames:
 *                    the rendering method changed to the one it was not */
#include <dlfcn.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libretro_deko3d.h>
#include "dk_mock.h"
#ifdef ALLOC_COUNT
#include "../rend/alloc_count.h"
#endif

#define MAX_INDEXES 8

static const char *opt_keys[64], *opt_vals[64];
static int nopts, opts_changed;
static const char *dir = ".";
static struct retro_hw_render_callback hw;
static bool have_hw, allow_deko3d = true;
static unsigned refused;
static unsigned errors;

static void fail(const char *what)
{
   fprintf(stderr, "dk_frames: %s\n", what);
   errors++;
}

/* ---- the frontend's side of the interface ---- */

#ifndef DKF_NO_LIBRARY
static struct retro_hw_render_interface_deko3d iface;
static DkImage image, given[MAX_INDEXES];
static struct retro_deko3d_image last;
static DkFence acquire, given_fence[MAX_INDEXES];
static bool have_image, is_new, was_given[MAX_INDEXES];
static unsigned last_index;
static unsigned index_now, indexes = 3;
static unsigned char *pixels, *kept[MAX_INDEXES];
static unsigned given_w[MAX_INDEXES], given_h[MAX_INDEXES];
static bool in_run, in_reset;

static void set_image(void *handle, const struct retro_deko3d_image *img, const DkFence *fence)
{
   (void)handle;
   if (!in_run && img)
      fail("a picture handed over outside retro_run");
   have_image = img != NULL;
   is_new     = have_image;
   if (!img)
      return;
   if (!fence)
      fail("a picture without a fence");
   else
      acquire = *fence;
   last  = *img;
   image = *img->image;
   if (img->image_width != img->width || img->image_height != img->height || img->x || img->y)
      fail("the picture is not the whole image");
}

static uint32_t get_sync_index(void *handle) { (void)handle; return index_now; }
static uint32_t get_sync_index_mask(void *handle) { (void)handle; return (1u << indexes) - 1; }

/* What was given under the index is read as late as it may be, and must
 * still be what it was: the frontend has not been told it changed */
static void index_wait(unsigned i)
{
   if (!was_given[i])
      return;
   if (mock_read_image(&given[i], &given_fence[i], given_w[i], given_h[i], pixels))
      fail("the picture could not be read");
   else if (kept[i] && memcmp(kept[i], pixels, (size_t)given_w[i] * given_h[i] * 4))
      fail("a picture was written while the frontend had it");
   free(kept[i]);
   kept[i]      = NULL;
   was_given[i] = false;
}

static void wait_sync_index(void *handle) { (void)handle; index_wait(index_now); }
#endif

#ifndef DKF_NO_LIBRARY
static unsigned frame_w, frame_h, handed, skip;
static FILE *all;
#endif

static void video_cb(const void *data, unsigned w, unsigned h, size_t pitch)
{
   (void)pitch;
   if (data && data != RETRO_HW_FRAME_BUFFER_VALID)
      fail("a software frame");
#ifndef DKF_NO_LIBRARY
   if (data == RETRO_HW_FRAME_BUFFER_VALID && !is_new)
      fail("a frame with no picture handed over");
   if (!have_image)
      return;
   if (data && (last.width != w || last.height != h))
      fail("a picture of another size than the frame");
   if (is_new)
   {
      handed++;
      frame_w = last.width;
      frame_h = last.height;
      if (skip && handed % skip == 0)
      {
         is_new = false;     /* (not shown: the index stays) */
         return;
      }
      index_wait(index_now);
      given[index_now]       = image;
      given_fence[index_now] = acquire;
      given_w[index_now]     = frame_w;
      given_h[index_now]     = frame_h;
      was_given[index_now]   = true;
      last_index             = index_now;
      index_now              = (index_now + 1) % indexes;
   }
   is_new = false;
   if (all)
   {
      /* shown now, new or again: the GPU made to be done with it, and what
       * it is kept, to be compared when its index comes round */
      if (!mock_read_image(&image, &acquire, frame_w, frame_h, pixels))
         fwrite(pixels, 4, (size_t)frame_w * frame_h, all);
      if (was_given[last_index] && !kept[last_index])
      {
         kept[last_index] = (unsigned char*)malloc((size_t)frame_w * frame_h * 4);
         memcpy(kept[last_index], pixels, (size_t)frame_w * frame_h * 4);
      }
   }
#else
   (void)w;
   (void)h;
#endif
}

/* ---- the rest of the frontend ---- */

static void log_cb(enum retro_log_level level, const char *fmt, ...)
{
   va_list ap;
   if (level < (getenv("DKF_VERBOSE") ? RETRO_LOG_DEBUG : RETRO_LOG_WARN))
      return;
   va_start(ap, fmt);
   vfprintf(stderr, fmt, ap);
   va_end(ap);
}

static bool environ_cb(unsigned cmd, void *data)
{
   int i;
   switch (cmd)
   {
      case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
         ((struct retro_log_callback*)data)->log = log_cb;
         return true;
      case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
      case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
         *(const char**)data = dir;
         return true;
      case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
         *(unsigned*)data = 2;
         return true;
      case RETRO_ENVIRONMENT_GET_VARIABLE:
      {
         struct retro_variable *v = (struct retro_variable*)data;
         for (i = 0; i < nopts; i++)
            if (!strcmp(opt_keys[i], v->key))
            {
               v->value = opt_vals[i];
               return true;
            }
         v->value = NULL;
         return false;
      }
      case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
         *(bool*)data = opts_changed != 0;
         opts_changed = 0;
         return true;
      case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
         return *(const enum retro_pixel_format*)data == RETRO_PIXEL_FORMAT_XRGB8888;
      case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:
         *(unsigned*)data = RETRO_HW_CONTEXT_DEKO3D;
         return true;
      case RETRO_ENVIRONMENT_SET_HW_RENDER:
         /* (a deko3d driver with driver switching off: any other is refused) */
         if (((struct retro_hw_render_callback*)data)->context_type != RETRO_HW_CONTEXT_DEKO3D)
         {
            refused++;
            return false;
         }
         if (!allow_deko3d)
            fail("a deko3d context asked of a frontend without the library");
         hw      = *(struct retro_hw_render_callback*)data;
         have_hw = true;
         return true;
#ifndef DKF_NO_LIBRARY
      case RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE:
         if (!in_reset)
            fail("the interface asked for outside context_reset");
         *(const struct retro_hw_render_interface_deko3d**)data = &iface;
         return true;
#endif
      default:
         return false;
   }
}

static void audio_cb(int16_t l, int16_t r) { (void)l; (void)r; }
static size_t audio_batch_cb(const int16_t *d, size_t n) { (void)d; return n; }
static void input_poll_cb(void) { }
static int16_t input_state_cb(unsigned a, unsigned b, unsigned c, unsigned d)
{
   (void)a; (void)b; (void)c; (void)d;
   return 0;
}

/* ---- pictures ---- */

typedef struct picture { uint32_t w, h; unsigned char *p; } picture;

static bool load(const char *path, picture *out)
{
   uint32_t head[4];
   FILE *f = fopen(path, "rb");
   bool ok = f && fread(head, 4, 4, f) == 4 && !memcmp(head, "VKHR", 4) && head[1] == 37;
   out->p = NULL;
   if (ok)
   {
      out->w = head[2];
      out->h = head[3];
      out->p = (unsigned char*)malloc((size_t)out->w * out->h * 4);
      ok     = out->p && fread(out->p, 4, (size_t)out->w * out->h, f) == (size_t)out->w * out->h;
   }
   if (f)
      fclose(f);
   return ok;
}

static int compare(const char *a, const char *b, int step, unsigned long most)
{
   unsigned long off = 0, colours = 0, i, at = 0;
   int worst = 0, c;
   picture x, y;
   if (!load(a, &x) || !load(b, &y))
   {
      fprintf(stderr, "dk_frames: cannot read the pictures\n");
      return 2;
   }
   if (x.w != y.w || x.h != y.h)
   {
      fprintf(stderr, "dk_frames: %ux%u against %ux%u\n", x.w, x.h, y.w, y.h);
      return 1;
   }
   for (i = 0; i < (unsigned long)x.w * x.h; i++)
   {
      int d = 0;
      for (c = 0; c < 4; c++)
      {
         const int e = abs((int)x.p[i * 4 + c] - (int)y.p[i * 4 + c]);
         d = e > d ? e : d;
      }
      if (d > worst)
         worst = d;
      if (d > step && !off++)
         at = i;
      colours += i && memcmp(x.p + i * 4, x.p + i * 4 - 4, 4);
   }
   printf("%ux%u, worst channel %d, %lu pixels over %d%s\n", x.w, x.h, worst, off, step,
         colours < 16 ? ", AND NOTHING DRAWN" : "");
   if (off > most)
      printf("   the first at %lu,%lu: %d %d %d %d, %d %d %d %d\n", at % x.w, at / x.w, x.p[at * 4], x.p[at * 4 + 1],
            x.p[at * 4 + 2], x.p[at * 4 + 3], y.p[at * 4], y.p[at * 4 + 1], y.p[at * 4 + 2], y.p[at * 4 + 3]);
   return off > most || colours < 16;
}

/* ---- */

#define CORE_FN(type, name) type name = (type)dlsym(core, #name)

int main(int argc, char **argv)
{
   struct retro_game_info game;
   struct retro_system_av_info av;
   const char *at;
   unsigned frames, n;
   void *core;
   int i;
#ifndef DKF_NO_LIBRARY
   DkDeviceMaker dm;
#endif
   if (argc >= 4 && !strcmp(argv[1], "--compare"))
      return compare(argv[2], argv[3], argc > 4 ? atoi(argv[4]) : 1, argc > 5 ? (unsigned long)atol(argv[5]) : 0);
   if (argc == 4 && !strcmp(argv[1], "--none"))
   {
      allow_deko3d = false;
      argv++;
      argc--;
   }
   else if (argc < 5)
   {
      fprintf(stderr, "usage: dk_frames core content out.raw frames [key=value ...]\n");
      return 2;
   }
   for (i = 5; i < argc && nopts < 63; i++)
   {
      char *eq = strchr(argv[i], '=');
      if (!eq)
         continue;
      *eq             = '\0';
      opt_keys[nopts] = argv[i];
      opt_vals[nopts++] = eq + 1;
   }
   if (getenv("DKF_DIR"))
      dir = getenv("DKF_DIR");
   if (!(core = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL)))
   {
      fprintf(stderr, "dk_frames: %s\n", dlerror());
      return 2;
   }
   {
      typedef void (*set_env_t)(retro_environment_t);
      typedef void (*set_video_t)(retro_video_refresh_t);
      typedef void (*set_audio_t)(retro_audio_sample_t);
      typedef void (*set_batch_t)(retro_audio_sample_batch_t);
      typedef void (*set_poll_t)(retro_input_poll_t);
      typedef void (*set_state_t)(retro_input_state_t);
      typedef void (*plain_t)(void);
      typedef bool (*load_t)(const struct retro_game_info*);
      typedef void (*av_t)(struct retro_system_av_info*);
#ifndef DKF_NO_LIBRARY
      typedef size_t (*size_fn_t)(void);
      typedef bool (*save_t)(void*, size_t);
      typedef bool (*restore_t)(const void*, size_t);
      CORE_FN(size_fn_t, retro_serialize_size);
      CORE_FN(save_t, retro_serialize);
      CORE_FN(restore_t, retro_unserialize);
      unsigned blocks = 0;
      void *state = NULL;
#endif
      CORE_FN(set_env_t, retro_set_environment);
      CORE_FN(set_video_t, retro_set_video_refresh);
      CORE_FN(set_audio_t, retro_set_audio_sample);
      CORE_FN(set_batch_t, retro_set_audio_sample_batch);
      CORE_FN(set_poll_t, retro_set_input_poll);
      CORE_FN(set_state_t, retro_set_input_state);
      CORE_FN(plain_t, retro_init);
      CORE_FN(plain_t, retro_run);
      CORE_FN(plain_t, retro_unload_game);
      CORE_FN(plain_t, retro_deinit);
      CORE_FN(load_t, retro_load_game);
      CORE_FN(av_t, retro_get_system_av_info);
      bool loaded;
      retro_set_environment(environ_cb);
      retro_init();
      retro_set_video_refresh(video_cb);
      retro_set_audio_sample(audio_cb);
      retro_set_audio_sample_batch(audio_batch_cb);
      retro_set_input_poll(input_poll_cb);
      retro_set_input_state(input_state_cb);
      memset(&game, 0, sizeof(game));
      game.path = argv[2];
      loaded    = retro_load_game(&game);
      if (!allow_deko3d)
      {
         printf("dk_frames: no library: %u contexts refused, none of them deko3d%s\n", refused, errors ? ", BUT ASKED FOR" : "");
         return errors || loaded || !refused;
      }
      if (!loaded || !have_hw)
      {
         fprintf(stderr, "dk_frames: the core did not take deko3d\n");
         return 1;
      }
      retro_get_system_av_info(&av);
#ifdef DKF_NO_LIBRARY
      (void)frames; (void)n; (void)at; (void)retro_run; (void)retro_unload_game; (void)retro_deinit;
      return 2;
#else
      frames = (unsigned)atoi(argv[4]);
      if (getenv("DKF_INDEXES"))
         indexes = (unsigned)atoi(getenv("DKF_INDEXES"));
      if (getenv("DKF_SKIP"))
         skip = (unsigned)atoi(getenv("DKF_SKIP"));
      if (getenv("DKF_ALL"))
         all = fopen(getenv("DKF_ALL"), "wb");
      pixels = (unsigned char*)malloc(4096u * 4096u * 4u);
      iface.interface_type      = RETRO_HW_RENDER_INTERFACE_DEKO3D;
      iface.interface_version   = RETRO_HW_RENDER_INTERFACE_DEKO3D_VERSION;
      iface.set_image           = set_image;
      iface.get_sync_index      = get_sync_index;
      iface.get_sync_index_mask = get_sync_index_mask;
      iface.wait_sync_index     = wait_sync_index;
      dkDeviceMakerDefaults(&dm);
      dm.flags     = DkDeviceFlags_DepthZeroToOne | DkDeviceFlags_OriginUpperLeft;
      iface.device = dkDeviceCreate(&dm);
      in_reset     = true;
      hw.context_reset();
      in_reset     = false;
      for (n = 0; n < frames; n++)
      {
         if (getenv("DKF_RESET_AT") && n == (unsigned)atoi(getenv("DKF_RESET_AT")))
         {
            hw.context_destroy();
            if (have_image)
               fail("the picture was not taken back with the context");
            for (i = 0; i < MAX_INDEXES; i++)
            {
               was_given[i] = false;
               free(kept[i]);
               kept[i] = NULL;
            }
            dkDeviceDestroy(iface.device);
            iface.device = dkDeviceCreate(&dm);
            index_now    = 0;
            in_reset     = true;
            hw.context_reset();
            in_reset     = false;
         }
         at = getenv("DKF_OPTS_AT");
         if (at && (unsigned)atoi(at) == n && strchr(at, ':') && strchr(at, '='))
         {
            static char kv[256];
            snprintf(kv, sizeof(kv), "%s", strchr(at, ':') + 1);
            *strchr(kv, '=') = '\0';
            for (i = 0; i < nopts && strcmp(opt_keys[i], kv); i++)
               ;
            opt_keys[i]  = kv;
            opt_vals[i]  = kv + strlen(kv) + 1;
            nopts       += i == nopts;
            opts_changed = 1;
         }
         if (getenv("DKF_AGAIN") && n < (unsigned)atoi(getenv("DKF_AGAIN")))
         {
            static char method[] = "reicast_rendering_method";
            for (i = 0; i < nopts && strcmp(opt_keys[i], method); i++)
               ;
            opt_keys[i]  = method;
            opt_vals[i]  = n & 1 ? "raster" : "compute";
            nopts       += i == nopts;
            opts_changed = 1;
         }
         mock_draws(!getenv("DKF_DRAW_FROM") || n >= (unsigned)atoi(getenv("DKF_DRAW_FROM")));
         if (getenv("DKF_ALLOCS") && n == (unsigned)atoi(getenv("DKF_ALLOCS")))
         {
            blocks = mock_blocks_made();
#ifdef ALLOC_COUNT
            alloc_count_start((void*)retro_run);
#endif
         }
         index_wait(index_now);
         in_run = true;
         retro_run();
         in_run = false;
         if (getenv("DKF_AHEAD") && n >= (unsigned)atoi(getenv("DKF_AHEAD")))
         {
            const size_t size = retro_serialize_size();
            if (!state)
               state = malloc(size);
            if (!retro_serialize(state, size))
               fail("the state could not be saved");
            index_wait(index_now);
            in_run = true;
            retro_run();
            in_run = false;
            if (!retro_unserialize(state, size))
               fail("the state could not be loaded");
         }
      }
      free(state);
      if (getenv("DKF_ALLOCS"))
      {
         if (mock_blocks_made() != blocks)
         {
            fprintf(stderr, "dk_frames: %u memory blocks made during play\n", mock_blocks_made() - blocks);
            errors++;
         }
#ifdef ALLOC_COUNT
         alloc_count_stop();
         alloc_count_print("dk_frames", "the frames counted", 1);
#endif
      }
      if (!have_image)
         fail("no picture was handed over");
      else
      {
         const uint32_t head[3] = {37, last.width, last.height};
         FILE *f = fopen(argv[3], "wb");
         if (!f || mock_read_image(&image, &acquire, last.width, last.height, pixels))
            fail("the last picture could not be read");
         else
         {
            fwrite("VKHR", 4, 1, f);
            fwrite(head, 4, 3, f);
            fwrite(pixels, 4, (size_t)last.width * last.height, f);
         }
         if (f)
            fclose(f);
      }
      hw.context_destroy();
      retro_unload_game();
      retro_deinit();
      dkDeviceDestroy(iface.device);
      if (all)
         fclose(all);
      for (i = 0; i < MAX_INDEXES; i++)
         free(kept[i]);
      free(pixels);
      mock_print_counts();
      printf("dk_frames: %u frames, %u pictures, the last %ux%u, %u errors\n", frames, handed, frame_w, frame_h, errors);
      return errors || mock_errors();
#endif
   }
}
