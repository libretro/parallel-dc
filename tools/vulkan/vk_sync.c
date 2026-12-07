/* The libretro Vulkan sync-index contract, held to by a frontend that hands
 * the indices out as a frontend may (vk_sync.sh).
 *
 *   vk_sync core content frames [key=value ...]
 *
 * Loads the core as a Vulkan frontend (negotiation v2, as RetroArch), serves
 * each key=value as a core option and runs the content. The frontend's
 * mask is 0x3, then 0x7 from a third of the frames on, then 0x3 again from
 * two thirds; the index of each frame is drawn from the mask by a fixed
 * generator, so it is not the order a ring of the core's own would go in,
 * and the same index can come twice in a row. After each retro_run the
 * frontend submits a fence of its own for the frame's index, behind the
 * core's work on the shared queue, as RetroArch's frame does; its
 * wait_sync_index waits for the fence of the index's last frame and
 * records that everything submitted up to it is done.
 *
 * The core's calls are watched, and the run fails where:
 *
 *  - a command pool is reset, a command buffer begun, a fence reset, or a
 *    descriptor set written or freed while the GPU may still use it: the
 *    last submission that used it is one no wait has covered. Only
 *    wait_sync_index covers a submission (and everything before it on the
 *    queue), and, on a frame whose mask changed, the core's waits for its
 *    own fences;
 *  - the core waits for anything else in retro_run: a fence waited for
 *    with a timeout on a frame whose mask did not change, the queue or the
 *    device waited idle on any frame.
 *
 * A command pool whose buffers are reset one by one is a read back's (a
 * render to a texture copied off the card for the emulated CPU, which
 * waits for it: vk_rtt_read.c), not a frame's: what goes with its buffers
 * is covered by their own fences too, waited for or seen signalled, and
 * waiting for those is the read's.
 *
 * VK_LAYER_KHRONOS_validation is enabled when installed, and any error it
 * reports fails the run. VKS_DIR is the system/save directory. VKS_SEED
 * changes the index order. Each frame takes at least VKS_FRAME_MS (16),
 * as a frontend waiting for the display has them: a renderer set up again
 * for a new mask makes its pipelines in that time, showing the picture it
 * kept. VKS_TRACE prints each frame's index, the command pools reset (the
 * frame pools', not a read back's) and the waits. Prints, at the end, the
 * frames, the waits, the frames that touched what was the core's without
 * one, the pictures handed over, and what failed. */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include "libretro.h"
#include "libretro_vulkan.h"
#include <dlfcn.h>
#include <time.h>

static char *opt_keys[64], *opt_vals[64];
static int nopts;
static struct retro_hw_render_callback hw;
static int have_hw;
static const struct retro_hw_render_context_negotiation_interface_vulkan *neg;
static struct retro_hw_render_interface_vulkan iface;
static int validation_errors;

static PFN_vkGetInstanceProcAddr gipa;
static PFN_vkGetDeviceProcAddr real_gdpa;

/* ---- the frames: index, mask, the waits ---- */

static unsigned frame_no;
static unsigned frames_total;
static uint32_t cur_index;
static uint32_t cur_mask;
static int mask_changed;	/* this frame's mask is not the last one's */
static int in_run;
static unsigned waits, waits_this_frame;
static unsigned frames_touched_unwaited;
static unsigned touches_this_frame;
static unsigned resets_this_frame, renders_max;

/* every submission on the queue is numbered; a wait covers all up to one */
static uint64_t submit_seq;
static uint64_t retired_seq;
static uint64_t readback_seq;	/* ...and a read back's fence, for a read back's */

/* the frontend's fence for each index, and the submission it went with */
#define VKS_INDICES 32
static VkFence fe_fence[VKS_INDICES];
static uint64_t fe_seq[VKS_INDICES];
static int fe_pending[VKS_INDICES];

static unsigned violations;

static void violation(const char *what, uint64_t handle, uint64_t seq)
{
   if (violations++ < 20)
      fprintf(stderr, "vk_sync: frame %u (index %u, mask 0x%x): %s (0x%llx, submission %llu, waited up to %llu)\n",
            frame_no, cur_index, cur_mask, what, (unsigned long long)handle, (unsigned long long)seq,
            (unsigned long long)retired_seq);
}

/* ---- the objects watched: by handle, the last submission that used them ---- */

enum { OBJ_FREE, OBJ_POOL, OBJ_CMD, OBJ_FENCE, OBJ_SET };

