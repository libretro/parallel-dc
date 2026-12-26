/* A Metal frontend with no Mac, for the Metal renderer (tools/metal/mtl_same.sh);
 * and on a Mac, the same one with its Metal (tools/metal/mac_check.sh).
 *
 *   mtl_frames core content out.raw frames [key=value ...]
 *
 * Loads the core as RetroArch's Metal video driver does (its sync indexes and
 * when they move on, what it reads of a picture and when: gfx/drivers/metal.m),
 * serves each key=value as a core option, runs the content for the given
 * number of frames and writes the last picture handed over as vk_hdr does:
 * "VKHR", 37 (VK_FORMAT_R8G8B8A8_UNORM), width, height, then the pixels.
 * Metal is mtlsim.h's where there is no Mac: it draws in software with the
 * renderer's AIR, and counts every use Metal does not allow: one fails the run.
 * A picture is drawn from by commands of the frontend's own on the queue, once
 * when it is new and again whenever it is shown again: it has to be the same.
 *
 *   mtl_frames --compare a.raw b.raw [step [pixels]]
 *
 * Fails where more than PIXELS (0) pixels have a channel more than STEP (1)
 * away, or the sizes differ.
 *
 * MTLF_DIR is the system and save directory. And:
 *   MTLF_INDEXES=n    sync indexes (3)
 *   MTLF_LAG=n        command buffers the GPU is behind by when a frame begins (4)
 *   MTLF_DRAW_FROM=n  draws left out before frame n: what is drawn once and
 *                     kept is then missing
 *   MTLF_RESET_AT=n   the context taken away before frame n and given back,
 *                     on a new device
 *   MTLF_SKIP=n       every n-th picture is not shown (fast-forward): the
 *                     index stays, as RetroArch's does
 *   MTLF_ALL=file     every picture, shown again or not, appended to file
 *   MTLF_AHEAD=n      from frame n on, as a frontend's run-ahead runs them: the
 *                     frame, a state saved, the frame after it and the state
 *                     loaded back
 *   MTLF_ALLOCS=n     what the core allocates from frame n on (AGENTS.md, "No
 *                     allocations during play"): Metal's objects, one of which
 *                     fails the run, and, built with -DALLOC_COUNT -rdynamic and
 *                     tools/rend/alloc_count.c, the heap's, one of which does too
 *   MTLF_LATE=n       ...but for n of Metal's objects
 *   MTLF_OPTS_AT=n:key=value   an option changed before frame n
 *   MTLF_AGAIN=n      the renderer made again before each of the first n frames:
 *                     the rendering method changed to the one it was not
 *   MTLF_FRONTEND=hdr10, scrgb   HDR is presented, in that format at most, as
 *                     tools/vulkan/vk_hdr.c presents it
 *   MTLF_GPU=other    a Mac's GPU that is not Apple's: no tile memory, no 16-bit
 *                     formats; old: macOS 10.11; no-ssaa: one that refuses the
 *                     pipeline states of SSAA
 *   MTLF_REFUSE=name  the shaders with this in their name are refused (mtlsim_refuse)
 *   MTLF_LAVAPIPE=1   filtered and blended with lavapipe's precision, for a
 *                     picture compared with one of its (mtlsim_lavapipe) */
#include <dlfcn.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libretro_metal.h>
#include <objc/message.h>
#include <objc/runtime.h>
#ifdef __APPLE__
/* (on a Mac there is a GPU, which is as far behind as it is) */
extern id MTLCreateSystemDefaultDevice(void);
#else
#include "mtlsim.h"
#endif
#ifdef ALLOC_COUNT
#include "../rend/alloc_count.h"
#endif

static const char *opt_keys[64], *opt_vals[64];
static int nopts, opts_changed;
static const char *dir = ".";
static struct retro_hw_render_callback hw;
static bool have_hw;
static unsigned refused;
static unsigned errors;

static void fail(const char *what)
{
   fprintf(stderr, "mtl_frames: %s\n", what);
   errors++;
}

/* ---- the frontend's side of the interface ---- */

static struct retro_hw_render_interface_metal iface;
static id image, queue, device;
static bool have_image, is_new, unread;   /* unread: not drawn from yet, a frame skipped */
static unsigned index_now, indexes = 3, lag = 4;
static bool in_run, in_reset;
static unsigned frame_w, frame_h, handed, skip;
static FILE *all;

typedef unsigned long nsuint;
typedef struct { nsuint width, height, depth; } mtl_size;
typedef struct { nsuint x, y, z; } mtl_origin;
static void (*message)(void) = (void (*)(void))objc_msgSend;