typedef struct obj
{
   uint64_t handle;
   int kind;
   uint64_t seq;        /* last submission that used it; 0 none */
   uint64_t pool;       /* a command buffer's pool */
   int readback;        /* a read back's pool, command buffer or fence */
   uint64_t *sets;      /* a command buffer's sets bound since it was begun */
   unsigned nsets, capsets;
} obj;

#define OBJ_TABLE (1u << 16)
static obj objs[OBJ_TABLE];

static obj *obj_get(uint64_t handle, int kind)
{
   uint64_t h = handle * 0x9E3779B97F4A7C15ull;
   unsigned i = (unsigned)(h >> 48) & (OBJ_TABLE - 1);
   for (;;)
   {
      obj *o = &objs[i];
      if (o->kind == OBJ_FREE)
      {
         o->handle = handle;
         o->kind = kind;
         return o;
      }
      if (o->handle == handle && o->kind == kind)
         return o;
      i = (i + 1) & (OBJ_TABLE - 1);
   }
}

static void touch(const char *what, uint64_t handle, uint64_t seq, int readback)
{
   if (!in_run)
      return;
   if (readback)
   {
      if (seq > retired_seq && seq > readback_seq)
         violation(what, handle, seq);
      return;
   }
   touches_this_frame++;
   if (seq > retired_seq)
      violation(what, handle, seq);
}

/* ---- the core's calls ---- */

static PFN_vkCreateCommandPool real_create_pool;
static PFN_vkGetFenceStatus real_fence_status;
static PFN_vkResetCommandPool real_reset_pool;
static PFN_vkAllocateCommandBuffers real_alloc_cmd;
static PFN_vkBeginCommandBuffer real_begin_cmd;
static PFN_vkResetCommandBuffer real_reset_cmd;
static PFN_vkCmdBindDescriptorSets real_bind_sets;
static PFN_vkQueueSubmit real_submit;
static PFN_vkResetFences real_reset_fences;
static PFN_vkWaitForFences real_wait_fences;
static PFN_vkQueueWaitIdle real_queue_idle;
static PFN_vkDeviceWaitIdle real_device_idle;
static PFN_vkUpdateDescriptorSets real_update_sets;
static PFN_vkFreeDescriptorSets real_free_sets;

static VKAPI_ATTR VkResult VKAPI_CALL w_create_pool(VkDevice d, const VkCommandPoolCreateInfo *ci,
      const VkAllocationCallbacks *a, VkCommandPool *p)
{
   VkResult r = real_create_pool(d, ci, a, p);
   if (r == VK_SUCCESS)
   {
      obj *o = obj_get((uint64_t)*p, OBJ_POOL);
      o->seq = 0;
      o->readback = (ci->flags & VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT) != 0;
   }
   return r;
}

/* (a handle made again is a new object) */
static PFN_vkCreateFence real_create_fence;
static PFN_vkAllocateDescriptorSets real_alloc_sets;

static VKAPI_ATTR VkResult VKAPI_CALL w_create_fence(VkDevice d, const VkFenceCreateInfo *ci,
      const VkAllocationCallbacks *a, VkFence *f)
{
   VkResult r = real_create_fence(d, ci, a, f);
   if (r == VK_SUCCESS)
   {
      obj *o = obj_get((uint64_t)*f, OBJ_FENCE);
      o->seq = 0;
      o->readback = 0;
   }
   return r;
}

static VKAPI_ATTR VkResult VKAPI_CALL w_alloc_sets(VkDevice d, const VkDescriptorSetAllocateInfo *ai, VkDescriptorSet *sets)
{
   VkResult r = real_alloc_sets(d, ai, sets);
   uint32_t i;
   if (r == VK_SUCCESS)
      for (i = 0; i < ai->descriptorSetCount; i++)
         obj_get((uint64_t)sets[i], OBJ_SET)->seq = 0;
   return r;
}

static VKAPI_ATTR VkResult VKAPI_CALL w_reset_pool(VkDevice d, VkCommandPool p, VkCommandPoolResetFlags f)
{
   obj *o = obj_get((uint64_t)p, OBJ_POOL);
   if (in_run && !o->readback)
      resets_this_frame++;
   touch("command pool reset", (uint64_t)p, o->seq, o->readback);
   return real_reset_pool(d, p, f);
}

static VKAPI_ATTR VkResult VKAPI_CALL w_alloc_cmd(VkDevice d, const VkCommandBufferAllocateInfo *ai, VkCommandBuffer *cb)
{
   VkResult r = real_alloc_cmd(d, ai, cb);
   uint32_t i;
   if (r == VK_SUCCESS)
      for (i = 0; i < ai->commandBufferCount; i++)
      {
         obj *o = obj_get((uint64_t)(uintptr_t)cb[i], OBJ_CMD);
         o->pool = (uint64_t)ai->commandPool;
         o->readback = obj_get((uint64_t)ai->commandPool, OBJ_POOL)->readback;
         o->seq = 0;
         o->nsets = 0;
      }
   return r;
}

static VKAPI_ATTR VkResult VKAPI_CALL w_begin_cmd(VkCommandBuffer cb, const VkCommandBufferBeginInfo *bi)
{
   obj *o = obj_get((uint64_t)(uintptr_t)cb, OBJ_CMD);
   touch("command buffer begun", (uint64_t)(uintptr_t)cb, o->seq, o->readback);
   o->nsets = 0;
   return real_begin_cmd(cb, bi);
}

static VKAPI_ATTR VkResult VKAPI_CALL w_reset_cmd(VkCommandBuffer cb, VkCommandBufferResetFlags f)
{
   obj *o = obj_get((uint64_t)(uintptr_t)cb, OBJ_CMD);
   touch("command buffer reset", (uint64_t)(uintptr_t)cb, o->seq, o->readback);
   o->nsets = 0;
   return real_reset_cmd(cb, f);
}

static VKAPI_ATTR void VKAPI_CALL w_bind_sets(VkCommandBuffer cb, VkPipelineBindPoint bp, VkPipelineLayout layout,
      uint32_t first, uint32_t n, const VkDescriptorSet *sets, uint32_t ndyn, const uint32_t *dyn)
{
   obj *o = obj_get((uint64_t)(uintptr_t)cb, OBJ_CMD);
   uint32_t i;
   for (i = 0; i < n; i++)
   {
      if (o->nsets == o->capsets)
      {
         unsigned cap = o->capsets ? o->capsets * 2 : 16;
         uint64_t *more = (uint64_t *)realloc(o->sets, cap * sizeof(uint64_t));
         if (!more)
            break;
         o->sets = more;
         o->capsets = cap;
      }
      o->sets[o->nsets++] = (uint64_t)sets[i];
   }
   real_bind_sets(cb, bp, layout, first, n, sets, ndyn, dyn);
}

static VKAPI_ATTR VkResult VKAPI_CALL w_submit(VkQueue q, uint32_t n, const VkSubmitInfo *si, VkFence fence)
{
   VkResult r = real_submit(q, n, si, fence);
   const uint64_t seq = ++submit_seq;
   uint32_t i, k;
   unsigned s;
   int readback = 0;
   for (i = 0; i < n; i++)
      for (k = 0; k < si[i].commandBufferCount; k++)
      {
         obj *o = obj_get((uint64_t)(uintptr_t)si[i].pCommandBuffers[k], OBJ_CMD);
         o->seq = seq;
         obj_get(o->pool, OBJ_POOL)->seq = seq;
         readback |= o->readback;
         for (s = 0; s < o->nsets; s++)
            obj_get(o->sets[s], OBJ_SET)->seq = seq;
      }
   if (fence != VK_NULL_HANDLE)
   {
      obj *f = obj_get((uint64_t)fence, OBJ_FENCE);
      f->seq = seq;
      f->readback = readback;
   }
   return r;
}

static VKAPI_ATTR VkResult VKAPI_CALL w_reset_fences(VkDevice d, uint32_t n, const VkFence *f)
{
   uint32_t i;
   for (i = 0; i < n; i++)
   {
      const obj *o = obj_get((uint64_t)f[i], OBJ_FENCE);
      touch("fence reset", (uint64_t)f[i], o->seq, o->readback);
   }
   return real_reset_fences(d, n, f);
}

/* (a read back's fence seen signalled covers what went before it) */
static void readback_done(uint64_t fence)
{
   const obj *o = obj_get(fence, OBJ_FENCE);
   if (o->readback && o->seq > readback_seq)
      readback_seq = o->seq;
}

static VKAPI_ATTR VkResult VKAPI_CALL w_fence_status(VkDevice d, VkFence f)
{
   VkResult r = real_fence_status(d, f);
   if (r == VK_SUCCESS)
      readback_done((uint64_t)f);
   return r;
}

static void blocked(const char *what)
{
   if (in_run)
      violation(what, 0, 0);
}