static id tell(id o, const char *what)
{
   return ((id (*)(id, SEL))message)(o, sel_registerName(what));
}
static nsuint tell_uint(id o, const char *what)
{
   return ((nsuint (*)(id, SEL))message)(o, sel_registerName(what));
}

/* What the frontend draws from a picture: a copy of it, by commands of its
 * own after the core's, looked at when they are done */
#define READS 8
#define READ_BYTES (2560u * 1920u * 4u)
static int frontend_hdr;         /* 0 not, 1 hdr10, 2 scrgb */
static enum retro_pixel_format pix_fmt = RETRO_PIXEL_FORMAT_XRGB8888;
static unsigned texel = 4;
static struct
{
   id commands, buffer;
   unsigned w, h, picture;
   bool again;
} reads[READS];
static unsigned read_first, read_count, pictures;
static unsigned char *kept;      /* the last picture as it was when it was new */
static unsigned kept_picture;

static void read_look(bool wait)
{
   while (read_count)
   {
      const unsigned char *p;
      size_t bytes;
      const unsigned i = read_first;
      if (wait)
         tell(reads[i].commands, "waitUntilCompleted");
      if (tell_uint(reads[i].commands, "status") < 4)
         return;
      if (tell_uint(reads[i].commands, "status") != 4)
         fail("commands that ended in an error");
      p     = (const unsigned char*)tell(reads[i].buffer, "contents");
      bytes = (size_t)reads[i].w * reads[i].h * texel;
      if (all)
         fwrite(p, 1, bytes, all);
      if (!reads[i].again)
      {
         memcpy(kept, p, bytes);
         kept_picture = reads[i].picture;
      }
      else if (kept_picture != reads[i].picture || memcmp(kept, p, bytes))
         fail("a picture was written while the frontend had it");
      tell(reads[i].commands, "release");
      read_first = (read_first + 1) % READS;
      read_count--;
   }
}

static void read_begin(bool again)
{
   const unsigned i = (read_first + read_count) % READS;
   mtl_origin zero;
   mtl_size size;
   id blit;
   if (read_count == READS)
   {
      read_look(true);
   }
   memset(&zero, 0, sizeof(zero));
   size.width  = frame_w;
   size.height = frame_h;
   size.depth  = 1;
   reads[i].commands = tell(tell(queue, "commandBuffer"), "retain");
   reads[i].w        = frame_w;
   reads[i].h        = frame_h;
   reads[i].again    = again;
   reads[i].picture  = pictures;
   blit = tell(reads[i].commands, "blitCommandEncoder");
   ((void (*)(id, SEL, id, nsuint, nsuint, mtl_origin, mtl_size, id, nsuint, nsuint, nsuint))message)(blit,
         sel_registerName("copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:"
            "toBuffer:destinationOffset:destinationBytesPerRow:destinationBytesPerImage:"),
         image, 0, 0, zero, size, reads[i].buffer, 0, (nsuint)frame_w * texel, (nsuint)frame_w * frame_h * texel);
   tell(blit, "endEncoding");
   tell(reads[i].commands, "commit");
   read_count++;
}

static void set_texture(void *handle, void *texture)
{
   (void)handle;
   if (!in_run && texture)
      fail("a picture handed over outside retro_run");
#ifndef __APPLE__
   if (texture && !mtlsim_shown_ok((id)texture))
      fail("a texture that is not one the frontend can show");
#endif
   if (texture)
      tell((id)texture, "retain");
   if (image)
      tell(image, "release");
   image      = (id)texture;
   have_image = is_new = texture != NULL;
   unread     = false;
}

static unsigned get_sync_index(void *handle) { (void)handle; return index_now; }
static unsigned get_sync_index_mask(void *handle) { (void)handle; return (1u << indexes) - 1; }
static void wait_sync_index(void *handle) { (void)handle; }

static void video_cb(const void *data, unsigned w, unsigned h, size_t pitch)
{
   const bool again = !is_new;
   (void)pitch;
   if (data && data != RETRO_HW_FRAME_BUFFER_VALID)
      fail("a software frame");
   if (data == RETRO_HW_FRAME_BUFFER_VALID && !is_new)
      fail("a frame with no picture handed over");
   if (!have_image)
      return;
   if (is_new)
   {
      is_new  = false;
      frame_w = (unsigned)tell_uint(image, "width");
      frame_h = (unsigned)tell_uint(image, "height");
      if (data && (frame_w != w || frame_h != h))
         fail("a picture of another size than the frame");
      /* (the format the core asked for, or RGBA8) */
      switch (tell_uint(image, "pixelFormat"))
      {
         case 70:  texel = 4; if (pix_fmt != RETRO_PIXEL_FORMAT_XRGB8888) fail("a 24-bit picture where HDR was agreed on"); break;
         case 90:  texel = 4; if (pix_fmt != RETRO_PIXEL_FORMAT_HDR10_2101010) fail("an HDR10 picture nobody took"); break;
         case 115: texel = 8; if (pix_fmt != RETRO_PIXEL_FORMAT_SCRGB_RGBA16F) fail("a scRGB picture nobody took"); break;
         default:  fail("a picture of a format it cannot show"); break;
      }
      if ((size_t)frame_w * frame_h * texel > READ_BYTES)
      {
         fail("a picture larger than this frontend's");
         have_image = false;
         return;
      }
      pictures++;
      handed++;
      if (skip && handed % skip == 0)
      {
         unread = true;          /* (not shown: the index stays) */
         return;
      }
   }
   /* (one skipped is shown after all where no other comes) */
   read_begin(again && !unread);
   unread = false;
   index_now = (index_now + 1) % indexes;
}

/* The device and its queue, and what the frontend draws with */
static void device_make(void)
{
   unsigned i;
   device = MTLCreateSystemDefaultDevice();
   if (!device)
   {
      fprintf(stderr, "mtl_frames: no Metal device\n");
      exit(77);
   }
   queue  = tell(device, "newCommandQueue");
   for (i = 0; i < READS; i++)
      reads[i].buffer = ((id (*)(id, SEL, nsuint, nsuint))message)(device, sel_registerName("newBufferWithLength:options:"),
            READ_BYTES, 0);
   iface.device        = device;
   iface.command_queue = queue;
}

static void device_unmake(void)
{
   unsigned i;
   read_look(true);
   for (i = 0; i < READS; i++)
      tell(reads[i].buffer, "release");
   tell(queue, "release");
   tell(device, "release");
}

/* ---- the rest of the frontend ---- */

static void log_cb(enum retro_log_level level, const char *fmt, ...)
{
   va_list ap;
   if (level < (getenv("MTLF_VERBOSE") ? RETRO_LOG_DEBUG : RETRO_LOG_WARN))
      return;
   va_start(ap, fmt);
   vfprintf(stderr, fmt, ap);
   va_end(ap);
}