static VKAPI_ATTR VkResult VKAPI_CALL w_wait_fences(VkDevice d, uint32_t n, const VkFence *f, VkBool32 all, uint64_t timeout)
{
   VkResult r;
   uint32_t i;
   int waits = 0;
   /* (a fence whose submission a wait has covered, or never submitted, is
    * not waited for; a read back's is the read's) */
   for (i = 0; i < n; i++)
   {
      const obj *o = obj_get((uint64_t)f[i], OBJ_FENCE);
      if (!o->readback && o->seq > retired_seq)
         waits = 1;
   }
   if (timeout != 0 && in_run && !mask_changed && waits)
      blocked("a fence waited for in a frame whose mask did not change");
   r = real_wait_fences(d, n, f, all, timeout);
   if (r == VK_SUCCESS && (all || n == 1))
      for (i = 0; i < n; i++)
         readback_done((uint64_t)f[i]);
   /* (on a frame whose mask changed, the core's own fences cover what they went with) */
   if (r == VK_SUCCESS && in_run && mask_changed && (all || n == 1))
      for (i = 0; i < n; i++)
      {
         const uint64_t seq = obj_get((uint64_t)f[i], OBJ_FENCE)->seq;
         if (seq > retired_seq)
            retired_seq = seq;
      }
   return r;
}

static VKAPI_ATTR VkResult VKAPI_CALL w_queue_idle(VkQueue q)
{
   blocked("the queue waited idle");
   return real_queue_idle(q);
}

static VKAPI_ATTR VkResult VKAPI_CALL w_device_idle(VkDevice d)
{
   blocked("the device waited idle");
   return real_device_idle(d);
}

static VKAPI_ATTR void VKAPI_CALL w_update_sets(VkDevice d, uint32_t nw, const VkWriteDescriptorSet *w,
      uint32_t nc, const VkCopyDescriptorSet *c)
{
   uint32_t i;
   for (i = 0; i < nw; i++)
      touch("descriptor set written", (uint64_t)w[i].dstSet, obj_get((uint64_t)w[i].dstSet, OBJ_SET)->seq, 0);
   for (i = 0; i < nc; i++)
      touch("descriptor set copied into", (uint64_t)c[i].dstSet, obj_get((uint64_t)c[i].dstSet, OBJ_SET)->seq, 0);
   real_update_sets(d, nw, w, nc, c);
}

static VKAPI_ATTR VkResult VKAPI_CALL w_free_sets(VkDevice d, VkDescriptorPool p, uint32_t n, const VkDescriptorSet *s)
{
   uint32_t i;
   for (i = 0; i < n; i++)
   {
      obj *o = obj_get((uint64_t)s[i], OBJ_SET);
      touch("descriptor set freed", (uint64_t)s[i], o->seq, 0);
      o->seq = 0;
   }
   return real_free_sets(d, p, n, s);
}

#define WRAP(fn, real, wrapper) \
   if (!strcmp(name, fn)) { *(PFN_vkVoidFunction *)&real = f; return (PFN_vkVoidFunction)wrapper; }

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL w_gdpa(VkDevice d, const char *name);

static PFN_vkVoidFunction wrap(PFN_vkVoidFunction f, const char *name)
{
   if (!f)
      return NULL;
   WRAP("vkCreateCommandPool", real_create_pool, w_create_pool)
   WRAP("vkCreateFence", real_create_fence, w_create_fence)
   WRAP("vkAllocateDescriptorSets", real_alloc_sets, w_alloc_sets)
   WRAP("vkGetFenceStatus", real_fence_status, w_fence_status)
   WRAP("vkResetCommandPool", real_reset_pool, w_reset_pool)
   WRAP("vkAllocateCommandBuffers", real_alloc_cmd, w_alloc_cmd)
   WRAP("vkBeginCommandBuffer", real_begin_cmd, w_begin_cmd)
   WRAP("vkResetCommandBuffer", real_reset_cmd, w_reset_cmd)
   WRAP("vkCmdBindDescriptorSets", real_bind_sets, w_bind_sets)
   WRAP("vkQueueSubmit", real_submit, w_submit)
   WRAP("vkResetFences", real_reset_fences, w_reset_fences)
   WRAP("vkWaitForFences", real_wait_fences, w_wait_fences)
   WRAP("vkQueueWaitIdle", real_queue_idle, w_queue_idle)
   WRAP("vkDeviceWaitIdle", real_device_idle, w_device_idle)
   WRAP("vkUpdateDescriptorSets", real_update_sets, w_update_sets)
   WRAP("vkFreeDescriptorSets", real_free_sets, w_free_sets)
   if (!strcmp(name, "vkGetDeviceProcAddr"))
   {
      real_gdpa = (PFN_vkGetDeviceProcAddr)f;
      return (PFN_vkVoidFunction)w_gdpa;
   }
   return f;
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL w_gdpa(VkDevice d, const char *name)
{
   return wrap(real_gdpa(d, name), name);
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL w_gipa(VkInstance inst, const char *name)
{
   return inst ? wrap(gipa(inst, name), name) : gipa(inst, name);
}

/* ---- the frontend ---- */

static void log_cb(enum retro_log_level level, const char *fmt, ...)
{
   va_list ap;
   if (level < RETRO_LOG_WARN && !getenv("VKS_VERBOSE"))
      return;
   va_start(ap, fmt);
   vfprintf(stderr, fmt, ap);
   va_end(ap);
}

static bool environ_cb(unsigned cmd, void *data)
{
   const char *dir = getenv("VKS_DIR") ? getenv("VKS_DIR") : ".";
   int i;
   switch (cmd)
   {
      case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
         ((struct retro_log_callback *)data)->log = log_cb;
         return true;
      case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
      case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
      case RETRO_ENVIRONMENT_GET_CORE_ASSETS_DIRECTORY:
         *(const char **)data = dir;
         return true;
      case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
         return *(const enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_XRGB8888
            || *(const enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565
            || *(const enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_0RGB1555;
      case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
      case RETRO_ENVIRONMENT_SET_VARIABLES:
         return true;
      case RETRO_ENVIRONMENT_GET_CAN_DUPE:
         *(bool *)data = true;
         return true;
      case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
         *(bool *)data = false;
         return true;
      case RETRO_ENVIRONMENT_GET_VARIABLE:
      {
         struct retro_variable *var = (struct retro_variable *)data;
         for (i = 0; i < nopts; i++)
            if (!strcmp(opt_keys[i], var->key))
            {
               var->value = opt_vals[i];
               return true;
            }
         var->value = NULL;
         return false;
      }
      case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:
         *(unsigned *)data = RETRO_HW_CONTEXT_VULKAN;
         return true;
      case RETRO_ENVIRONMENT_SET_HW_RENDER:
      {
         const struct retro_hw_render_callback *cb = (const struct retro_hw_render_callback *)data;
         if (cb->context_type != RETRO_HW_CONTEXT_VULKAN)
            return false;
         hw = *cb;
         have_hw = 1;
         return true;
      }
      case RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE:
         *(const struct retro_hw_render_interface **)data = (const struct retro_hw_render_interface *)&iface;
         return true;
      case RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE:
      {
         const struct retro_hw_render_context_negotiation_interface *n =
            (const struct retro_hw_render_context_negotiation_interface *)data;
         if (n->interface_type != RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN)
            return false;
         neg = (const struct retro_hw_render_context_negotiation_interface_vulkan *)data;
         return true;
      }
      case RETRO_ENVIRONMENT_GET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_SUPPORT:
      {
         struct retro_hw_render_context_negotiation_interface *n =
            (struct retro_hw_render_context_negotiation_interface *)data;
         n->interface_version = n->interface_type == RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN ? 2 : 0;
         return true;
      }
      default:
         return false;
   }
}

static unsigned handed;
static void video_cb(const void *d, unsigned w, unsigned h, size_t p) { (void)d; (void)w; (void)h; (void)p; }
static void audio_cb(int16_t l, int16_t r) { (void)l; (void)r; }
static size_t audio_batch_cb(const int16_t *d, size_t f) { (void)d; return f; }
static void input_poll_cb(void) { }
static int16_t input_state_cb(unsigned p, unsigned d, unsigned i, unsigned id) { (void)p; (void)d; (void)i; (void)id; return 0; }

static void set_image(void *h, const struct retro_vulkan_image *image, uint32_t n, const VkSemaphore *sem, uint32_t family)
{
   (void)h; (void)n; (void)sem; (void)family;
   if (image != NULL)
      handed++;
}

static uint32_t get_sync_index(void *h) { (void)h; return cur_index; }
static uint32_t get_sync_index_mask(void *h) { (void)h; return cur_mask; }
static void set_command_buffers(void *h, uint32_t n, const VkCommandBuffer *c) { (void)h; (void)n; (void)c; }

/* The index's last frame done: everything submitted up to its fence */
static void wait_sync_index(void *h)
{
   (void)h;
   waits++;
   waits_this_frame++;
   if (fe_pending[cur_index])
   {
      real_wait_fences(iface.device, 1, &fe_fence[cur_index], VK_TRUE, UINT64_MAX);
      real_reset_fences(iface.device, 1, &fe_fence[cur_index]);
      fe_pending[cur_index] = 0;
      if (fe_seq[cur_index] > retired_seq)
         retired_seq = fe_seq[cur_index];
   }
}

static void lock_queue(void *h) { (void)h; }
static void unlock_queue(void *h) { (void)h; }
static void set_signal_semaphore(void *h, VkSemaphore s) { (void)h; (void)s; }

static VKAPI_ATTR VkBool32 VKAPI_CALL debug_cb(VkDebugUtilsMessageSeverityFlagBitsEXT sev,
      VkDebugUtilsMessageTypeFlagsEXT type, const VkDebugUtilsMessengerCallbackDataEXT *d, void *u)
{
   (void)type; (void)u;
   if (sev & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
   {
      validation_errors++;
      fprintf(stderr, "vk_sync: validation: %s\n", d->pMessage);
   }
   return VK_FALSE;
}

static int finish(int code)
{
   fflush(stdout);
   fflush(stderr);
   _Exit(code);
   return code;
}

/* (frame @f's mask: 0x3, 0x7 from a third of the run, 0x3 from two thirds) */
static uint32_t mask_of(unsigned f)
{
   return f >= frames_total / 3 && f < 2 * frames_total / 3 ? 0x7u : 0x3u;
}

static uint32_t rng_state;
static uint32_t next_index(uint32_t mask)
{
   uint32_t n = 0;
   while (n < 32 && (mask >> n) != 0)
      n++;
   rng_state = rng_state * 1103515245u + 12345u;
   return (rng_state >> 16) % n;
}

typedef void (*set_env_t)(retro_environment_t);
typedef void (*set_video_t)(retro_video_refresh_t);
typedef void (*set_audio_t)(retro_audio_sample_t);
typedef void (*set_audio_batch_t)(retro_audio_sample_batch_t);
typedef void (*set_poll_t)(retro_input_poll_t);
typedef void (*set_state_t)(retro_input_state_t);
typedef void (*init_t)(void);
typedef void (*run_t)(void);
typedef bool (*load_game_t)(const struct retro_game_info *);
typedef void (*av_info_t)(struct retro_system_av_info *);
#define CORE_FN(type, name) type name = (type)dlsym(core, #name)

int main(int argc, char **argv)
{
   void *core, *vk;
   struct retro_game_info game;
   VkApplicationInfo app;
   VkInstanceCreateInfo ici;
   VkDebugUtilsMessengerCreateInfoEXT dci;
   VkLayerProperties layers[64];
   uint32_t nlayers = 64, ngpu = 1, i;
   const char *layer = "VK_LAYER_KHRONOS_validation";
   const char *iexts[2];
   uint32_t niexts = 0;
   int validation = 0;
   VkInstance instance;
   VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
   VkPhysicalDevice gpu;
   struct retro_vulkan_context ctx;
   PFN_vkCreateInstance p_vkCreateInstance;
   PFN_vkEnumerateInstanceLayerProperties p_layers;
   PFN_vkEnumeratePhysicalDevices p_gpus;
   PFN_vkCreateFence p_fence;
   PFN_vkQueueSubmit p_submit;
   PFN_vkQueueWaitIdle p_idle;
   VkFenceCreateInfo fci;
   uint32_t last_mask = 0;
   struct timespec t0, t1;

   if (argc < 4)
   {
      fprintf(stderr, "usage: vk_sync core content frames [key=value ...]\n");
      return 2;
   }
   frames_total = (unsigned)atoi(argv[3]);
   rng_state = getenv("VKS_SEED") ? (uint32_t)atoi(getenv("VKS_SEED")) : 7u;
   for (i = 4; i < (uint32_t)argc && nopts < 64; i++)
   {
      char *eq = strchr(argv[i], '=');
      if (!eq)
         continue;
      *eq = '\0';
      opt_keys[nopts] = argv[i];
      opt_vals[nopts++] = eq + 1;
   }

   if (!(core = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL)))
   {
      fprintf(stderr, "vk_sync: cannot load %s\n", argv[1]);
      return 2;
   }
   {
      CORE_FN(set_env_t, retro_set_environment);
      CORE_FN(set_video_t, retro_set_video_refresh);
      CORE_FN(set_audio_t, retro_set_audio_sample);
      CORE_FN(set_audio_batch_t, retro_set_audio_sample_batch);
      CORE_FN(set_poll_t, retro_set_input_poll);
      CORE_FN(set_state_t, retro_set_input_state);
      CORE_FN(init_t, retro_init);
      CORE_FN(load_game_t, retro_load_game);
      CORE_FN(av_info_t, retro_get_system_av_info);
      struct retro_system_av_info av;
      retro_set_environment(environ_cb);
      retro_init();
      retro_set_video_refresh(video_cb);
      retro_set_audio_sample(audio_cb);
      retro_set_audio_sample_batch(audio_batch_cb);
      retro_set_input_poll(input_poll_cb);
      retro_set_input_state(input_state_cb);
      memset(&game, 0, sizeof(game));
      game.path = argv[2];
      if (!retro_load_game(&game))
      {
         fprintf(stderr, "vk_sync: retro_load_game failed\n");
         return finish(2);
      }
      retro_get_system_av_info(&av);
   }
   if (!have_hw || !neg || neg->interface_version < 2 || !neg->create_device2)
   {
      fprintf(stderr, "vk_sync: the core did not ask for Vulkan with negotiation v2\n");
      return finish(1);
   }
   if (!(vk = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL)))
   {
      fprintf(stderr, "vk_sync: no Vulkan loader\n");
      return finish(2);
   }
   gipa = (PFN_vkGetInstanceProcAddr)dlsym(vk, "vkGetInstanceProcAddr");
   p_vkCreateInstance = (PFN_vkCreateInstance)gipa(VK_NULL_HANDLE, "vkCreateInstance");
   p_layers = (PFN_vkEnumerateInstanceLayerProperties)gipa(VK_NULL_HANDLE, "vkEnumerateInstanceLayerProperties");
   if (p_layers(&nlayers, layers) >= 0)
      for (i = 0; i < nlayers; i++)
         if (!strcmp(layers[i].layerName, layer))
            validation = 1;
   iexts[niexts++] = "VK_KHR_surface";
   if (validation)
      iexts[niexts++] = "VK_EXT_debug_utils";
   memset(&app, 0, sizeof(app));
   app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
   app.apiVersion = VK_API_VERSION_1_1;
   if (neg->get_application_info && neg->get_application_info())
      app = *neg->get_application_info();
   if (app.apiVersion < VK_API_VERSION_1_1)
      app.apiVersion = VK_API_VERSION_1_1;
   memset(&dci, 0, sizeof(dci));
   dci.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
   dci.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
   dci.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT;
   dci.pfnUserCallback = debug_cb;
   memset(&ici, 0, sizeof(ici));
   ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
   ici.pApplicationInfo = &app;
   ici.enabledExtensionCount = niexts;
   ici.ppEnabledExtensionNames = iexts;
   if (validation)
   {
      ici.pNext = &dci;
      ici.enabledLayerCount = 1;
      ici.ppEnabledLayerNames = &layer;
   }
   if (p_vkCreateInstance(&ici, NULL, &instance) != VK_SUCCESS)
   {
      fprintf(stderr, "vk_sync: vkCreateInstance failed\n");
      return finish(2);
   }
   if (validation)
   {
      PFN_vkCreateDebugUtilsMessengerEXT create_messenger = (PFN_vkCreateDebugUtilsMessengerEXT)
         gipa(instance, "vkCreateDebugUtilsMessengerEXT");
      if (!create_messenger || create_messenger(instance, &dci, NULL, &messenger) != VK_SUCCESS)
         return finish(2);
   }
   p_gpus = (PFN_vkEnumeratePhysicalDevices)gipa(instance, "vkEnumeratePhysicalDevices");
   if (p_gpus(instance, &ngpu, &gpu) < 0 || !ngpu)
   {
      fprintf(stderr, "vk_sync: no GPU\n");
      return finish(2);
   }
   memset(&ctx, 0, sizeof(ctx));
   if (!neg->create_device2(&ctx, instance, gpu, VK_NULL_HANDLE, w_gipa, NULL, NULL))
   {
      fprintf(stderr, "vk_sync: create_device2 failed\n");
      return finish(1);
   }
   /* (the frontend's own calls are not the core's: not watched) */
   real_gdpa = (PFN_vkGetDeviceProcAddr)gipa(instance, "vkGetDeviceProcAddr");
   p_fence = (PFN_vkCreateFence)real_gdpa(ctx.device, "vkCreateFence");
   p_submit = (PFN_vkQueueSubmit)real_gdpa(ctx.device, "vkQueueSubmit");
   p_idle = (PFN_vkQueueWaitIdle)real_gdpa(ctx.device, "vkQueueWaitIdle");
   real_wait_fences = (PFN_vkWaitForFences)real_gdpa(ctx.device, "vkWaitForFences");
   real_reset_fences = (PFN_vkResetFences)real_gdpa(ctx.device, "vkResetFences");
   memset(&fci, 0, sizeof(fci));
   fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
   for (i = 0; i < VKS_INDICES; i++)
      if (p_fence(ctx.device, &fci, NULL, &fe_fence[i]) != VK_SUCCESS)
         return finish(2);

   memset(&iface, 0, sizeof(iface));
   iface.interface_type         = RETRO_HW_RENDER_INTERFACE_VULKAN;
   iface.interface_version      = RETRO_HW_RENDER_INTERFACE_VULKAN_VERSION;
   iface.instance               = instance;
   iface.gpu                    = gpu;
   iface.device                 = ctx.device;
   iface.get_device_proc_addr   = w_gdpa;
   iface.get_instance_proc_addr = w_gipa;
   iface.queue                  = ctx.queue;
   iface.queue_index            = ctx.queue_family_index;
   iface.set_image              = set_image;
   iface.get_sync_index         = get_sync_index;
   iface.get_sync_index_mask    = get_sync_index_mask;
   iface.set_command_buffers    = set_command_buffers;
   iface.wait_sync_index        = wait_sync_index;
   iface.lock_queue             = lock_queue;
   iface.unlock_queue           = unlock_queue;
   iface.set_signal_semaphore   = set_signal_semaphore;

   {
      CORE_FN(run_t, retro_run);
      cur_mask = last_mask = mask_of(0);
      hw.context_reset();
      for (frame_no = 0; frame_no < frames_total; frame_no++)
      {
         cur_mask = mask_of(frame_no);
         mask_changed = cur_mask != last_mask;
         if (mask_changed)
         {
            /* (a swapchain made again: the frontend's frames done, its
             * fences let go of; what the core submitted is the core's to
             * wait for) */
            p_idle(ctx.queue);
            for (i = 0; i < VKS_INDICES; i++)
               if (fe_pending[i])
               {
                  real_reset_fences(ctx.device, 1, &fe_fence[i]);
                  fe_pending[i] = 0;
               }
         }
         last_mask = cur_mask;
         cur_index = next_index(cur_mask);
         waits_this_frame = touches_this_frame = resets_this_frame = 0;
         clock_gettime(CLOCK_MONOTONIC, &t0);
         in_run = 1;
         retro_run();
         in_run = 0;
         clock_gettime(CLOCK_MONOTONIC, &t1);
         {
            /* (each frame at least VKS_FRAME_MS, as a frontend waiting for
             * the display has them: a renderer made again after a change
             * of mask has its pipelines made in that time) */
            const long ms = (long)(t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000;
            const long want = getenv("VKS_FRAME_MS") ? atol(getenv("VKS_FRAME_MS")) : 16;
            if (ms < want)
            {
               struct timespec p;
               p.tv_sec = (want - ms) / 1000;
               p.tv_nsec = ((want - ms) % 1000) * 1000000L;
               nanosleep(&p, NULL);
            }
         }
         if (touches_this_frame && !waits_this_frame && !mask_changed)
         {
            /* (a frame whose mask changed is set up for it first, waiting
             * for the core's own work: its touches need no wait) */
            frames_touched_unwaited++;
            fprintf(stderr, "vk_sync: frame %u (index %u): %u touches, no wait_sync_index\n", frame_no, cur_index,
                  touches_this_frame);
         }
         if (getenv("VKS_TRACE"))
            printf("vk_sync: frame %u index %u: %u command pools reset, %u waits\n", frame_no, cur_index,
                  resets_this_frame, waits_this_frame);
         if (resets_this_frame > renders_max)
            renders_max = resets_this_frame;
         /* the frontend's frame, behind the core's work (its fence's last
          * one waited for first where the core did not wait for it: what
          * that covers is not the core's to count as done) */
         if (fe_pending[cur_index])
         {
            real_wait_fences(ctx.device, 1, &fe_fence[cur_index], VK_TRUE, UINT64_MAX);
            real_reset_fences(ctx.device, 1, &fe_fence[cur_index]);
         }
         if (p_submit(ctx.queue, 0, NULL, fe_fence[cur_index]) != VK_SUCCESS)
            return finish(2);
         fe_seq[cur_index] = ++submit_seq;
         fe_pending[cur_index] = 1;
      }
   }
   printf("vk_sync: %u frames, %u waits, %u frames touched without one, %u pictures handed over, "
         "at most %u command pools reset in a frame%s\n", frames_total, waits, frames_touched_unwaited, handed,
         renders_max, validation ? ", validation on" : "");
   if (violations || validation_errors || frames_touched_unwaited || handed == 0)
   {
      fprintf(stderr, "vk_sync: FAIL: %u touched or waited out of turn, %d validation errors\n", violations, validation_errors);
      return finish(1);
   }
   return finish(0);
}