/* (vk_hdr.c's answer) */
static void answer_hdr(struct retro_hdr_metadata *h)
{
   h->output_mode      = frontend_hdr == 2 ? 2 : 1;
   h->source_formats   = RETRO_HDR_SOURCE_FORMAT_HDR10_2101010
                       | (frontend_hdr == 2 ? RETRO_HDR_SOURCE_FORMAT_SCRGB_RGBA16F : 0);
   h->paper_white_nits = 200.0f;
   h->max_nits         = 1000.0f;
   h->passthrough      = true;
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
      {
         const enum retro_pixel_format f = *(const enum retro_pixel_format*)data;
         if (f != RETRO_PIXEL_FORMAT_XRGB8888 && !(f == RETRO_PIXEL_FORMAT_HDR10_2101010 && frontend_hdr)
               && !(f == RETRO_PIXEL_FORMAT_SCRGB_RGBA16F && frontend_hdr == 2))
            return false;
         pix_fmt = f;
         return true;
      }
      case RETRO_ENVIRONMENT_GET_HDR_METADATA:
      {
         struct retro_hdr_metadata *h = (struct retro_hdr_metadata*)data;
         if (!frontend_hdr || h->version != 1 || h->size < sizeof(*h))
            return false;
         answer_hdr(h);
         return true;
      }
      case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:
         *(unsigned*)data = RETRO_HW_CONTEXT_METAL;
         return true;
      case RETRO_ENVIRONMENT_SET_HW_RENDER:
         /* (a Metal driver with driver switching off: any other is refused) */
         if (((struct retro_hw_render_callback*)data)->context_type != RETRO_HW_CONTEXT_METAL)
         {
            refused++;
            return false;
         }
         hw      = *(struct retro_hw_render_callback*)data;
         have_hw = true;
         return true;
      case RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE:
         if (!in_reset)
            fail("the interface asked for outside context_reset");
         *(const struct retro_hw_render_interface_metal**)data = &iface;
         return true;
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

typedef struct picture { uint32_t w, h, format; unsigned char *p; } picture;

static bool load(const char *path, picture *out)
{
   uint32_t head[4];
   FILE *f = fopen(path, "rb");
   bool ok = f && fread(head, 4, 4, f) == 4 && !memcmp(head, "VKHR", 4) && (head[1] == 37 || head[1] == 64);
   out->format = ok ? head[1] : 0;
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
      fprintf(stderr, "mtl_frames: cannot read the pictures\n");
      return 2;
   }
   if (x.w != y.w || x.h != y.h || x.format != y.format)
   {
      fprintf(stderr, "mtl_frames: %ux%u against %ux%u\n", x.w, x.h, y.w, y.h);
      return 1;
   }
   for (i = 0; i < (unsigned long)x.w * x.h; i++)
   {
      int d = 0;
      for (c = 0; c < 4; c++)
      {
         int e = abs((int)x.p[i * 4 + c] - (int)y.p[i * 4 + c]);
         if (x.format == 64)     /* (HDR10: ten bits a channel) */
         {
            uint32_t p, q;
            memcpy(&p, x.p + i * 4, 4);
            memcpy(&q, y.p + i * 4, 4);
            e = c == 3 ? 0 : abs((int)((p >> (10 * c)) & 1023) - (int)((q >> (10 * c)) & 1023));
         }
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
   const char *gpu = getenv("MTLF_GPU");
   id pool;
#ifndef __APPLE__
   unsigned had;
#endif
   if (argc >= 4 && !strcmp(argv[1], "--compare"))
      return compare(argv[2], argv[3], argc > 4 ? atoi(argv[4]) : 1, argc > 5 ? (unsigned long)atol(argv[5]) : 0);
   if (argc < 5)
   {
      fprintf(stderr, "usage: mtl_frames core content out.raw frames [key=value ...]\n");
      return 2;
   }
#ifndef __APPLE__
   mtlsim_apple         = !gpu || !strcmp(gpu, "no-ssaa");
   mtlsim_old           = gpu && !strcmp(gpu, "old");
   mtlsim_refuse_samples = gpu && !strcmp(gpu, "no-ssaa");
   mtlsim_refuse        = getenv("MTLF_REFUSE");
   mtlsim_lavapipe      = getenv("MTLF_LAVAPIPE") != NULL;
   had = mtlsim_alive();
#else
   (void)gpu;
#endif
   for (i = 5; i < argc && nopts < 63; i++)
   {
      char *eq = strchr(argv[i], '=');
      if (!eq)
         continue;
      *eq             = '\0';
      opt_keys[nopts] = argv[i];
      opt_vals[nopts++] = eq + 1;
   }
   if (getenv("MTLF_DIR"))
      dir = getenv("MTLF_DIR");
   at = getenv("MTLF_FRONTEND");
   frontend_hdr = at && !strcmp(at, "scrgb") ? 2 : at && !strcmp(at, "hdr10") ? 1 : 0;
   if (!(core = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL)))
   {
      fprintf(stderr, "mtl_frames: %s\n", dlerror());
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
      typedef size_t (*size_fn_t)(void);
      typedef bool (*save_t)(void*, size_t);
      typedef bool (*restore_t)(const void*, size_t);
      CORE_FN(size_fn_t, retro_serialize_size);
      CORE_FN(save_t, retro_serialize);
      CORE_FN(restore_t, retro_unserialize);
#ifndef __APPLE__
      unsigned blocks = 0;
#endif
      void *state = NULL;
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
      if (!loaded || !have_hw)
      {
         fprintf(stderr, "mtl_frames: the core did not take Metal\n");
         return 1;
      }
      retro_get_system_av_info(&av);
      frames = (unsigned)atoi(argv[4]);
      if (getenv("MTLF_INDEXES"))
         indexes = (unsigned)atoi(getenv("MTLF_INDEXES"));
      if (getenv("MTLF_SKIP"))
         skip = (unsigned)atoi(getenv("MTLF_SKIP"));
      if (getenv("MTLF_ALL"))
         all = fopen(getenv("MTLF_ALL"), "wb");
      if (getenv("MTLF_LAG"))
         lag = (unsigned)atoi(getenv("MTLF_LAG"));
      kept = (unsigned char*)malloc(READ_BYTES);
      iface.interface_type      = RETRO_HW_RENDER_INTERFACE_METAL;
      iface.interface_version   = RETRO_HW_RENDER_INTERFACE_METAL_VERSION;
      iface.set_texture         = set_texture;
      iface.get_sync_index      = get_sync_index;
      iface.get_sync_index_mask = get_sync_index_mask;
      iface.wait_sync_index     = wait_sync_index;
      pool = tell((id)objc_getClass("NSAutoreleasePool"), "new");
      device_make();
      in_reset     = true;
      hw.context_reset();
      in_reset     = false;
      for (n = 0; n < frames; n++)
      {
         if (getenv("MTLF_RESET_AT") && n == (unsigned)atoi(getenv("MTLF_RESET_AT")))
         {
            hw.context_destroy();
            if (have_image)
               fail("the picture was not taken back with the context");
            device_unmake();
            device_make();
            index_now    = 0;
            in_reset     = true;
            hw.context_reset();
            in_reset     = false;
         }
         at = getenv("MTLF_OPTS_AT");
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
         if (getenv("MTLF_AGAIN") && n < (unsigned)atoi(getenv("MTLF_AGAIN")))
         {
            static char method[] = "reicast_rendering_method";
            for (i = 0; i < nopts && strcmp(opt_keys[i], method); i++)
               ;
            opt_keys[i]  = method;
            opt_vals[i]  = n & 1 ? "raster" : "compute";
            nopts       += i == nopts;
            opts_changed = 1;
         }
#ifndef __APPLE__
         mtlsim_undrawn = getenv("MTLF_DRAW_FROM") && n < (unsigned)atoi(getenv("MTLF_DRAW_FROM"));
         mtlsim_advance(queue, lag);
#endif
         read_look(false);
#ifdef __APPLE__
         /* (as a frontend holds back: no more frames ahead of the GPU than it has indexes) */
         if (read_count >= indexes)
            read_look(true);
#endif
         if (getenv("MTLF_ALLOCS") && n == (unsigned)atoi(getenv("MTLF_ALLOCS")))
         {
#ifndef __APPLE__
            blocks = mtlsim_made;
#endif
#ifdef ALLOC_COUNT
            alloc_count_start((void*)retro_run);
#endif
         }
         in_run = true;
         retro_run();
         in_run = false;
         if (getenv("MTLF_AHEAD") && n >= (unsigned)atoi(getenv("MTLF_AHEAD")))
         {
            const size_t size = retro_serialize_size();
            if (!state)
               state = malloc(size);
            if (!retro_serialize(state, size))
               fail("the state could not be saved");
            in_run = true;
            retro_run();
            in_run = false;
            if (!retro_unserialize(state, size))
               fail("the state could not be loaded");
         }
      }
      free(state);
      if (getenv("MTLF_ALLOCS"))
      {
#ifndef __APPLE__
         if (mtlsim_made - blocks > (getenv("MTLF_LATE") ? (unsigned)atoi(getenv("MTLF_LATE")) : 0))
         {
            fprintf(stderr, "mtl_frames: %u of Metal's objects made during play\n", mtlsim_made - blocks);
            errors++;
         }
#endif
#ifdef ALLOC_COUNT
         alloc_count_stop();
         alloc_count_print("mtl_frames", "the frames counted", 1);
#endif
      }
      if (have_image && unread)
         read_begin(false);
      read_look(true);
      if (!have_image)
         fail("no picture was handed over");
      else
      {
         const uint32_t head[3] = {pix_fmt == RETRO_PIXEL_FORMAT_XRGB8888 ? 37 : texel == 8 ? 97 : 64, frame_w, frame_h};
         FILE *f = fopen(argv[3], "wb");
         if (!f || kept_picture != pictures)
            fail("the last picture could not be read");
         else
         {
            fwrite("VKHR", 4, 1, f);
            fwrite(head, 4, 3, f);
            fwrite(kept, texel, (size_t)frame_w * frame_h, f);
         }
         if (f)
            fclose(f);
      }
      hw.context_destroy();
      retro_unload_game();
      retro_deinit();
      device_unmake();
      tell(pool, "drain");
      if (all)
         fclose(all);
      free(kept);
#ifndef __APPLE__
      if (mtlsim_alive() != had)
      {
         fprintf(stderr, "mtl_frames: %u of Metal's objects never let go of\n", mtlsim_alive() - had);
         errors++;
      }
      printf("mtlsim: %u passes, %u draws, %u pipeline states, %u waits, %u errors\n", mtlsim_passes, mtlsim_draws,
            mtlsim_pipelines, mtlsim_waits, mtlsim_errors);
      errors += mtlsim_errors;
#endif
      printf("mtl_frames: %u frames, %u pictures, the last %ux%u, %u errors\n", frames, handed, frame_w, frame_h, errors);
      return errors != 0;
   }
}
