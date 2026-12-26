/* snprintf(), strcasecmp() and the timers, which a C89 compile of the C
 * library's headers leaves out */
#if !defined(_MSC_VER) && !defined(_DEFAULT_SOURCE)
#define _DEFAULT_SOURCE
#endif
#if defined(HAVE_VULKAN) || defined(HAVE_D3D11) || defined(HAVE_D3D12) || defined(HAVE_METAL)
/* (the renderers that have the HDR output: Color Format) */
#define HAVE_HDR_OUTPUT
#include "serialize.h"
#include "rend/hdr/hdr_libretro.h"
#include "rend/hdr/hdr_output.h"
#endif
#include <stdio.h>
#include <limits.h>
#include <compat/fopen_utf8.h>
#include <compat/strl.h>
#include <stdarg.h>
#include <math.h>
#include "types.h"

#ifdef HAVE_LIBNX
#include <stdlib.h>
#include <string.h>
#include <switch.h>

/* strdup seems to be missing on the dkp toolchain */
/* TODO: Investigate more */
char* strdup(const char *str)
{
	size_t size = strlen(str) + 1;
	char *copy;

	if ((copy = malloc(size)) == NULL)
		return(NULL);
	(void)memcpy(copy, str, size);
	return(copy);
}

#endif

#include <sys/stat.h>
#include <file/file_path.h>
#include <streams/file_stream.h>
#include "deps/coreio/coreio.h"

#include <libretro.h>

#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
#include <glsm/glsm.h>
#endif
#if defined(HAVE_D3D9) || defined(HAVE_D3D11) || defined(HAVE_D3D12)
/* (before anything that has hw/pvr/pvr_regs.h's macros) */
#include "rend/d3d_system.h"
#include <libretro_d3d.h>
#endif
#ifdef HOST_SWITCH
#include "switch_host.h"
#endif
#include "rend/rend_method.h"
#include "rend/upscaler.h"
#ifdef HAVE_VULKAN
#include <libretro_vulkan.h>
#endif
#include "rend/rtt_watch.h"
/* (rend/TexCache.h) */
void texcache_scratch_largest(void);
#ifdef HAVE_DEKO3D
#include <libretro_deko3d.h>
#endif
#ifdef HAVE_METAL
#include <libretro_metal.h>
#endif
#include "lr_contexts.h"
#include "hw/pvr/Renderer_if.h"
#include "rend/gles/ta_decoder_gl.h"
#include "rend/gles/glprogram_cache.h"
#include "rend/last_picture.h"
#include "rend/tile/compute_frame.h"
#include <retro_atomic.h>
#include <retro_timers.h>
#include <rthreads/rthreads.h>
#include "emulator.h"
#include "emu_baton.h"
#include "input_latch.h"
#include "../rend/rend.h"
#include "../hw/sh4/sh4_mem.h"
#include "../hw/sh4/sh4_if.h"
#include "../hw/sh4/modules/mmu.h"
#include "../hw/sh4/sh4_sched.h"
#include "../hw/sh4/dyna/blockmanager.h"
#include "lr_input.h"
#include "lr_disk.h"
#include "hw/maple/maple_cfg.h"
#include "hw/maple/maple_if.h"
#include "hw/maple/vmu_beep.h"
#include "oslib/audiostream.h"
#include "hw/maple/maple_cfg.h"
#include "../hw/pvr/spg.h"
#include "../hw/pvr/ta.h"
#include "../hw/naomi/naomi_cart.h"
#include "../hw/naomi/naomi_periph.h"
#include "../hw/naomi/midiffb.h"
#include "../hw/flashrom/flashrom.h"
#include <encodings/crc32.h>
#include "../savewriter.h"
#include "../archive/archive.h"
#include "../imgread/common.h"
#include "../hw/aica/dsp.h"
#include "cheats.h"
#include "patch/patch_manager.h"
#include "hle/hle.h"
#include "reios/reios.h"
#include "rend/custom_texture.h"
#include "network/netservice.h"

#if defined(_XBOX) || defined(_WIN32)
char slash = '\\';
#else
char slash = '/';
#endif


#define RETRO_ENVIRONMENT_RETROARCH_START_BLOCK 0x800000

#define RETRO_ENVIRONMENT_SET_SAVE_STATE_IN_BACKGROUND (2 | RETRO_ENVIRONMENT_RETROARCH_START_BLOCK)
                                            /* bool * --
                                            * Boolean value that tells the front end to save states in the
                                            * background or not.
                                            */

#define RETRO_ENVIRONMENT_GET_CLEAR_ALL_THREAD_WAITS_CB (3 | RETRO_ENVIRONMENT_RETROARCH_START_BLOCK)
                                            /* retro_environment_t * --
                                            * Provides the callback to the frontend method which will cancel
                                            * all currently waiting threads.  Used when coordination is needed
                                            * between the core and the frontend to gracefully stop all threads.
                                            */

#define RETRO_ENVIRONMENT_POLL_TYPE_OVERRIDE (4 | RETRO_ENVIRONMENT_RETROARCH_START_BLOCK)
                                            /* unsigned * --
                                            * Tells the frontend to override the poll type behavior. 
                                            * Allows the frontend to influence the polling behavior of the
                                            * frontend.
                                            *
                                            * Will be unset when retro_unload_game is called.
                                            *
                                            * 0 - Don't Care, no changes, frontend still determines polling type behavior.
                                            * 1 - Early
                                            * 2 - Normal
                                            * 3 - Late
                                            */

#include "libretro_core_option_defines.h"
#include "libretro_core_options.h"

u32 fskip;
char save_dir[PATH_MAX];
char eeprom_file[PATH_MAX];
char nvmem_file[PATH_MAX];
char nvmem_file2[PATH_MAX];		/* AtomisWave */
bool boot_to_bios;

static bool devices_need_refresh = false;


static bool categoriesSupported = false;

#include "pad_state.h"
u32 kcode[4] = {0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF};
u8 rt[4] = {0, 0, 0, 0};
u8 lt[4] = {0, 0, 0, 0};
u32 vks[4];
s8 joyx[4], joyy[4];
s8 joyrx[4], joyry[4];
bool enable_purupuru = true;

unsigned per_content_vmus = 0;

static bool first_run = true;


struct retro_perf_callback perf_cb;
retro_get_cpu_features_t perf_get_cpu_features_cb = NULL;

/* Callbacks */
retro_log_printf_t         log_cb = NULL;
retro_video_refresh_t      video_cb = NULL;
retro_input_poll_t         poll_cb = NULL;
static retro_input_state_t frontend_input_cb = NULL;
retro_audio_sample_batch_t audio_batch_cb = NULL;
retro_environment_t        environ_cb = NULL;
retro_environment_t        frontend_clear_thread_waits_cb = NULL;


static void refresh_devices(bool first_startup);

char *game_data;
char g_base_name[128];
char game_dir[1024];
char game_dir_no_slash[1024];
char vmu_dir_no_slash[PATH_MAX];
char content_name[PATH_MAX];
char g_roms_dir[PATH_MAX];
#if !defined(TARGET_NO_THREADS)
static void *emu_thread_func(void *);
static retro_atomic_int_t emu_thread_leaves_machine;
/* The Threaded Rendering option changed while the game runs: +1 on, -1 off (libretro thread only) */
static int threading_pending;
static void apply_threading(void);
static sthread_t *emu_thread;
static bool emu_thread_started = false;   /* libretro thread only */
#endif
retro_atomic_int_t reset_requested;

bool game_loaded = false;

#if !defined(TARGET_NO_THREADS)
/* Threaded rendering: the machine runs here, one frame for each retro_run.
 * dc_run() comes back at the end of a frame (os_DoEvents) exactly as it does in
 * retro_run when rendering is not threaded. */
static void *emu_thread_func(void *param)
{
   (void)param;
   rtt_watch_emu_thread();
   while (emu_baton_wait_for_frame(&emu_baton))
   {
      if (retro_atomic_load_acquire_int(&reset_requested))
      {
         dc_reset(false);
         retro_atomic_store_release_int(&reset_requested, 0);
      }
      dc_run();
      emu_baton_end_frame(&emu_baton);
   }

   /* Told to go because the game is closed: the machine goes with it. Told
    * to go because threaded rendering was turned off: it is left as it
    * is, for the libretro thread to run. */
   if (!retro_atomic_load_acquire_int(&emu_thread_leaves_machine))
      dc_term();

   return NULL;
}

static void emu_thread_entry(void *param)
{
   emu_thread_func(param);
}

/* The emulation thread waited for, once it has been told to go */
static void emu_thread_join(void)
{
   if (emu_thread != NULL)
   {
      sthread_join(emu_thread);
      emu_thread = NULL;
   }
}

static void emu_hold(void)
{
   emu_baton_hold(&emu_baton);
}

static void emu_release(void)
{
   emu_baton_release(&emu_baton);
}
#endif

/* The Threaded Rendering option was changed while the game runs. Between
 * two frames the emulation thread is asleep and outside the machine, which
 * stops at every vblank whichever thread runs it: the thread is told to go
 * and leave the machine as it is, or is started by the next frame as it is
 * by the first. Nothing else is set up for one way or the other. */
static void apply_threading(void)
{
   const bool on                 = threading_pending > 0;
   bool save_state_in_background = on;
   unsigned poll_type            = on ? 1 /* POLL_TYPE_EARLY */ : 0;

   threading_pending = 0;
#if !defined(TARGET_NO_THREADS)
   if (!on && emu_thread_started)
   {
      emu_hold();
      retro_atomic_store_release_int(&emu_thread_leaves_machine, 1);
      emu_baton_tell_thread_to_exit(&emu_baton);
      emu_thread_join();
      emu_thread_started = false;
      emu_baton_thread_gone(&emu_baton);
      retro_atomic_store_release_int(&emu_thread_leaves_machine, 0);
      /* (a reset the thread was to make at its next frame) */
      if (retro_atomic_load_acquire_int(&reset_requested))
      {
         dc_reset(false);
         retro_atomic_store_release_int(&reset_requested, 0);
      }
   }
   settings.rend.ThreadedRendering = on;
   first_run                       = on;
   environ_cb(RETRO_ENVIRONMENT_SET_SAVE_STATE_IN_BACKGROUND, &save_state_in_background);
   environ_cb(RETRO_ENVIRONMENT_POLL_TYPE_OVERRIDE, &poll_type);
#else
   (void)save_state_in_background;
   (void)poll_type;
#endif
}

void retro_set_video_refresh(retro_video_refresh_t cb)
{
   video_cb = cb;
}

void retro_set_audio_sample(retro_audio_sample_t cb)
{
   /* Nothing to do here */
}

void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb)
{
   audio_batch_cb = cb;
}

void retro_set_input_poll(retro_input_poll_t cb)
{
   poll_cb = cb;
}

/* The frontend's input is polled once a retro_run, as late as it can be:
 * when the game first asks for its inputs in the frame (the maple bus
 * transfer that reads the controllers, a NAOMI's I/O board), or at the
 * end of a frame in which it does not ask. A frontend that reads its
 * devices when the core polls (RetroArch's "Normal" polling) then hands
 * the game the pad as it is at the moment the game reads it. It used to
 * be polled at the end of each frame, for the next one: a press that came
 * while the frontend waited for the screen between two frames was read a
 * frame late. (RetroArch's "Late" polling reads at the first input_state
 * after a poll, and its "Early" before each retro_run, either way.)
 *
 * Threaded rendering polls at the start of retro_run, on the libretro
 * thread, before the emulation thread runs the frame (CaptureInput()). */
static bool input_polled;

static void input_poll_once(void)
{
   if (input_polled)
      return;
   input_polled = true;
   if (poll_cb != NULL)
      poll_cb();
}

static int16_t input_state_polled(unsigned port, unsigned device, unsigned index, unsigned id)
{
   input_poll_once();
   return frontend_input_cb(port, device, index, id);
}

void retro_set_input_state(retro_input_state_t cb)
{
   frontend_input_cb = cb;
   input_cb = cb != NULL ? input_state_polled : NULL;
}


void retro_set_environment(retro_environment_t cb)
{
   static const struct retro_controller_description ports_default[] =
   {
		 { "Controller",	RETRO_DEVICE_JOYPAD },
		 { "Arcade Stick",	RETRO_DEVICE_ASCIISTICK },
		 { "Keyboard",		RETRO_DEVICE_KEYBOARD },
		 { "Mouse",			RETRO_DEVICE_MOUSE },
		 { "Light Gun",		RETRO_DEVICE_LIGHTGUN },
		 { "Twin Stick",	RETRO_DEVICE_TWINSTICK },
		 { "Saturn Twin-Stick",	RETRO_DEVICE_TWINSTICK_SATURN },
		 { "Pointer",		RETRO_DEVICE_POINTER },
		 { 0 },
   };
   static const struct retro_controller_info ports[] = {
           { ports_default,  8 },
           { ports_default,  8 },
           { ports_default,  8 },
           { ports_default,  8 },
           { 0 },
   };
   struct retro_vfs_interface_info vfs_iface_info;

   environ_cb = cb;

   /* Use the frontend's VFS for all file I/O when it provides one; the local
    * vfs_implementation (UTF-8-safe everywhere) is the fallback. Every file
    * open in the core goes through libretro-common filestream and therefore
    * through this interface. */
   vfs_iface_info.required_interface_version = 1;
   vfs_iface_info.iface = NULL;
   if (cb(RETRO_ENVIRONMENT_GET_VFS_INTERFACE, &vfs_iface_info))
   {
      filestream_vfs_init(&vfs_iface_info);
      /* The frontend says which version it has: from v7 it maps content
       * files itself, and coreio reads them in place from its mapping */
      core_io_frontend_maps(vfs_iface_info.iface
            && vfs_iface_info.required_interface_version >= 7);
   }

   libretro_set_core_options(environ_cb, &categoriesSupported);

   environ_cb(RETRO_ENVIRONMENT_SET_CONTROLLER_INFO, (void*)ports);
}

void retro_keyboard_event(bool down, unsigned keycode, uint32_t character, uint16_t key_modifiers);
static void patch_disc_changed(struct Disc *d, bool real);

/* Now comes the interesting stuff */

void retro_init(void)
{
   struct retro_log_callback log;
   unsigned color_mode = RETRO_PIXEL_FORMAT_XRGB8888;
   struct retro_keyboard_callback kb_callback;

   screen_width  = 640;
   screen_height = 480;
   DiscChanged   = patch_disc_changed;
   /* Logging */
   if (environ_cb(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &log))
      log_cb = log.log;
   else
      log_cb = NULL;

   if (environ_cb(RETRO_ENVIRONMENT_GET_PERF_INTERFACE, &perf_cb))
      perf_get_cpu_features_cb = perf_cb.get_cpu_features;
   else
      perf_get_cpu_features_cb = NULL;

   /* Set color mode */
   environ_cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &color_mode);

   environ_cb(RETRO_ENVIRONMENT_GET_CLEAR_ALL_THREAD_WAITS_CB, &frontend_clear_thread_waits_cb);

   lr_input_init();
   kb_callback.callback = retro_keyboard_event;
   environ_cb(RETRO_ENVIRONMENT_SET_KEYBOARD_CALLBACK, &kb_callback);

   if (environ_cb(RETRO_ENVIRONMENT_GET_INPUT_BITMASKS, NULL))
      libretro_supports_bitmasks = true;

   lr_disk_init_interface(environ_cb);
#if !defined(TARGET_NO_THREADS)
   /* Who has the machine, and the frame-by-frame handshake between
    * retro_run and the emulation thread (emu_baton.h) */
   if (!emu_baton_init(&emu_baton))
      abort();
#endif
}

void retro_deinit(void)
{
   first_run = true;
   last_picture_drop();

   /* When auto-save states are enabled this is needed to prevent the core from shutting down before */
   /* any save state actions are still running - which results in partial saves */
#if !defined(TARGET_NO_THREADS)
   emu_hold();
   emu_release();
   emu_baton_free(&emu_baton);
#endif

   libretro_supports_bitmasks = false;
#if defined(HOST_SWITCH) && defined(REC_ASKS_FOR_CODE)
   recSh4_FreeCodeCache();
#endif
}


static bool is_dupe = false;
/* The Internal Resolution option: how many times 640x480. */
static unsigned internal_scale = 1;
static bool resize_pending;
static unsigned context_resets;
static int pending_width, pending_height;
static void apply_new_size(void);
static void take_pending_size(void);

/* av_info caching + refresh-rate change detection (see retro_run). */
static struct retro_system_av_info g_av_info;
static double last_av_fps = 0.0;
static double pending_av_fps = 0.0;
static int    pending_av_fps_count = 0;
#include "hw/gdrom/gdromv3.h"
static bool rotate_screen = false;

/* Whether the OpenGL context can have GPU-side TA processing (OpenGL 4.3,
 * persistently mapped buffers): -1 until there is one (context_reset()) */
static int gl_ta_possible = -1;

/* The shape a Patch Manager title's Widescreen draws the game at, 0 for
 * none (pdc_patch_manager_wide()): the widescreen hack's, that wide */
static unsigned patch_wide;

/* The picture's width with the widescreen hack, in widths of 4:3, for a
 * shape of PDC_PATCH_WIDE_* (16:9 for anything else, the option's own) */
static void wide_scale(unsigned shape, u8 *num, u8 *den)
{
   switch (shape)
   {
      case PDC_PATCH_WIDE_21_9:
         *num = 7;
         *den = 4;
         return;
      case PDC_PATCH_WIDE_32_9:
         *num = 8;
         *den = 3;
         return;
      default:
         break;
   }
   *num = 4;
   *den = 3;
}

/* The widescreen hack as its option has it (@option), or as a title's
 * Widescreen has it, which needs no option of the core's */
static void wide_settings(bool option)
{
   settings.rend.WideScreen      = option || patch_wide != 0;
   settings.rend.WideScreenWindow = patch_wide != 0;
   wide_scale(patch_wide, &settings.rend.WideScreenNum, &settings.rend.WideScreenDen);
   if (rotate_screen)
      settings.rend.WideScreen = 0;
}

/* Expansion RAM Enhancements' value, as patch_manager_memory() read it */
static unsigned patch_xram_value;

/* The Patch Manager's list of the disc's files, made when a disc is put
 * in the drive (imgread's DiscChanged): a sector's 2048 bytes of user
 * data from the image */
static int patch_disc_sector(void *from, u8 *to, u32 fad)
{
   disc_read_sectors((Disc *)from, fad, 1, to, 2048);
   return 1;
}

static void patch_disc_changed(struct Disc *d, bool real)
{
   u32 volume, i;

   pdc_patch_disc_closed();
   if (!d)
      return;
   /* (the high density area's start, or the last session's; the data
    * track it is in, which has an image to read) */
   volume = d->type == GdRom ? 45150 : d->session_count ? d->sessions[d->session_count - 1].StartFAD : 0;
   for (i = 0; i < d->track_count; i++)
   {
      const Track *t = &d->tracks[i];

      if (t->file && (t->CTRL & 4) && t->StartFAD <= volume && (!t->EndFAD || volume <= t->EndFAD))
      {
         pdc_patch_disc_opened(patch_disc_sector, d, volume,
               t->EndFAD ? t->EndFAD + 1 : d->EndFAD, real);
         break;
      }
   }
}

/* The Patch Manager (patch/patch_manager.h): the disc's FPS Unlock, as
 * its option has it when the game is loaded. */
static void patch_manager_start(void)
{
   const pdc_patch_title_t *title;
   struct retro_variable var;
   char key[96];
   unsigned fps = 0;
   int code = 0;

   title = settings.System == DC_PLATFORM_DREAMCAST
      ? pdc_patch_manager_find(ip_meta.product_number, sizeof(ip_meta.product_number),
            ip_meta.product_version, sizeof(ip_meta.product_version))
      : NULL;
   if (title && title->option)
   {
      snprintf(key, sizeof(key), CORE_OPTION_NAME "_%s", title->option);
      var.key   = key;
      var.value = NULL;
      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
         fps = pdc_patch_manager_fps(var.value);
   }
   if (title && title->option_code)
   {
      snprintf(key, sizeof(key), CORE_OPTION_NAME "_%s", title->option_code);
      var.key   = key;
      var.value = NULL;
      code = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value
         && !strcmp(var.value, "enabled");
   }
   /* Graphics Enhancements: the option's values after OFF, 1 and up */
   pdc_patch_manager_set_gfx(0);
   if (title && title->option_gfx)
   {
      snprintf(key, sizeof(key), CORE_OPTION_NAME "_%s", title->option_gfx);
      var.key   = key;
      var.value = NULL;
      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
         pdc_patch_manager_set_gfx(!strcmp(var.value, "2x") ? 1
               : !strcmp(var.value, "2x_nolod") ? 2 : !strcmp(var.value, "nolod") ? 3 : 0);
   }
   /* Expansion RAM Enhancements: on where the machine was made for it */
   pdc_patch_manager_set_xram(title && title->option_xram && settings.dreamcast.ExpansionRam ? patch_xram_value : 0);
   /* Fast I/O Enhancements */
   pdc_patch_manager_set_fast_io(0);
   if (title && title->option_fast_io)
   {
      snprintf(key, sizeof(key), CORE_OPTION_NAME "_%s", title->option_fast_io);
      var.key   = key;
      var.value = NULL;
      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
         /* (and "verify", the tests' own: no frontend is told of it, so
          * none has it - tools/patch/jgr_disc.sh) */
         pdc_patch_manager_set_fast_io(!strcmp(var.value, "enabled") ? 1
               : !strcmp(var.value, "verify") ? 2 : 0);
   }
   /* Widescreen: 16:9, 21:9 or 32:9 */
   pdc_patch_manager_set_wide(0);
   if (title && title->option_wide)
   {
      snprintf(key, sizeof(key), CORE_OPTION_NAME "_%s", title->option_wide);
      var.key   = key;
      var.value = NULL;
      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
         pdc_patch_manager_set_wide(pdc_patch_manager_wide_value(var.value));
   }
   patch_wide = 0;
   if (!title && settings.System == DC_PLATFORM_DREAMCAST)
   {
      /* The tests' own (tools/patch/fps_unlock_run.sh): "rate:percent[:hook]".
       * No frontend is told of this option, so none has a value for it. */
      unsigned test[3];

      test[2]   = 0;
      var.key   = CORE_OPTION_NAME "_patch_test";
      var.value = NULL;
      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value
            && sscanf(var.value, "%u:%u:%u", &test[0], &test[1], &test[2]) >= 2
            && (test[0] == 60 || test[0] == 90 || test[0] == 120))
      {
         pdc_patch_manager_start_test(test[0], test[1], test[2] != 0);
         bm_HostPagesClear();
         pdc_patch_manager_hooked(bm_HostPage);
         return;
      }
   }
   fps = pdc_patch_manager_start(title ? fps : 0, code);
   bm_HostPagesClear();
   pdc_patch_manager_hooked(bm_HostPage);
   /* (the game drawn wider, and shown so: before the frontend is told
    * the picture's size) */
   patch_wide = pdc_patch_manager_wide();
   wide_settings(settings.rend.WideScreen != 0);
   if (fps)
      NOTICE_LOG(BOOT, "[PATCH] %s: FPS Unlock %u.\n", title->product, fps);
   if (code && pdc_patch_manager_idle_loops())
      NOTICE_LOG(BOOT, "[PATCH] %s: Code Optimizations.\n", title->product);
   if (pdc_patch_manager_gfx())
      NOTICE_LOG(BOOT, "[PATCH] %s: Graphics Enhancements %u.\n", title->product,
            pdc_patch_manager_gfx());
   if (patch_wide)
      NOTICE_LOG(BOOT, "[PATCH] %s: Widescreen %u.\n", title->product, patch_wide);
   if (pdc_patch_manager_xram())
      NOTICE_LOG(BOOT, "[PATCH] %s: Expansion RAM Enhancements: %u MB main RAM, %u MB video RAM.\n",
            title->product, RAM_SIZE >> 20, VRAM_SIZE >> 20);
   if (pdc_patch_manager_fast_io())
      NOTICE_LOG(BOOT, "[PATCH] %s: Fast I/O Enhancements: %u files.\n",
            title->product, (unsigned)pdc_patch_disc_files());
}

/* Expansion RAM Enhancements: wanted for the disc about to be started
 * (its IP.BIN read from the image, the drive not yet there), the machine
 * is made with a NAOMI's memory for it. Before it is made. */
static bool patch_manager_memory(void)
{
   ip_meta_t ip;
   struct retro_variable var;
   const pdc_patch_title_t *title;
   char key[96];

   patch_xram_value = 0;
   if (settings.System != DC_PLATFORM_DREAMCAST || boot_to_bios || !game_data
         || !DiscPeekIp(game_data, (u8 *)&ip, sizeof(ip)))
      return false;
   title = pdc_patch_manager_find(ip.product_number, sizeof(ip.product_number),
         ip.product_version, sizeof(ip.product_version));
   if (!title || !title->option_xram)
      return false;
   snprintf(key, sizeof(key), CORE_OPTION_NAME "_%s", title->option_xram);
   var.key   = key;
   var.value = NULL;
   /* (and "no_cache" and "no_sections", the tests' own: no frontend is
    * told of them, so none has them - tools/patch/jgr_disc.sh) */
   patch_xram_value = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value
      ? (!strcmp(var.value, "enabled") ? 1 : !strcmp(var.value, "no_cache") ? 2
         : !strcmp(var.value, "no_sections") ? 3 : 0) : 0;
   return pdc_patch_manager_xram_wanted(ip.product_number, sizeof(ip.product_number),
         ip.product_version, sizeof(ip.product_version), patch_xram_value != 0) != 0;
}

/* A title's options are shown while its disc runs. Nothing is said
 * before a game is loaded: then nothing is known of the disc, and a load
 * that does not go through (a frontend's second instance for run-ahead)
 * must not hide what the instance that runs the game shows. */
static void patch_manager_visibility(void)
{
   struct retro_core_option_display option_display;
   const pdc_patch_title_t *current = pdc_patch_manager_current();
   char key[96];
   size_t i;

   if (!game_loaded)
      return;
   for (i = 0; i < pdc_patch_manager_titles(); i++)
   {
      const pdc_patch_title_t *title = pdc_patch_manager_title(i);

      option_display.key     = key;
      option_display.visible = title == current;
      if (title->option)
      {
         snprintf(key, sizeof(key), CORE_OPTION_NAME "_%s", title->option);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
      }
      if (title->option_code)
      {
         snprintf(key, sizeof(key), CORE_OPTION_NAME "_%s", title->option_code);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
      }
      if (title->option_gfx)
      {
         snprintf(key, sizeof(key), CORE_OPTION_NAME "_%s", title->option_gfx);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
      }
      if (title->option_wide)
      {
         snprintf(key, sizeof(key), CORE_OPTION_NAME "_%s", title->option_wide);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
      }
      if (title->option_xram)
      {
         snprintf(key, sizeof(key), CORE_OPTION_NAME "_%s", title->option_xram);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
      }
      if (title->option_fast_io)
      {
         snprintf(key, sizeof(key), CORE_OPTION_NAME "_%s", title->option_fast_io);
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
      }
   }
}

static void set_variable_visibility(void)
{
   struct retro_core_option_display option_display;
   struct retro_variable var;
   char key[256];
   unsigned i;

#ifdef HAVE_HDR_OUTPUT
   hdr_libretro_update_display(environ_cb);
#endif
   patch_manager_visibility();

   /* Show/hide NAOMI/Atomiswave options */
   option_display.visible = (SYSTEM_IS_NAOMI() ||
                             (settings.System == DC_PLATFORM_ATOMISWAVE));

   option_display.key = CORE_OPTION_NAME "_allow_service_buttons";
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
   option_display.key = CORE_OPTION_NAME "_enable_naomi_15khz_dipswitch";
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
   option_display.key = CORE_OPTION_NAME "_naomi_card_readers";
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
   option_display.key = CORE_OPTION_NAME "_naomi_wheel_ffb";
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);

   /* The Atomiswave's BIOS is its own, and there is nothing in place of it */
   option_display.visible = (settings.System != DC_PLATFORM_ATOMISWAVE);

   option_display.key = CORE_OPTION_NAME "_use_real_bios";
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);

   /* Show/hide Dreamcast options */
   option_display.visible = (settings.System == DC_PLATFORM_DREAMCAST);

   option_display.key = CORE_OPTION_NAME "_boot_to_bios";
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
   option_display.key = CORE_OPTION_NAME "_gdrom_fast_loading";
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
   option_display.key = CORE_OPTION_NAME "_cable_type";
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
   option_display.key = CORE_OPTION_NAME "_broadcast";
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
   option_display.key = CORE_OPTION_NAME "_language";
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
   option_display.key = CORE_OPTION_NAME "_force_wince";
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
   option_display.key = CORE_OPTION_NAME "_enable_purupuru";
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
   option_display.key = CORE_OPTION_NAME "_per_content_vmus";
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
   option_display.key = CORE_OPTION_NAME "_vmu_sound";
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
#ifdef ENABLE_MODEM
   option_display.key = CORE_OPTION_NAME "_network_device";
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
   option_display.key = CORE_OPTION_NAME "_dcnet";
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
#endif

   /* only show, if categories not supported */
   option_display.visible = ((settings.System == DC_PLATFORM_DREAMCAST) &&
                             (!categoriesSupported));
   option_display.key = CORE_OPTION_NAME "_show_vmu_screen_settings";
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);

   /* The frontend's temporal upscaler sets the size the picture is
    * rendered at and is its anti-aliasing (rend/upscaler.h): while it
    * has the frames, neither of these has any effect */
   option_display.visible = !upscaler_active();
   option_display.key = CORE_OPTION_NAME "_internal_resolution";
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
   option_display.key = CORE_OPTION_NAME "_ssaa";
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);

   /* Only if texture upscaling is enabled */
   option_display.visible = settings.rend.TextureUpscale > 1;
   option_display.key = CORE_OPTION_NAME "_texupscale_max_filtered_texture_size";
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);

#if defined(HAVE_DEKO3D) || defined(HAVE_METAL)
   /* What the deko3d and the Metal renderers have not (docs/deko3d.md, docs/metal.md) */
   option_display.visible = settings.pvr.rend != 11 && settings.pvr.rend != 12;
   option_display.key = CORE_OPTION_NAME "_rendering_method";
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
   option_display.visible = settings.pvr.rend != 11;	/* (Metal has these) */
   option_display.key = CORE_OPTION_NAME "_gpu_texture_decode";
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
   if (settings.pvr.rend == 11)
   {
      option_display.key = CORE_OPTION_NAME "_ssaa";
      environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
   }
#endif

#if defined(HAVE_VULKAN) || defined(HAVE_GL4) || defined(HAVE_METAL)
   /* GPU-side TA processing: with the Vulkan and Direct3D 12 renderers,
    * the Direct3D 11 ones (on NVIDIA GPUs, which the option says), and the
    * OpenGL ones where the context can have it (shown until it is known);
    * with Metal's where it does not sort per pixel */
   option_display.visible = settings.pvr.rend == 4 || settings.pvr.rend == 5
         || settings.pvr.rend == 6 || settings.pvr.rend == 7 || settings.pvr.rend == 9 || settings.pvr.rend == 10
         || (settings.pvr.rend == 12 && !rend_per_pixel_wanted)
         || ((settings.pvr.rend == 0 || settings.pvr.rend == 3) && gl_ta_possible != 0);
   option_display.key = CORE_OPTION_NAME "_ta_processing";
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
#endif

   /* Only for Vulkan. TODO Unfortunately, at startup the graphic context hasn't been determined yet. */
   /* option_display.visible = settings.pvr.rend == 4 || settings.pvr.rend == 5; */
   /* option_display.key = CORE_OPTION_NAME "_anisotropic_filtering"; */
   /* environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display); */

   /* Show/hide VMU screen options */
   if (settings.System == DC_PLATFORM_DREAMCAST)
   {
      option_display.visible = true;
      var.key = CORE_OPTION_NAME "_show_vmu_screen_settings";

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var)
          && var.value
          && !categoriesSupported)
         if (!strcmp(var.value, "disabled"))
            option_display.visible = false;
   }
   else
      option_display.visible = false;

   for (i = 0; i < 4; i++)
   {
      option_display.key = key;

      key[0] = '\0';
      snprintf(key, sizeof(key), "%s%u%s", CORE_OPTION_NAME "_vmu", i + 1, "_screen_display");
      environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
      key[0] = '\0';
      snprintf(key, sizeof(key), "%s%u%s", CORE_OPTION_NAME "_vmu", i + 1, "_screen_position");
      environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
      key[0] = '\0';
      snprintf(key, sizeof(key), "%s%u%s", CORE_OPTION_NAME "_vmu", i + 1, "_screen_size_mult");
      environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
      key[0] = '\0';
      snprintf(key, sizeof(key), "%s%u%s", CORE_OPTION_NAME "_vmu", i + 1, "_pixel_on_color");
      environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
      key[0] = '\0';
      snprintf(key, sizeof(key), "%s%u%s", CORE_OPTION_NAME "_vmu", i + 1, "_pixel_off_color");
      environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
      key[0] = '\0';
      snprintf(key, sizeof(key), "%s%u%s", CORE_OPTION_NAME "_vmu", i + 1, "_screen_opacity");
      environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
   }

   /* only show, if categories not supported */
   option_display.visible = !categoriesSupported;
   option_display.key = CORE_OPTION_NAME "_show_lightgun_settings";
   environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);

   /* Show/hide light gun options */
   option_display.visible = true;
   var.key = CORE_OPTION_NAME "_show_lightgun_settings";

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var)
       && var.value
       && !categoriesSupported)
      if (!strcmp(var.value, "disabled"))
         option_display.visible = false;

   for (i = 0; i < 4; i++)
   {
      option_display.key = key;

      key[0] = '\0';
      snprintf(key, sizeof(key), "%s%u%s", CORE_OPTION_NAME "_lightgun", i + 1, "_crosshair");
      environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &option_display);
   }
}

/* (the TA header pass check: core option reicast_ta_header_check) */
static bool ta_header_check;

static void update_variables(bool first_startup)
{
   struct retro_variable var;
   int i ;
   char key[256] ;
   unsigned previous_per_content_vmus;
   bool was_wide;
   int previous_renderer;

   var.key = CORE_OPTION_NAME "_per_content_vmus";
   previous_per_content_vmus = per_content_vmus;
   per_content_vmus = 0;

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp("VMU A1", var.value))
         per_content_vmus = 1;
      else if (!strcmp("All VMUs", var.value))
         per_content_vmus = 2;
   }

   if (!first_startup && per_content_vmus != previous_per_content_vmus
   		&& settings.System == DC_PLATFORM_DREAMCAST)
   {
	/* Recreate the VMUs so that the save location is taken into account. */
	/* Don't do this at startup because we don't know the system type yet */
	/* and the VMUs haven't been created anyway */
   	maple_ReconnectDevices();
   }

   var.key = CORE_OPTION_NAME "_vmu_sound";
   var.value = NULL;
   vmu_beep_enabled = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value
         && !strcmp("enabled", var.value);

   was_wide = settings.rend.WideScreen != 0;

   var.key = CORE_OPTION_NAME "_widescreen_hack";
   wide_settings(environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value
         && !strcmp(var.value, "enabled"));

   var.key = CORE_OPTION_NAME "_widescreen_cheats";
   {
      const bool cheats_before = settings.rend.WidescreenGameHacks;

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      {
         if (!strcmp(var.value, "enabled"))
            settings.rend.WidescreenGameHacks = true;
         else
            settings.rend.WidescreenGameHacks = false;
      }
      else
         settings.rend.WidescreenGameHacks = false;
      /* Changed while the game runs (the machine stands still here): the
       * game's cheat starts or stops being written, what it wrote is taken
       * out again, and the frontend is told the picture's new shape. */
      if (!first_startup && settings.rend.WidescreenGameHacks != cheats_before)
      {
         wide_by_cheat  = cheats_change();
         resize_pending = true;
      }
   }

   /* The frontend is told the rotation when the content starts, and the
    * option is read then. (It was only ever set: turned back off, the next
    * game was still turned on its side.) */
   if (first_startup)
   {
      var.key = CORE_OPTION_NAME "_screen_rotation";
      rotate_screen = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value
         && !strcmp("vertical", var.value);
   }
   if (rotate_screen)
	  wide_settings(false);

   if (!first_startup && (settings.rend.WideScreen != 0) != was_wide)
      resize_pending = true;

   var.key = CORE_OPTION_NAME "_internal_resolution";

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      /* "1x", "2x", "4x" or "8x": that many times the console's 640x480.
       * The option used to be a list of sizes, "2880x2160" and the like; a
       * frontend that hands one of those over gets the largest of the four
       * that is no larger than it. */
      char *end        = NULL;
      unsigned long by = strtoul(var.value, &end, 10);

      if (end != NULL && *end == 'x' && end[1] != '\0')
         by = strtoul(end + 1, NULL, 10) / 480;
      by = by >= 8 ? 8 : by >= 4 ? 4 : by >= 2 ? 2 : 1;
      if (first_startup)
      {
         internal_scale = (unsigned)by;
         screen_width   = 640 * by;
         screen_height  = 480 * by;
      }
      else if (by != internal_scale)
      {
         /* changed while the game runs: retro_run() tells the frontend and
          * the renderer, there and not here - this is also called from
          * where the frontend may not be told */
         internal_scale = (unsigned)by;
         resize_pending = true;
      }

      DEBUG_LOG(COMMON, "Got size: %u x %u.\n", screen_width, screen_height);
   }

   var.key = CORE_OPTION_NAME "_ssaa";
   {
      /* Samples a pixel: the renderer takes them up when it starts, or
       * changes size - a change while the game runs is one. 8 is meant for
       * the compute renderer, whose tiles keep their samples on the chip;
       * the raster renderers draw it too, at a cost that grows with the
       * Internal Resolution */
      int samples = 1;
      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
         samples = !strcmp(var.value, "8x") ? 8 : !strcmp(var.value, "4x") ? 4 : !strcmp(var.value, "2x") ? 2 : 1;
      if (!first_startup && samples != settings.rend.Ssaa)
         resize_pending = true;
      settings.rend.Ssaa = samples;
   }


   var.key = CORE_OPTION_NAME "_boot_to_bios";

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp(var.value, "enabled"))
         boot_to_bios = true;
      else if (!strcmp(var.value, "disabled"))
         boot_to_bios = false;
   }
   else
      boot_to_bios = false;

   var.key = CORE_OPTION_NAME "_gdrom_fast_loading";

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp(var.value, "enabled"))
         GDROM_TICK      = 512;
      else if (!strcmp(var.value, "disabled"))
         GDROM_TICK      = 1500000;
   }
   else
      GDROM_TICK      = 1500000;

   /* Rendering Method: the compute renderer is drawn by the Vulkan and
    * Direct3D 12 per-pixel renderers, which draw what it cannot; it is set
    * up when they are */
   {
      const bool compute_before = rend_compute_wanted;
      var.key = CORE_OPTION_NAME "_rendering_method";
      rend_compute_wanted = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value
            && !strcmp(var.value, "compute");
      if (!first_startup && compute_before != rend_compute_wanted)
         renderer_changed = true;
   }

   var.key = CORE_OPTION_NAME "_alpha_sorting";
   previous_renderer = settings.pvr.rend;

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      /* (Metal's is one renderer, which is set up again for it) */
      const bool per_pixel_before = rend_per_pixel_wanted;
      rend_per_pixel_wanted = !strcmp(var.value, "per-pixel (accurate)");
      if (!first_startup && per_pixel_before != rend_per_pixel_wanted && settings.pvr.rend == 12)
         renderer_changed = true;
      if (!strcmp(var.value, "per-strip (fast, least accurate)"))
      {
      	if (settings.pvr.rend == 5)
      		settings.pvr.rend = 4;
      	else if (settings.pvr.rend == 3)
      		settings.pvr.rend = 0;
      	else if (settings.pvr.rend == 7)
      		settings.pvr.rend = 6;
      	else if (settings.pvr.rend == 10)
      		settings.pvr.rend = 9;
         settings.pvr.Emulation.AlphaSortMode = 1;
      }
      else if (!strcmp(var.value, "per-triangle (normal)"))
      {
      	if (settings.pvr.rend == 5)
      		settings.pvr.rend = 4;
      	else if (settings.pvr.rend == 3)
      		settings.pvr.rend = 0;
      	else if (settings.pvr.rend == 7)
      		settings.pvr.rend = 6;
      	else if (settings.pvr.rend == 10)
      		settings.pvr.rend = 9;
         settings.pvr.Emulation.AlphaSortMode = 0;
      }
      else if (!strcmp(var.value, "per-pixel (accurate)"))
      {
      	if (settings.pvr.rend == 4)
      		settings.pvr.rend = 5;
      	else if (settings.pvr.rend == 0)
      		settings.pvr.rend = 3;
      	else if (settings.pvr.rend == 6)
      		settings.pvr.rend = 7;
      	else if (settings.pvr.rend == 9)
      		settings.pvr.rend = 10;
         settings.pvr.Emulation.AlphaSortMode = 0;	/* Not used */
      }
   }
   else
   {
   	if (settings.pvr.rend == 5)
   		settings.pvr.rend = 4;
   	else if (settings.pvr.rend == 3)
   		settings.pvr.rend = 0;
   	else if (settings.pvr.rend == 7)
   		settings.pvr.rend = 6;
   	else if (settings.pvr.rend == 10)
   		settings.pvr.rend = 9;
      settings.pvr.Emulation.AlphaSortMode = 0;
   }
   if (rend_compute_wanted && settings.pvr.rend == 4)
      settings.pvr.rend = 5;
   else if (rend_compute_wanted && settings.pvr.rend == 9)
      settings.pvr.rend = 10;
   if (!first_startup && previous_renderer != settings.pvr.rend)
	  renderer_changed = true;

   /* Mipmapping is what the console does and is not an option. This is the
    * way round it: every texture drawn with its largest level only. A
    * texture already made has its smaller levels with it, or has not, so a
    * change here has the textures made again. */
   {
      const bool force_lod0_before = settings.rend.ForceTextureLOD0;

      var.key = CORE_OPTION_NAME "_force_texture_lod0";
      settings.rend.ForceTextureLOD0 = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value
            && !strcmp(var.value, "enabled");
      if (!first_startup && settings.rend.ForceTextureLOD0 != force_lod0_before)
         KillTex = true;
   }

   if (first_startup)
   {
      /* Only when content starts: recompiled blocks have their cycles
       * built in, and everything timed is laid out for one or the other. */
      var.key = CORE_OPTION_NAME "_sh4_timing";
      var.value = NULL;
      settings.dynarec.AccurateTiming = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value
         && !strcmp("accurate", var.value);
      NOTICE_LOG(COMMON, "SH4 timing: %s\n", settings.dynarec.AccurateTiming ? "accurate" : "legacy");

      var.key = CORE_OPTION_NAME "_system";

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      {
         if (!strcmp(var.value, "auto"))
            settings.System = DC_PLATFORM_DREAMCAST;
         else if (!strcmp(var.value, "dreamcast"))
            settings.System = DC_PLATFORM_DREAMCAST;
         else if (!strcmp(var.value, "naomi"))
            settings.System = DC_PLATFORM_NAOMI;
         else if (!strcmp(var.value, "atomiswave"))
            settings.System = DC_PLATFORM_ATOMISWAVE;
      }
      else
         settings.System = DC_PLATFORM_DREAMCAST;

      /* "Use Real BIOS (If Available)". Off: the HLE BIOS even if the
       * real one is there. On: the real one, and the HLE BIOS if it is
       * not found - for the Dreamcast that is dc_init()'s doing, for a
       * NAOMI flat image naomi_cart's. */
      var.key = CORE_OPTION_NAME "_use_real_bios";
      var.value = NULL;
      settings.bios.UseRealBios = !(environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value
            && !strcmp(var.value, "disabled"));
      settings.bios.UseReios = !settings.bios.UseRealBios && !boot_to_bios;
      /* A program given as an ELF is started by the HLE BIOS, which is
       * what loads it; the real one would only see an empty drive. */
      if (settings.reios.ElfFile[0] != 0)
      	settings.bios.UseReios = true;

   }

   var.key = CORE_OPTION_NAME "_cable_type";

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp("VGA (RGB)", var.value))
         settings.dreamcast.cable = 0;
      else if (!strcmp("TV (RGB)", var.value))
         settings.dreamcast.cable = 2;
      else if (!strcmp("TV (Composite)", var.value))
         settings.dreamcast.cable = 3;
   }

   var.key = CORE_OPTION_NAME "_broadcast";

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp("NTSC", var.value))
         settings.dreamcast.broadcast = 0;
      else if (!strcmp("PAL", var.value))
         settings.dreamcast.broadcast = 1;
      else if (!strcmp("PAL_M", var.value))
         settings.dreamcast.broadcast = 2;
      else if (!strcmp("PAL_N", var.value))
         settings.dreamcast.broadcast = 3;
      else if (!strcmp("Default", var.value))
         settings.dreamcast.broadcast = 4;
   }
   else
         settings.dreamcast.broadcast = 4;

   /* The device in the expansion port: taken when the game starts and at a
    * restart (net_device_reset()), DCNet when the game next goes online */
   var.key = CORE_OPTION_NAME "_network_device";
   net_device_option = NET_DEVICE_MODEM;
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp("bba", var.value))
         net_device_option = NET_DEVICE_BBA;
      else if (!strcmp("none", var.value))
         net_device_option = NET_DEVICE_NONE;
   }

   var.key = CORE_OPTION_NAME "_dcnet";
   net_dcnet_option = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value
         && !strcmp("enabled", var.value);

   var.key = CORE_OPTION_NAME "_region";

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp("Japan", var.value))
         settings.dreamcast.region = 0;
      else if (!strcmp("USA", var.value))
         settings.dreamcast.region = 1;
      else if (!strcmp("Europe", var.value))
         settings.dreamcast.region = 2;
      else if (!strcmp("Default", var.value))
         settings.dreamcast.region = 3;
   }
   else
         settings.dreamcast.region = 3;

   var.key = CORE_OPTION_NAME "_language";

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp("Japanese", var.value))
         settings.dreamcast.language = 0;
      else if (!strcmp("English", var.value))
         settings.dreamcast.language = 1;
      else if (!strcmp("German", var.value))
         settings.dreamcast.language = 2;
      else if (!strcmp("French", var.value))
         settings.dreamcast.language = 3;
      else if (!strcmp("Spanish", var.value))
         settings.dreamcast.language = 4;
      else if (!strcmp("Italian", var.value))
         settings.dreamcast.language = 5;
      else if (!strcmp("Default", var.value))
         settings.dreamcast.language = 6;
   }
   else
         settings.dreamcast.language = 6;

   var.key = CORE_OPTION_NAME "_div_matching";

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp("auto", var.value) && !settings.dynarec.ForceDisableDivMatching)
         settings.dynarec.DisableDivMatching = 0;
      else
         settings.dynarec.DisableDivMatching = 1;
   }

   /* HLE Emulation (hle/hle.h): from what is compiled next; a change
    * while a game runs has what was compiled made again */
   var.key = CORE_OPTION_NAME "_hle_emulation";
   {
      const int hle = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value
         && !strcmp(var.value, "enabled");

      if (first_startup)
         pdc_hle_set(hle);
      else if (hle != pdc_hle_on())
      {
#if !defined(TARGET_NO_THREADS)
         emu_hold();
#endif
         pdc_hle_set(hle);
         sh4_cpu.ResetCache();
#if !defined(TARGET_NO_THREADS)
         emu_release();
#endif
      }
   }

   var.key = CORE_OPTION_NAME "_force_wince";

   settings.dreamcast.ForceWinCE = false;
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
   	settings.dreamcast.ForceWinCE = !strcmp("enabled", var.value);
   }

   var.key = CORE_OPTION_NAME "_anisotropic_filtering";

   settings.rend.AnisotropicFiltering = 4;
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp("off", var.value))
      	settings.rend.AnisotropicFiltering = 1;
      else
         settings.rend.AnisotropicFiltering = MAX(1, MIN(16, atoi(var.value)));
   }

   /* The compute renderer's next frame takes it: a frame word (no kernel
    * made, nothing allocated). The raster renderers' pictures are made
    * for the write-out pass to write (or not) when they start or change
    * size, so a change while the game runs is one */
   var.key = CORE_OPTION_NAME "_pvr2_scaler";
   {
      const bool off = !(environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value
            && !strcmp("enabled", var.value));
      if (!first_startup && off != compute_frame_scalers_off)
         resize_pending = true;
      compute_frame_scalers_off = off;
   }

   /* Takes effect with the next texture made: one made either way is the
    * same texture, so nothing has to be made again. */
   var.key = CORE_OPTION_NAME "_gpu_texture_decode";
   {
      const bool got = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value;
      const bool was = settings.rend.GpuTextureDecode;
      settings.rend.GpuTextureDecode = !(got && !strcmp("disabled", var.value));
      /* (turned off: the textures converted on the CPU from the next on,
       * their memory made now) */
      if (was && !settings.rend.GpuTextureDecode)
         texcache_scratch_largest();
      /* (Direct3D 9's pixel shaders: not by default, until they are found
       * faster there than the CPU) */
      settings.rend.GpuTextureDecodeD3D9 = got && !strcmp("enabled_d3d9", var.value);
   }

   /* GPU-side TA processing: taken up by a renderer that has it at its
    * next frame */
   var.key = CORE_OPTION_NAME "_ta_processing";
   ta_set_gpu_wanted(environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value
         && !strcmp("gpu", var.value));

#ifdef HAVE_TEXUPSCALE
   var.key = CORE_OPTION_NAME "_texupscale";

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      /* Off is 1, and has to be said: the option's off is "disabled", this
       * looked for "off", and the setting stayed at the 0 it starts as -
       * which is not more than 1, so nothing was upscaled, and not 1
       * either, which is what everything that asks "is upscaling off?"
       * asks. Palettes were never left to the GPU because of it. */
      if (!strcmp("2x", var.value))
         settings.rend.TextureUpscale = 2;
      else if (!strcmp("4x", var.value))
         settings.rend.TextureUpscale = 4;
      else if (!strcmp("6x", var.value))
         settings.rend.TextureUpscale = 6;
      else
         settings.rend.TextureUpscale = 1;
   }
   else
      settings.rend.TextureUpscale = 1;

   var.key = CORE_OPTION_NAME "_texupscale_max_filtered_texture_size";

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp("256", var.value))
         settings.rend.MaxFilteredTextureSize = 256;
      else if (!strcmp("512", var.value))
         settings.rend.MaxFilteredTextureSize = 512;
      else if (!strcmp("1024", var.value))
         settings.rend.MaxFilteredTextureSize = 1024;
   }
   else
      settings.rend.MaxFilteredTextureSize = 256;
#endif

   var.key = CORE_OPTION_NAME "_render_to_texture_upscaling";

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      /* "1x" to "8x": what the option offers, and no more is taken from
       * elsewhere (a render to a texture is that many times larger) */
      unsigned long by = strtoul(var.value, NULL, 10);

      settings.rend.RenderToTextureUpscale = by < 1 ? 1 : by > 8 ? 8 : (int)by;
   }
   else if (first_startup)
      settings.rend.RenderToTextureUpscale = 1;

#if !defined(TARGET_NO_THREADS)
   {
      bool threaded = false;

      var.key = CORE_OPTION_NAME "_threaded_rendering";

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
         threaded = !strcmp("enabled", var.value);
      /* Changed while the game runs: the emulation thread is started or
       * stopped between two frames, from retro_run() (apply_threading()) -
       * this is also called from where it cannot be. */
      if (!first_startup)
         threading_pending = threaded == settings.rend.ThreadedRendering ? 0 : threaded ? 1 : -1;
   }
   if (first_startup)
   {
	   var.key = CORE_OPTION_NAME "_threaded_rendering";

	   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
	   {
		   if (!strcmp("enabled", var.value))
			   settings.rend.ThreadedRendering = true;
		   else
			   settings.rend.ThreadedRendering = false;
	   }
	   else
		   settings.rend.ThreadedRendering = false;

	   if ( settings.rend.ThreadedRendering  )
      {
         bool save_state_in_background = true ;
         unsigned poll_type_early      = 1; /* POLL_TYPE_EARLY */
		   environ_cb(RETRO_ENVIRONMENT_SET_SAVE_STATE_IN_BACKGROUND, &save_state_in_background);
         environ_cb(RETRO_ENVIRONMENT_POLL_TYPE_OVERRIDE, &poll_type_early);
      }
   }
#endif

   var.key = CORE_OPTION_NAME "_frame_skipping";
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
	   if (!strcmp("disabled", var.value))
		   settings.pvr.ta_skip = 0;
	   else {
		   settings.pvr.ta_skip = MAX(0, MIN(6, var.value[0] - '0'));
	   }
   }
   else
	   settings.pvr.ta_skip = 0;

   var.key = CORE_OPTION_NAME "_ta_header_check";
   ta_header_check = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value
         && !strcmp("enabled", var.value);
   ta_set_walk_check(ta_header_check);

   var.key = CORE_OPTION_NAME "_enable_purupuru";
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (enable_purupuru != (strcmp("enabled", var.value) == 0) && settings.System == DC_PLATFORM_DREAMCAST)
      {
      	enable_purupuru = (strcmp("enabled", var.value) == 0);
      	if (!first_startup)
      		maple_ReconnectDevices();
      }
   }

   var.key = CORE_OPTION_NAME "_analog_stick_deadzone";
   var.value = NULL;

   if ( environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value )
      input_set_deadzone_stick( atoi( var.value ) );

   var.key = CORE_OPTION_NAME "_trigger_deadzone";
   var.value = NULL;

   if ( environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value )
      input_set_deadzone_trigger( atoi( var.value ) );

#ifdef FEAT_AREC_SELECTABLE
   var.key = CORE_OPTION_NAME "_arm7_recompiler";
   var.value = NULL;
   settings.dynarec.Arm7Interpreter = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value
      && !strcmp("disabled", var.value);
#endif

   var.key = CORE_OPTION_NAME "_precompile_fpcb";
   var.value = NULL;
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      settings.dynarec.PrecompileFpcb = !strcmp("enabled", var.value);
   else
      settings.dynarec.PrecompileFpcb = false;

   var.key = CORE_OPTION_NAME "_digital_triggers";

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp("enabled", var.value))
         digital_triggers = true;
      else
         digital_triggers = false;
   }
   else
      digital_triggers = false;

   var.key = CORE_OPTION_NAME "_allow_service_buttons";

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp("enabled", var.value))
         allow_service_buttons = true;
      else
         allow_service_buttons = false;
   }
   else
      allow_service_buttons = false;

   var.key = CORE_OPTION_NAME "_enable_naomi_15khz_dipswitch";

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp("enabled", var.value))
         enable_naomi_15khz_dipswitch = true;
      else
         enable_naomi_15khz_dipswitch = false;
   }
   else
      enable_naomi_15khz_dipswitch = false;

   var.key = CORE_OPTION_NAME "_naomi_wheel_ffb";

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      naomi_ffb_enabled = !strcmp("enabled", var.value);
   else
      naomi_ffb_enabled = false;

   var.key = CORE_OPTION_NAME "_naomi_card_readers";

   /* (the readers are plugged in when the game starts: a change is for the
    * next one, or the next hard reset) */
   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      naomi_card_readers_enabled = !strcmp("enabled", var.value);
   else
      naomi_card_readers_enabled = false;

   var.key = CORE_OPTION_NAME "_custom_textures";

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp("enabled", var.value))
         settings.rend.CustomTextures = true;
      else
    	 settings.rend.CustomTextures = false;
   }
   else
	  settings.rend.CustomTextures = false;

   var.key = CORE_OPTION_NAME "_dump_textures";

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
   {
      if (!strcmp("enabled", var.value))
         settings.rend.DumpTextures = true;
      else
    	 settings.rend.DumpTextures = false;
   }
   else
	  settings.rend.DumpTextures = false;

   var.key = CORE_OPTION_NAME "_texture_debug";
   settings.rend.TextureDebug = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value
         && !strcmp(var.value, "enabled");

   key[0] = '\0' ;

   var.key = key ;
   for ( i = 0 ; i < 4 ; i++)
   {
      lightgun_params[i].offscreen = true;	   
      lightgun_params[i].x = 0;	   
      lightgun_params[i].y = 0;	   
      lightgun_params[i].dirty = true;	   
      lightgun_params[i].colour = LIGHTGUN_COLOR_OFF;

      snprintf(key, sizeof(key), CORE_OPTION_NAME "_lightgun%d_crosshair", i+1) ;

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value  )
      {
         if (!strcmp("disabled", var.value))
        	 lightgun_params[i].colour = LIGHTGUN_COLOR_OFF;
         else if (!strcmp("White", var.value))
        	 lightgun_params[i].colour = LIGHTGUN_COLOR_WHITE;
         else if (!strcmp("Red", var.value))
        	 lightgun_params[i].colour = LIGHTGUN_COLOR_RED;
         else if (!strcmp("Green", var.value))
        	 lightgun_params[i].colour = LIGHTGUN_COLOR_GREEN;
         else if (!strcmp("Blue", var.value))
        	 lightgun_params[i].colour = LIGHTGUN_COLOR_BLUE;
      }
	   
      vmu_screen_params[i].vmu_screen_display = false ;
      vmu_screen_params[i].vmu_screen_position = UPPER_LEFT ;
      vmu_screen_params[i].vmu_screen_size_mult = 1 ;
      vmu_screen_params[i].vmu_pixel_on_R = VMU_SCREEN_COLOR_MAP[VMU_DEFAULT_ON].r ;
      vmu_screen_params[i].vmu_pixel_on_G = VMU_SCREEN_COLOR_MAP[VMU_DEFAULT_ON].g ;
      vmu_screen_params[i].vmu_pixel_on_B = VMU_SCREEN_COLOR_MAP[VMU_DEFAULT_ON].b ;
      vmu_screen_params[i].vmu_pixel_off_R = VMU_SCREEN_COLOR_MAP[VMU_DEFAULT_OFF].r ;
      vmu_screen_params[i].vmu_pixel_off_G = VMU_SCREEN_COLOR_MAP[VMU_DEFAULT_OFF].g ;
      vmu_screen_params[i].vmu_pixel_off_B = VMU_SCREEN_COLOR_MAP[VMU_DEFAULT_OFF].b ;
      vmu_screen_params[i].vmu_screen_opacity = 0xFF ;
      vmu_screen_params[i].vmu_screen_needs_update = true ;

      snprintf(key, sizeof(key), CORE_OPTION_NAME "_vmu%d_screen_display", i+1) ;

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value && !strcmp("enabled", var.value) )
       	 vmu_screen_params[i].vmu_screen_display = true ;


      snprintf(key, sizeof(key), CORE_OPTION_NAME "_vmu%d_screen_position", i+1) ;

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value  )
      {
         if (!strcmp("Upper Left", var.value))
        	 vmu_screen_params[i].vmu_screen_position = UPPER_LEFT;
         else if (!strcmp("Upper Right", var.value))
        	 vmu_screen_params[i].vmu_screen_position = UPPER_RIGHT;
         else if (!strcmp("Lower Left", var.value))
        	 vmu_screen_params[i].vmu_screen_position = LOWER_LEFT;
         else if (!strcmp("Lower Right", var.value))
        	 vmu_screen_params[i].vmu_screen_position = LOWER_RIGHT;
      }

      snprintf(key, sizeof(key), CORE_OPTION_NAME "_vmu%d_screen_size_mult", i+1) ;

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value  )
      {
         if (!strcmp("1x", var.value))
        	 vmu_screen_params[i].vmu_screen_size_mult = 1;
         else if (!strcmp("2x", var.value))
        	 vmu_screen_params[i].vmu_screen_size_mult = 2;
         else if (!strcmp("3x", var.value))
        	 vmu_screen_params[i].vmu_screen_size_mult = 3;
         else if (!strcmp("4x", var.value))
        	 vmu_screen_params[i].vmu_screen_size_mult = 4;
         else if (!strcmp("5x", var.value))
        	 vmu_screen_params[i].vmu_screen_size_mult = 5;
      }

      snprintf(key, sizeof(key), CORE_OPTION_NAME "_vmu%d_screen_opacity", i+1) ;

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value  )
      {
         if (!strcmp("100%", var.value))
        	 vmu_screen_params[i].vmu_screen_opacity = 255;
         else if (!strcmp("90%", var.value))
        	 vmu_screen_params[i].vmu_screen_opacity = 9*25.5;
         else if (!strcmp("80%", var.value))
        	 vmu_screen_params[i].vmu_screen_opacity = 8*25.5;
         else if (!strcmp("70%", var.value))
        	 vmu_screen_params[i].vmu_screen_opacity = 7*25.5;
         else if (!strcmp("60%", var.value))
        	 vmu_screen_params[i].vmu_screen_opacity = 6*25.5;
         else if (!strcmp("50%", var.value))
        	 vmu_screen_params[i].vmu_screen_opacity = 5*25.5;
         else if (!strcmp("40%", var.value))
        	 vmu_screen_params[i].vmu_screen_opacity = 4*25.5;
         else if (!strcmp("30%", var.value))
        	 vmu_screen_params[i].vmu_screen_opacity = 3*25.5;
         else if (!strcmp("20%", var.value))
        	 vmu_screen_params[i].vmu_screen_opacity = 2*25.5;
         else if (!strcmp("10%", var.value))
        	 vmu_screen_params[i].vmu_screen_opacity = 1*25.5;
      }

      snprintf(key, sizeof(key), CORE_OPTION_NAME "_vmu%d_pixel_on_color", i+1) ;

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value && strlen(var.value)>1 )
      {
    	  int color_idx = atoi(var.value+(strlen(var.value)-2)) ;
	  /* (a value from elsewhere than the list may name no colour) */
	  if (color_idx < 0 || color_idx >= VMU_NUM_COLORS)
	     color_idx = VMU_DEFAULT_ON;
    	  vmu_screen_params[i].vmu_pixel_on_R = VMU_SCREEN_COLOR_MAP[color_idx].r ;
    	  vmu_screen_params[i].vmu_pixel_on_G = VMU_SCREEN_COLOR_MAP[color_idx].g ;
    	  vmu_screen_params[i].vmu_pixel_on_B = VMU_SCREEN_COLOR_MAP[color_idx].b ;
      }

      snprintf(key, sizeof(key), CORE_OPTION_NAME "_vmu%d_pixel_off_color", i+1) ;

      if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value && strlen(var.value)>1 )
      {
    	  int color_idx = atoi(var.value+(strlen(var.value)-2)) ;
	  if (color_idx < 0 || color_idx >= VMU_NUM_COLORS)
	     color_idx = VMU_DEFAULT_OFF;
    	  vmu_screen_params[i].vmu_pixel_off_R = VMU_SCREEN_COLOR_MAP[color_idx].r ;
    	  vmu_screen_params[i].vmu_pixel_off_G = VMU_SCREEN_COLOR_MAP[color_idx].g ;
    	  vmu_screen_params[i].vmu_pixel_off_B = VMU_SCREEN_COLOR_MAP[color_idx].b ;
      }
   }

   /* The game's own cable and sorting stay what they were made for it when
    * it was loaded: a reset reads the options again, and so does a change
    * of any one of them. */
   if (!first_startup)
      dc_apply_game_settings();

#ifdef HAVE_HDR_OUTPUT
   /* the Display Transform from the next frame; Color Format at the next load */
   hdr_libretro_options(environ_cb);
#endif
   set_variable_visibility();
}

/* If the game reprograms the video timing to a different refresh rate, re-report
 * it so the frontend's frame pacing and audio-buffer sizing track the core.
 * av_info is otherwise sent only once at load -- before the game sets its real
 * mode, while the SPG is at its ~59.8Hz reset default -- so a 50Hz PAL title
 * would be paced ~16% fast for the whole session, accumulating as frame-time
 * drift and forcing the frontend into heavy dynamic-rate-control (heard as
 * audio latency/warble). Debounced: the new rate must hold for a few frames
 * before we trigger a frontend reinit, so the brief transient while SPG
 * registers are being written doesn't spam reinits. */
static void update_av_info_if_changed(void)
{
   double fps = spg_get_refresh_rate();

   if (last_av_fps <= 0.0 || fps <= 0.0)
      return;

   if (fabs(fps - last_av_fps) <= 0.05)
   {
      pending_av_fps_count = 0;   /* still at the reported rate */
      return;
   }

   if (fabs(fps - pending_av_fps) > 0.05)
   {
      /* a newly-seen rate: start counting how long it holds */
      pending_av_fps       = fps;
      pending_av_fps_count = 1;
      return;
   }

   if (++pending_av_fps_count < 4)
      return;

   g_av_info.timing.fps = fps;
   environ_cb(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &g_av_info);
   last_av_fps          = fps;
   pending_av_fps_count = 0;
}

#if defined(HAVE_VULKAN) || defined(HAVE_D3D12)
/* A renderer made in a frame, its pipelines still being made on its
 * worker (Renderer::Ready()): until they are, a run shows the picture kept
 * from the one before it (none kept: the frontend's last) and does not run
 * the machine */
static bool rend_warming = false;
/* (how many runs it took: said when the game is unloaded) */
static unsigned rend_warming_runs = 0;
/* Whether the machine has run since the context was made: before it has,
 * a renderer made again (the size the frontend's upscaler asks for) is
 * still the start's, and the start waits for its pipelines (on the
 * worker: VkPsoWorker::WaitBatch(), DX12Pipelines::WaitMade()) */
static bool ran_since_context = false;

static void rend_made_again(void)
{
   if (renderer_ready())
      return;
   if (ran_since_context)
      rend_warming = true;
   else
   {
#ifdef HAVE_VULKAN
      lr_vk_wait_pipelines();
#endif
#ifdef HAVE_D3D12
      lr_dx12_wait_pipelines();
#endif
   }
}
#endif

/* the size of the picture handed over this frame, as video_cb is told it */
static void frame_size(unsigned *w, unsigned *h);

void retro_run (void)
{
   bool updated     = false;
#ifdef HAVE_VULKAN
   /* The frontend's frame: what the renderer has for its index is touched
    * once the frontend has said it is done with it (vkc_frame_begin()).
    * With another count of indices than the renderer was set up for, it is
    * set up again before the frame, as for a new size. */
   const bool vk_frame = (settings.pvr.rend == 4 || settings.pvr.rend == 5) && renderer_exists();
   const bool vk_indices_changed = vk_frame && lr_vk_frame_new();
#endif

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &updated) && updated)
   {
      const bool was_changed = renderer_changed;

      update_variables(false);
#if defined(HAVE_VULKAN) || defined(HAVE_D3D11) || defined(HAVE_D3D9) || defined(HAVE_D3D12) || defined(HAVE_DEKO3D) || defined(HAVE_METAL)
      /* An option that has the renderer set up again - another renderer,
       * another size of buffer. The Vulkan renderers' pictures are their
       * own and go with them: the one on the screen is kept for the new
       * renderer, as it is across a new context, and a game that draws
       * part of the screen has the rest from it. (With OpenGL the picture
       * is in the frontend's buffer, which stays.) So are the Direct3D
       * renderers', deko3d's and Metal's. */
      if (renderer_changed && !was_changed && (settings.pvr.rend == 4 || settings.pvr.rend == 5
            || settings.pvr.rend == 6 || settings.pvr.rend == 7 || settings.pvr.rend == 8 || settings.pvr.rend == 9
            || settings.pvr.rend == 10 || settings.pvr.rend == 11 || settings.pvr.rend == 12))
         rend_keep_picture();
#endif
#ifdef HAVE_VULKAN
      /* With Vulkan, what the options ask for is set up here, between
       * frames, while the machine is not running - the renderer made
       * again, GPU-side TA processing made or taken down - and not in the
       * frame drawn next. (Not without a renderer: then there is no
       * context either, and the next one sets it up.) */
      if (renderer_exists() && (settings.pvr.rend == 4 || settings.pvr.rend == 5))
      {
         rend_prepare_renderer();
         renderer_options_changed();
      }
#endif
#if defined(HAVE_D3D11) || defined(HAVE_D3D12)
      /* ...and so with Direct3D 12 and 11 */
      if (renderer_exists() && (settings.pvr.rend == 9 || settings.pvr.rend == 10 || settings.pvr.rend == 6 || settings.pvr.rend == 7))
      {
         rend_prepare_renderer();
         renderer_options_changed();
      }
#endif
#ifdef HAVE_DEKO3D
      /* ...and so with deko3d */
      if (renderer_exists() && settings.pvr.rend == 11)
         rend_prepare_renderer();
#endif
#ifdef HAVE_METAL
      /* ...and so with Metal */
      if (renderer_exists() && settings.pvr.rend == 12)
      {
         rend_prepare_renderer();
         renderer_options_changed();
      }
#endif
#ifdef HAVE_GL4
      /* ...and so with OpenGL, its state bound for it */
      if (renderer_exists() && (settings.pvr.rend == 0 || settings.pvr.rend == 3))
      {
         glsm_ctl(GLSM_CTL_STATE_BIND, NULL);
         rend_prepare_renderer();
         renderer_options_changed();
         glsm_ctl(GLSM_CTL_STATE_UNBIND, NULL);
      }
#endif
#if defined(HAVE_VULKAN) || defined(HAVE_D3D12)
      rend_made_again();
#endif
   }
   /* the upscaler's render size, when it changes (rend/upscaler.h); the
    * Vulkan and Direct3D 12 per-triangle and per-pixel renderers draw for it */
   if (upscaler_poll(settings.pvr.rend == 4 || settings.pvr.rend == 5 || settings.pvr.rend == 9 || settings.pvr.rend == 10))
   {
      resize_pending = true;
      set_variable_visibility();
   }
   if (resize_pending)
   {
      apply_new_size();
#if defined(HAVE_VULKAN) || defined(HAVE_D3D12)
      /* (SSAA taken up or let go, another size: the renderer made again) */
      rend_made_again();
#endif
   }
#ifdef HAVE_VULKAN
   else if (vk_indices_changed && renderer_exists())
   {
      rend_resize(screen_width, screen_height);
      rend_made_again();
   }
#endif
   if (threading_pending)
      apply_threading();

   if (devices_need_refresh)
      refresh_devices(false);
#if defined(HAVE_VULKAN) || defined(HAVE_D3D12)
   if (rend_warming && renderer_exists() && !renderer_ready())
   {
      /* the kept picture handed over once, then repeated (none: the
       * frontend's last frame) */
      const bool shown = rend_present_kept_picture();
#ifdef HAVE_VULKAN
      if (vk_frame)
         lr_vk_frame_end();
#endif
      {
         unsigned fw, fh;
         frame_size(&fw, &fh);
         video_cb(shown ? RETRO_HW_FRAME_BUFFER_VALID : 0, fw, fh, 0);
      }
      rend_warming_runs++;
      return;
   }
   rend_warming = false;
   ran_since_context = true;
#endif
#ifdef HAVE_HDR_OUTPUT
   /* the frontend's paper white, peak and panel, for this frame's encode
    * (on this thread, which renders, threaded rendering or not) */
   hdr_libretro_refresh(environ_cb);
#endif

   {
      /* A frame the frontend will not show - one fast-forward's frameskip
       * drops, a run-ahead frame - is not rendered. Asked before the
       * emulation thread runs: it is what starts the renders. */
      int av = RETRO_AV_ENABLE_VIDEO;
      if (!environ_cb(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE, &av))
         av = RETRO_AV_ENABLE_VIDEO;
      rend_skip_screen(!(av & RETRO_AV_ENABLE_VIDEO));
   }

#if !defined(TARGET_NO_THREADS)
   if (settings.rend.ThreadedRendering)
   {
      /* One frame, the one non-threaded rendering would make: the machine
       * runs on the emulation thread up to vblank while this thread draws
       * the renders it starts on the way. */
      input_polled = false;
      input_poll_once();

      /* Latch input on this (the libretro) thread, once per frame, so the emu
       * thread never calls input_cb itself. Keeps input sampling deterministic
       * and on the thread libretro requires. */
      CaptureInput();

      emu_hold();
      rtt_watch_frame();
      /* On the first call, we start the emulator thread */
      if (first_run)
      {
         emu_thread = sthread_create(emu_thread_entry, NULL);
         emu_thread_started = true;
         first_run = false;
      }

#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
      if (settings.pvr.rend == 0 || settings.pvr.rend == 3)
         glsm_ctl(GLSM_CTL_STATE_BIND, NULL);
#endif

      emu_baton_start_frame(&emu_baton);
      for (;;)
      {
         void *work = emu_baton_wait_work(&emu_baton);
         if (work == NULL)
            break;
         if (work == (void *)&rtt_watch_request)
         {
            /* the game touched video memory that a render to a texture has
             * not reached yet: it sleeps until this has put it there */
            rtt_watch_serve();
            emu_baton_ack_work(&emu_baton);
         }
         else
            rend_single_frame();
         emu_baton_work_done(&emu_baton);
      }
      /* The frame is made and the emulation thread is asleep again; is_dupe
       * was set at vblank (os_DoEvents). */

#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
      if (settings.pvr.rend == 0 || settings.pvr.rend == 3)
         glsm_ctl(GLSM_CTL_STATE_UNBIND, NULL);
#endif

      /* This frame's audio, sent from this thread like its video. */
      FlushAudioFrame();
      /* The machine is asleep: what it saved this frame goes to disk now */
      maple_FlushSaves();
      emu_release();
   }
   else
#endif
   {
	   rtt_watch_frame();
	   input_polled = false;
	   /* A reset the machine asked for itself (dc_request_reset(): a game
	    * writing the reset register, the test switch of a NAOMI without a
	    * BIOS) stops the processor and is made at the next frame - here,
	    * where one thread does everything, as the emulation thread makes it
	    * where there are two. It used to be made only there: with threaded
	    * rendering off the machine was stopped and went on unreset. */
	   if (retro_atomic_load_acquire_int(&reset_requested))
	   {
		   dc_reset(false);
		   retro_atomic_store_release_int(&reset_requested, 0);
	   }
	   dc_run();
	   /* (a frame in which the game read no input polls all the same) */
	   input_poll_once();

	   /* Emit exactly this frame's audio as one consecutive batch, so the
	    * frame's video and audio are delivered together per retro_run. */
	   FlushAudioFrame();
	   maple_FlushSaves();
   }
#ifdef HAVE_D3D11
   /* the frame is handed to the frontend as the Direct3D interface has it */
   if (!is_dupe && (settings.pvr.rend == 6 || settings.pvr.rend == 7))
      lr_dx11_present();
#endif
#ifdef HAVE_D3D9
   /* the frame handed over to the frontend, as the Direct3D 9 interface
    * has it; with none (no render to the screen) the last one is shown */
   if (!is_dupe && settings.pvr.rend == 8 && !lr_dx9_present())
      is_dupe = true;
#endif
#ifdef HAVE_D3D12
   /* the frame is handed to the frontend as the Direct3D 12 interface has it */
   if (!is_dupe && (settings.pvr.rend == 9 || settings.pvr.rend == 10))
      lr_dx12_present();
#endif
#ifdef HAVE_DEKO3D
   /* the frame handed over to the frontend, with its fence; with none (no
    * render to the screen) the last one is shown */
   if (!is_dupe && settings.pvr.rend == 11 && !lr_dk_present())
      is_dupe = true;
#endif
#ifdef HAVE_METAL
   /* the frame handed over to the frontend, its commands on the queue; with
    * none (no render to the screen, or one the GPU had no room for) the last
    * one is shown */
   if (!is_dupe && settings.pvr.rend == 12 && !lr_mtl_present())
      is_dupe = true;
#endif
#ifdef HAVE_VULKAN
   /* (a run just after a change of renderer that drew nothing new) */
   if (is_dupe && rend_present_kept_picture())
      is_dupe = false;
   /* (the frame's work submitted before the frontend's: its wait for the
    * index covers it) */
   if (vk_frame && renderer_exists())
      lr_vk_frame_end();
#endif
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES) || defined(HAVE_VULKAN) || defined(HAVE_D3D11) || defined(HAVE_D3D9) || defined(HAVE_D3D12) || defined(HAVE_DEKO3D) || defined(HAVE_METAL)
   {
      unsigned fw, fh;
      frame_size(&fw, &fh);
      video_cb(is_dupe ? 0 : RETRO_HW_FRAME_BUFFER_VALID, fw, fh, 0);
   }
#endif
   is_dupe = true;

   /* the upscaler's frame time: this frame's, at the rate shown */
   upscaler_frame_shown(spg_get_refresh_rate());

   /* Keep timing.fps in step with the actual emulated refresh rate. */
   update_av_info_if_changed();
}

void retro_reset (void)
{
#if !defined(TARGET_NO_THREADS)
   emu_hold();
#endif

   settings.dreamcast.cable = 3;
   update_variables(false);
   dc_reset(true);
   ResetAudioBuffer();
   vmu_beep_reset();
   rumble_stop();

#if !defined(TARGET_NO_THREADS)
   emu_release();
#endif
}

#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
static void context_reset(void)
{
   context_resets++;
   take_pending_size();
   gl_ctx_resetting = false;
   glsm_ctl(GLSM_CTL_STATE_CONTEXT_RESET, NULL);
   glsm_ctl(GLSM_CTL_STATE_SETUP, NULL);
#ifdef HAVE_GL4
   /* The renderer is set up now, with the context, and not in the first
    * frame after it: GPU-side TA processing's kernels and buffers are
    * made with it, when that is on. The machine is not running here. */
   glsm_ctl(GLSM_CTL_STATE_BIND, NULL);
   rend_prepare_renderer();
   gl_ta_possible = gltad_context_can_do() ? 1 : 0;
   glsm_ctl(GLSM_CTL_STATE_UNBIND, NULL);
   set_variable_visibility();
#endif
}

static void context_destroy(void)
{
   /* The context is still there, and with it what the game rendered to
    * textures and video memory has not got yet: it gets it now. */
   rtt_watch_flush();
   /* ...and the screen's last picture is kept for the context that comes after */
   rend_keep_picture();
   /* ...and the programs made since the file was last written are kept in
    * it (rend/gles/glprogram_cache.h): they go with the context */
   glprog_save(true);
#ifdef HAVE_GL4
   /* The renderer goes with its context, while it is there: what it made
    * is the context's (GPU-side TA processing's contexts' data is in a
    * buffer of it, and is copied out first). */
   glsm_ctl(GLSM_CTL_STATE_BIND, NULL);
   rend_term_renderer();
   glsm_ctl(GLSM_CTL_STATE_UNBIND, NULL);
#endif
   gl_ctx_resetting = true;
   renderer_changed = true;
   glsm_ctl(GLSM_CTL_STATE_CONTEXT_DESTROY, NULL);
}
#endif

static void extract_directory(char *buf, const char *path, size_t size)
{
   char *base;

   strncpy(buf, path, size - 1);
   buf[size - 1] = '\0';

   /* The last separator of either kind, where there are two kinds: a path
    * that has both ("C:\roms/naomi\game.zip") was cut at its last "/". */
   base = find_last_slash(buf);

   if (base)
      *base = '\0';
   else
      strncpy(buf, ".", size - 1);
}



static const char *get_button_name(unsigned device, unsigned id, const char *default_name)
{
   uint32_t mask;
   int i;
   if (naomi_game_inputs == NULL)
	  return default_name;
   mask = map_gamepad_button(device, id);
   if (mask == 0)
	  return NULL;
   for (i = 0; naomi_game_inputs->buttons[i].mask != 0; i++)
	  if (naomi_game_inputs->buttons[i].mask == mask)
		 return naomi_game_inputs->buttons[i].name;
   return NULL;
}

static const char *get_axis_name(unsigned index, const char *default_name)
{
   int i;
   if (naomi_game_inputs == NULL)
	  return default_name;
   for (i = 0; naomi_game_inputs->axes[i].name != NULL; i++)
	  if (naomi_game_inputs->axes[i].axis == index)
		 return naomi_game_inputs->axes[i].name;
   return NULL;
}

/* A port's button, stick or trigger named for the frontend */
static void set_desc(struct retro_input_descriptor *d, unsigned port, unsigned device,
      unsigned index, unsigned id, const char *description)
{
   d->port        = port;
   d->device      = device;
   d->index       = index;
   d->id          = id;
   d->description = description;
}

static void set_input_descriptors(void)
{
   struct retro_input_descriptor desc[22 * 4 + 1];
   int descriptor_index = 0;
   unsigned i;
   if (SYSTEM_IS_NAOMI() || settings.System == DC_PLATFORM_ATOMISWAVE)
   {
	  const char *name;

      for (i = 0; i < MAPLE_PORTS; i++)
      {
    	 switch (maple_devices[i])
    	 {
    	 case MDT_LightGun:
    		name = get_button_name(RETRO_DEVICE_LIGHTGUN, RETRO_DEVICE_ID_LIGHTGUN_DPAD_LEFT, "D-Pad Left");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_LIGHTGUN, 0, RETRO_DEVICE_ID_LIGHTGUN_DPAD_LEFT, name);
    		name = get_button_name(RETRO_DEVICE_LIGHTGUN, RETRO_DEVICE_ID_LIGHTGUN_DPAD_UP, "D-Pad Up");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_LIGHTGUN, 0, RETRO_DEVICE_ID_LIGHTGUN_DPAD_UP, name);
    		name = get_button_name(RETRO_DEVICE_LIGHTGUN, RETRO_DEVICE_ID_LIGHTGUN_DPAD_DOWN, "D-Pad Down");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_LIGHTGUN, 0, RETRO_DEVICE_ID_LIGHTGUN_DPAD_DOWN, name);
    		name = get_button_name(RETRO_DEVICE_LIGHTGUN, RETRO_DEVICE_ID_LIGHTGUN_DPAD_RIGHT, "D-Pad Right") ;
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_LIGHTGUN, 0, RETRO_DEVICE_ID_LIGHTGUN_DPAD_RIGHT, name);
    		name = get_button_name(RETRO_DEVICE_LIGHTGUN, RETRO_DEVICE_ID_LIGHTGUN_TRIGGER, "Trigger");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_LIGHTGUN, 0, RETRO_DEVICE_ID_LIGHTGUN_TRIGGER, name);
    		name = get_button_name(RETRO_DEVICE_LIGHTGUN, RETRO_DEVICE_ID_LIGHTGUN_AUX_A, "Button 1");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_LIGHTGUN, 0, RETRO_DEVICE_ID_LIGHTGUN_AUX_A, name);
    		name = get_button_name(RETRO_DEVICE_LIGHTGUN, RETRO_DEVICE_ID_LIGHTGUN_AUX_B, "Button 2");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_LIGHTGUN, 0, RETRO_DEVICE_ID_LIGHTGUN_AUX_B, name);
    		name = get_button_name(RETRO_DEVICE_LIGHTGUN, RETRO_DEVICE_ID_LIGHTGUN_AUX_C, "Button 3");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_LIGHTGUN, 0, RETRO_DEVICE_ID_LIGHTGUN_AUX_C, name);
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_LIGHTGUN, 0, RETRO_DEVICE_ID_LIGHTGUN_RELOAD, "Reload");
    		name = get_button_name(RETRO_DEVICE_LIGHTGUN, RETRO_DEVICE_ID_LIGHTGUN_SELECT, "Coin");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_LIGHTGUN, 0, RETRO_DEVICE_ID_LIGHTGUN_SELECT, name);
    		name = get_button_name(RETRO_DEVICE_LIGHTGUN, RETRO_DEVICE_ID_LIGHTGUN_START, "Start");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_LIGHTGUN, 0, RETRO_DEVICE_ID_LIGHTGUN_START, name);
    		break;

    	 case MDT_SegaController:
    		name = get_button_name(RETRO_DEVICE_JOYPAD, RETRO_DEVICE_ID_JOYPAD_LEFT, "D-Pad Left");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_LEFT, name);
    		name = get_button_name(RETRO_DEVICE_JOYPAD, RETRO_DEVICE_ID_JOYPAD_UP, "D-Pad Up");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_UP, name);
    		name = get_button_name(RETRO_DEVICE_JOYPAD, RETRO_DEVICE_ID_JOYPAD_DOWN, "D-Pad Down");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_DOWN,  name);
    		name = get_button_name(RETRO_DEVICE_JOYPAD, RETRO_DEVICE_ID_JOYPAD_RIGHT, "D-Pad Right");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT, name);
    		name = get_button_name(RETRO_DEVICE_JOYPAD, RETRO_DEVICE_ID_JOYPAD_B, "Button 1");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B, name);
    		name = get_button_name(RETRO_DEVICE_JOYPAD, RETRO_DEVICE_ID_JOYPAD_A, "Button 2");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A, name);
    		name = get_button_name(RETRO_DEVICE_JOYPAD, RETRO_DEVICE_ID_JOYPAD_Y, "Button 3");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_Y, name);
    		name = get_button_name(RETRO_DEVICE_JOYPAD, RETRO_DEVICE_ID_JOYPAD_X, "Button 4");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_X, name);
    		name = get_button_name(RETRO_DEVICE_JOYPAD, RETRO_DEVICE_ID_JOYPAD_R, "Button 5");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R, name);
		name = naomi_card_button ? "Insert Card" : get_button_name(RETRO_DEVICE_JOYPAD, RETRO_DEVICE_ID_JOYPAD_L, "Button 6");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L, name);
    		name = get_button_name(RETRO_DEVICE_JOYPAD, RETRO_DEVICE_ID_JOYPAD_R2, "Button 7");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2, name);
    		name = get_button_name(RETRO_DEVICE_JOYPAD, RETRO_DEVICE_ID_JOYPAD_L2, "Button 8");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L2, name);
    		name = get_button_name(RETRO_DEVICE_JOYPAD, RETRO_DEVICE_ID_JOYPAD_START, "Start");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_START, name);
    		name = get_button_name(RETRO_DEVICE_JOYPAD, RETRO_DEVICE_ID_JOYPAD_SELECT, "Coin");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_SELECT, name);
    		name = get_button_name(RETRO_DEVICE_JOYPAD, RETRO_DEVICE_ID_JOYPAD_L3, "Test");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L3, name);
    		name = get_button_name(RETRO_DEVICE_JOYPAD, RETRO_DEVICE_ID_JOYPAD_R3, "Service");
    		if (name != NULL)
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R3, name);
    		name = get_axis_name(0, "Axis 1");
    		if (name != NULL && name[0] != '\0')
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X, name);
    		name = get_axis_name(1, "Axis 2");
    		if (name != NULL && name[0] != '\0')
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y, name);
    		name = get_axis_name(2, "Axis 3");
    		if (name != NULL && name[0] != '\0')
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X, name);
    		name = get_axis_name(3, "Axis 4");
    		if (name != NULL && name[0] != '\0')
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_Y, name);
    		name = get_axis_name(4, NULL);
    		if (name != NULL && name[0] != '\0')
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2, name);
    		name = get_axis_name(5, NULL);
    		if (name != NULL && name[0] != '\0')
		   set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L2, name);
		break;
	 default:
    		break;
    	 }
  	 
      }
   }
   else
   {
      for (i = 0; i < MAPLE_PORTS; i++)
      {
    	 switch (maple_devices[i])
    	 {
    	 case MDT_SegaController:
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_LEFT,  "D-Pad Left");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_UP,    "D-Pad Up");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_DOWN,  "D-Pad Down");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT, "D-Pad Right");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B,     "A");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A,     "B");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_X,     "Y");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_Y,     "X");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L2,    "L Trigger");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2,    "R Trigger");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_START,    "Start");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X, "Analog X");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y, "Analog Y");
    		break;
 
 		case MDT_TwinStick:
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_LEFT,  "L-Stick Left");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_UP,    "L-Stick Up");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_DOWN,  "L-Stick Down");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT, "L-Stick Right");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_B,     "R-Stick Down");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_A,     "R-Stick Right");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_X,     "R-Stick Up");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_Y,     "R-Stick Left");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_L,    "L Turbo");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_R,    "R Turbo");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_L2,    "L Trigger");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_R2,    "R Trigger");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_START,    "Start");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_SELECT,    "Special");
    		break;
 
 		case MDT_AsciiStick:
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_LEFT,  "Stick Left");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_UP,    "Stick Up");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_DOWN,  "Stick Down");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT, "Stick Right");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_B,     "A");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_A,     "B");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_X,     "Y");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_Y,     "X");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_L,    "C");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_R,    "Z");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_TWINSTICK, 0, RETRO_DEVICE_ID_JOYPAD_START,    "Start");
    		break;

    	 case MDT_LightGun:
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_LIGHTGUN, 0, RETRO_DEVICE_ID_LIGHTGUN_DPAD_LEFT,  "D-Pad Left");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_LIGHTGUN, 0, RETRO_DEVICE_ID_LIGHTGUN_DPAD_UP,    "D-Pad Up");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_LIGHTGUN, 0, RETRO_DEVICE_ID_LIGHTGUN_DPAD_DOWN,  "D-Pad Down");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_LIGHTGUN, 0, RETRO_DEVICE_ID_LIGHTGUN_DPAD_RIGHT, "D-Pad Right");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_LIGHTGUN, 0, RETRO_DEVICE_ID_LIGHTGUN_TRIGGER,	   "A");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_LIGHTGUN, 0, RETRO_DEVICE_ID_LIGHTGUN_START,      "Start");
		set_desc(&desc[descriptor_index++], i, RETRO_DEVICE_LIGHTGUN, 0, RETRO_DEVICE_ID_LIGHTGUN_AUX_A,      "B");
		break;
	 default:
    		break;
    	 }
      }
   }
   memset(&desc[descriptor_index++], 0, sizeof(desc[0]));

   environ_cb(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, desc);
}

/* The file's name without its directories. On Windows a path comes with
 * backslashes or with forward slashes - a frontend passes on what it was
 * given, from a command line or a playlist - or with both: after the last
 * of either. (Only the backslash was looked for there: a path with forward
 * slashes was all name, and the files named after the content - a
 * cabinet's EEPROM and its other memories, a memory card of the game's
 * own - got a name that no file can have, and were never written.) */
static void extract_basename(char *buf, const char *path, size_t size)
{
   const char *base = strrchr(path, slash);
#ifdef _WIN32
   const char *forward = strrchr(path, '/');
   if (forward && (!base || forward > base))
      base = forward;
#endif
   if (!base)
      base = path;
   else
      base++;

   strncpy(buf, base, size - 1);
   buf[size - 1] = '\0';
}

static void remove_extension(char *buf, const char *path, size_t size)
{
   char *base;
   strncpy(buf, path, size - 1);
   buf[size - 1] = '\0';

   base = strrchr(buf, '.');

   if (base)
      *base = '\0';
}

#if defined(HAVE_VULKAN) || defined(HAVE_D3D12)
/* The frontend makes a context for its temporal upscaler only for a core
 * that asked before the context is made: asked here, beside
 * SET_HW_RENDER, and again at context_reset for the interface */
static void upscaler_announce(void)
{
	const struct retro_hw_render_upscaler_interface *upscaler = NULL;
	environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_UPSCALER_INTERFACE, (void*)&upscaler);
}
#endif

static void frame_size(unsigned *w, unsigned *h)
{
   *w = screen_width;
   *h = screen_height;
#ifdef HAVE_VULKAN
   /* The Vulkan renderers hand over a framebuffer read from the game's
    * memory (and the picture kept over a change of renderer) as an image of
    * its own size: the frontend is told that size, the image's, and reads
    * no further than it. The drawn frames are the screen's size. */
   if ((settings.pvr.rend == 4 || settings.pvr.rend == 5)
         && lr_vk_presented_width() != 0)
   {
      *w = lr_vk_presented_width();
      *h = lr_vk_presented_height();
   }
#endif
}

#ifdef HAVE_VULKAN

static void retro_vk_context_reset()
{
   struct retro_hw_render_interface *vulkan;
   if (!environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, (void**)&vulkan) || !vulkan)
   {
   	ERROR_LOG(RENDERER, "Get Vulkan HW interface failed\n");
   	return;
   }
   context_resets++;
   take_pending_size();
   lr_vk_set_window_size(screen_width, screen_height);
   if (!lr_vk_init(vulkan))
      return;
   /* The frontend's temporal upscaler, where it has one for this context
    * (rend/upscaler.h): the Vulkan renderers draw for it */
   {
      const struct retro_hw_render_upscaler_interface *upscaler = NULL;
      if (environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_UPSCALER_INTERFACE, (void*)&upscaler)
            && upscaler != NULL && upscaler->interface_version == RETRO_HW_RENDER_UPSCALER_INTERFACE_VERSION)
         upscaler_set_interface(upscaler);
      else
         upscaler_set_interface(NULL);
      if (upscaler_poll(settings.pvr.rend == 4 || settings.pvr.rend == 5))
      {
         resize_pending = true;
         set_variable_visibility();
      }
   }
   /* The renderer is set up now, with the context, and not in the first
    * frame after it: its pipelines, its kernels, its buffers (rend/vulkan:
    * GPU-side TA processing's are made with it, when that is on). The
    * machine is not running here. */
   rend_prepare_renderer();
   /* (and its fixed pipelines made before its first frame, which then
    * never makes or waits for one: AGENTS.md) */
   lr_vk_wait_pipelines();
   ran_since_context = false;
}

static void retro_vk_context_destroy()
{
	/* what was rendered to textures and video memory has not got yet, while it can still be fetched */
	rtt_watch_flush();
	rend_keep_picture();
	rend_term_renderer();
	renderer_changed = true;
	upscaler_set_interface(NULL);
	lr_vk_term();
}

static bool set_vulkan_hw_render(void)
{
	struct retro_hw_render_callback hw_render;
	struct retro_hw_render_context_negotiation_interface negotiation_support;
	/* All of it, not only the fields set below. cache_context was left as
	 * whatever the stack held: when that was not zero the frontend took
	 * this core for one that keeps its context across a video restart,
	 * kept the device, and called neither context_destroy nor
	 * context_reset - and the renderer went on with the interface of the
	 * video driver that had just been freed. No picture from then on, or
	 * a crash in the frontend. (The OpenGL path has always zeroed its
	 * own.) */
	memset(&hw_render, 0, sizeof(hw_render));
	hw_render.context_type = RETRO_HW_CONTEXT_VULKAN;
	hw_render.version_major = VK_API_VERSION_1_0;
	hw_render.version_minor = 0;
	hw_render.context_reset = retro_vk_context_reset;
	hw_render.context_destroy = retro_vk_context_destroy;
	hw_render.debug_context = false;

	if (!environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER, &hw_render))
		return false;
	upscaler_announce();

	negotiation_support.interface_type = RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN;
	negotiation_support.interface_version = 0;
	if (!environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_SUPPORT, &negotiation_support))
		negotiation_support.interface_version = 0;
	/* (version 2 where the frontend has it: lr_vk_negotiation_interface()) */
	environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE,
			(void *)lr_vk_negotiation_interface(negotiation_support.interface_version));

	if (settings.pvr.rend == 0)
		settings.pvr.rend = rend_compute_wanted ? 5 : 4;	/* (Compute is drawn by the per-pixel renderer) */
	else if (settings.pvr.rend == 3)
		settings.pvr.rend = 5;
	renderer_changed = true;
	return true;
}
#else
static bool set_vulkan_hw_render()
{
	return false;
}
#endif

#ifdef HAVE_D3D11
/* Direct3D 11: the frontend's device, through its interface */
static void dx11_context_reset(void)
{
	struct retro_hw_render_interface_d3d11 *iface = NULL;
	if (!environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, (void **)&iface) || iface == NULL
			|| iface->interface_type != RETRO_HW_RENDER_INTERFACE_D3D11)
	{
		ERROR_LOG(RENDERER, "Get DX11 HW interface failed\n");
		return;
	}
	if (iface->interface_version != RETRO_HW_RENDER_INTERFACE_D3D11_VERSION
			&& iface->interface_version != RETRO_HW_RENDER_INTERFACE_D3D11_VERSION_2)
	{
		ERROR_LOG(RENDERER, "Unsupported DX11 interface version %d\n", iface->interface_version);
		return;
	}
	context_resets++;
	take_pending_size();
	if (!lr_dx11_init(iface))
		ERROR_LOG(RENDERER, "DX11 context initialization failed\n");
	renderer_changed = true;
}

static void dx11_context_destroy(void)
{
	/* what was rendered to textures and video memory has not got yet, while it can still be fetched */
	rtt_watch_flush();
	rend_keep_picture();
	rend_term_renderer();
	renderer_changed = true;
	lr_dx11_term();
}

static bool set_dx11_hw_render(void)
{
	/* Version 2 of the interface, where the frontend has it: the context
	 * taken in turns with a frontend that presents from a thread of its
	 * own, which with version 1 hands over a context that cannot read
	 * anything back, and the frame handed over without being copied. A
	 * frontend that does not know of it answers version 0, and version 1
	 * is what is given. */
	static const struct retro_hw_render_context_negotiation_interface_d3d11 negotiation_interface = {
		RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D11,
		RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D11_VERSION,
		RETRO_HW_RENDER_INTERFACE_D3D11_VERSION_2,
	};
	struct retro_hw_render_callback hw_render;
	struct retro_hw_render_context_negotiation_interface probe;
	memset(&hw_render, 0, sizeof(hw_render));
	hw_render.context_type = RETRO_HW_CONTEXT_D3D11;
	hw_render.version_major = 11;
	hw_render.version_minor = 0;
	hw_render.context_reset = dx11_context_reset;
	hw_render.context_destroy = dx11_context_destroy;

	if (!environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER, &hw_render))
		return false;

	memset(&probe, 0, sizeof(probe));
	probe.interface_type = RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D11;
	probe.interface_version = 0;
	if (environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_SUPPORT, &probe)
			&& probe.interface_version >= 1)
		environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE, (void *)&negotiation_interface);

	if (settings.pvr.rend == 0)
		settings.pvr.rend = 6;
	else if (settings.pvr.rend == 3)
		settings.pvr.rend = 7;
	renderer_changed = true;
	return true;
}
#else
static bool set_dx11_hw_render(void)
{
	return false;
}
#endif

#ifdef HAVE_D3D9
/* Direct3D 9: the frontend's device, through its interface */
static void dx9_context_reset(void)
{
	struct retro_hw_render_interface_d3d9 *iface = NULL;
	if (!environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, (void **)&iface) || iface == NULL
			|| iface->interface_type != RETRO_HW_RENDER_INTERFACE_D3D9)
	{
		ERROR_LOG(RENDERER, "Get DX9 HW interface failed\n");
		return;
	}
	/* (any version from the first on: a later one only adds to it) */
	if (iface->interface_version < RETRO_HW_RENDER_INTERFACE_D3D9_VERSION)
	{
		ERROR_LOG(RENDERER, "Unsupported DX9 interface version %d\n", iface->interface_version);
		return;
	}
	context_resets++;
	take_pending_size();
	if (!lr_dx9_init(iface))
		ERROR_LOG(RENDERER, "DX9 context initialization failed\n");
	renderer_changed = true;
}

/* The device is about to be reset, or released: everything of this core's
 * in its default pool goes, and comes again with context_reset */
static void dx9_context_destroy(void)
{
	/* what was rendered to textures and video memory has not got yet, while it can still be fetched */
	rtt_watch_flush();
	rend_keep_picture();
	rend_term_renderer();
	renderer_changed = true;
	lr_dx9_term();
}

static bool set_dx9_hw_render(void)
{
	struct retro_hw_render_callback hw_render;
	memset(&hw_render, 0, sizeof(hw_render));
	hw_render.context_type = RETRO_HW_CONTEXT_D3D9;
	hw_render.version_major = 9;
	hw_render.version_minor = 0;
	hw_render.context_reset = dx9_context_reset;
	hw_render.context_destroy = dx9_context_destroy;

	if (!environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER, &hw_render))
		return false;

	/* (no per-pixel sorting: per triangle, or per strip) */
	if (settings.pvr.rend == 0 || settings.pvr.rend == 3)
		settings.pvr.rend = 8;
	renderer_changed = true;
	return true;
}
#else
static bool set_dx9_hw_render(void)
{
	return false;
}
#endif

#ifdef HAVE_D3D12
/* Direct3D 12: the frontend's device and queue, through its interface */
static void dx12_context_reset(void)
{
	struct retro_hw_render_interface_d3d12 *iface = NULL;
	if (!environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, (void **)&iface) || iface == NULL
			|| iface->interface_type != RETRO_HW_RENDER_INTERFACE_D3D12)
	{
		ERROR_LOG(RENDERER, "Get DX12 HW interface failed\n");
		return;
	}
	if (iface->interface_version != RETRO_HW_RENDER_INTERFACE_D3D12_VERSION
			&& iface->interface_version != RETRO_HW_RENDER_INTERFACE_D3D12_VERSION_2)
	{
		ERROR_LOG(RENDERER, "Unsupported DX12 interface version %d\n", iface->interface_version);
		return;
	}
	context_resets++;
	take_pending_size();
	renderer_changed = true;
	if (!lr_dx12_init(iface))
	{
		ERROR_LOG(RENDERER, "DX12 context initialization failed\n");
		return;
	}
	/* The frontend's temporal upscaler, where it has one for this context
	 * (rend/upscaler.h): the Direct3D 12 renderers draw for it */
	{
		const struct retro_hw_render_upscaler_interface *upscaler = NULL;
		if (environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_UPSCALER_INTERFACE, (void*)&upscaler)
				&& upscaler != NULL && upscaler->interface_version == RETRO_HW_RENDER_UPSCALER_INTERFACE_VERSION)
			upscaler_set_interface(upscaler);
		else
			upscaler_set_interface(NULL);
		if (upscaler_poll(settings.pvr.rend == 9 || settings.pvr.rend == 10))
		{
			resize_pending = true;
			set_variable_visibility();
		}
	}
	/* The renderer set up now, with the context, and its pipelines made
	 * before its first frame, as Vulkan's (retro_vk_context_reset()): the
	 * machine is not running here */
	rend_prepare_renderer();
	lr_dx12_wait_pipelines();
	ran_since_context = false;
}

static void dx12_context_destroy(void)
{
	/* what was rendered to textures and video memory has not got yet, while it can still be fetched */
	rtt_watch_flush();
	rend_keep_picture();
	rend_term_renderer();
	renderer_changed = true;
	upscaler_set_interface(NULL);
	lr_dx12_term();
}

static bool set_dx12_hw_render(void)
{
	/* Version 2 of the interface, where the frontend has it: the frame
	 * handed over with the fence that says when it is drawn, and read by
	 * the frontend where it is, with no copy, a picture for each of its
	 * sync indexes. A frontend that does not know of it answers version 0,
	 * and version 1 is what is given. */
	static const struct retro_hw_render_context_negotiation_interface_d3d12 negotiation_interface = {
		RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D12,
		RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D12_VERSION,
		RETRO_HW_RENDER_INTERFACE_D3D12_VERSION_2,
	};
	struct retro_hw_render_callback hw_render;
	struct retro_hw_render_context_negotiation_interface probe;
	memset(&hw_render, 0, sizeof(hw_render));
	hw_render.context_type = RETRO_HW_CONTEXT_D3D12;
	hw_render.version_major = 12;
	hw_render.version_minor = 0;
	hw_render.context_reset = dx12_context_reset;
	hw_render.context_destroy = dx12_context_destroy;

	if (!environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER, &hw_render))
		return false;
	upscaler_announce();

	memset(&probe, 0, sizeof(probe));
	probe.interface_type = RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D12;
	probe.interface_version = 0;
	if (environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_SUPPORT, &probe)
			&& probe.interface_version >= 1)
		environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE, (void *)&negotiation_interface);

	if (settings.pvr.rend == 0)
		settings.pvr.rend = rend_compute_wanted ? 10 : 9;	/* (Compute is drawn by the per-pixel renderer) */
	else if (settings.pvr.rend == 3)
		settings.pvr.rend = 10;
	renderer_changed = true;
	return true;
}
#else
static bool set_dx12_hw_render(void)
{
	return false;
}
#endif

#ifdef HAVE_DEKO3D
/* deko3d (Nintendo Switch): the frontend's device, through its interface,
 * and its library (rend/deko3d/dk_library.h) */
static void dk_context_reset(void)
{
	struct retro_hw_render_interface_deko3d *iface = NULL;
	if (!environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, (void **)&iface) || iface == NULL
			|| iface->interface_type != RETRO_HW_RENDER_INTERFACE_DEKO3D)
	{
		ERROR_LOG(RENDERER, "Get deko3d HW interface failed\n");
		return;
	}
	if (iface->interface_version != RETRO_HW_RENDER_INTERFACE_DEKO3D_VERSION)
	{
		ERROR_LOG(RENDERER, "Unsupported deko3d interface version %d\n", iface->interface_version);
		return;
	}
	context_resets++;
	take_pending_size();
	renderer_changed = true;
	if (!lr_dk_init(iface))
	{
		ERROR_LOG(RENDERER, "deko3d context initialization failed\n");
		return;
	}
	/* (the renderer set up now, with the context, and not in the first
	 * frame after it: the machine is not running here) */
	rend_prepare_renderer();
	set_variable_visibility();
}

static void dk_context_destroy(void)
{
	/* what was rendered to textures and video memory has not got yet, while it can still be fetched */
	rtt_watch_flush();
	rend_keep_picture();
	rend_term_renderer();
	renderer_changed = true;
	lr_dk_term();
}

static bool set_deko3d_hw_render(void)
{
	struct retro_hw_render_callback hw_render;
	/* (a frontend built without the library cannot be drawn with it) */
	if (!lr_dk_library_there())
		return false;
	memset(&hw_render, 0, sizeof(hw_render));
	hw_render.context_type = RETRO_HW_CONTEXT_DEKO3D;
	hw_render.version_major = 1;
	hw_render.version_minor = 0;
	hw_render.context_reset = dk_context_reset;
	hw_render.context_destroy = dk_context_destroy;

	if (!environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER, &hw_render))
		return false;

	/* (no per-pixel sorting: per triangle, or per strip) */
	if (settings.pvr.rend == 0 || settings.pvr.rend == 3)
		settings.pvr.rend = 11;
	renderer_changed = true;
	return true;
}
#else
static bool set_deko3d_hw_render(void)
{
	return false;
}
#endif

#ifdef HAVE_METAL
/* Metal (macOS, iOS, tvOS): the frontend's device and command queue, through
 * its interface */
static void mtl_context_reset(void)
{
	struct retro_hw_render_interface_metal *iface = NULL;
	if (!environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, (void **)&iface) || iface == NULL
			|| iface->interface_type != RETRO_HW_RENDER_INTERFACE_METAL)
	{
		ERROR_LOG(RENDERER, "Get Metal HW interface failed\n");
		return;
	}
	if (iface->interface_version != RETRO_HW_RENDER_INTERFACE_METAL_VERSION)
	{
		ERROR_LOG(RENDERER, "Unsupported Metal interface version %d\n", iface->interface_version);
		return;
	}
	context_resets++;
	take_pending_size();
	renderer_changed = true;
	if (!lr_mtl_init(iface))
	{
		ERROR_LOG(RENDERER, "Metal context initialization failed\n");
		return;
	}
	/* (the renderer set up now, with the context, and not in the first
	 * frame after it: the machine is not running here) */
	rend_prepare_renderer();
	set_variable_visibility();
}

static void mtl_context_destroy(void)
{
	/* what was rendered to textures and video memory has not got yet, while it can still be fetched */
	rtt_watch_flush();
	rend_keep_picture();
	rend_term_renderer();
	renderer_changed = true;
	lr_mtl_term();
}

static bool set_metal_hw_render(void)
{
	struct retro_hw_render_callback hw_render;
	memset(&hw_render, 0, sizeof(hw_render));
	hw_render.context_type = RETRO_HW_CONTEXT_METAL;
	hw_render.version_major = 1;
	hw_render.version_minor = 0;
	hw_render.context_reset = mtl_context_reset;
	hw_render.context_destroy = mtl_context_destroy;

	if (!environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER, &hw_render))
		return false;

	/* (one renderer for every sorting: rend_per_pixel_wanted) */
	if (settings.pvr.rend == 0 || settings.pvr.rend == 3)
		settings.pvr.rend = 12;
	renderer_changed = true;
	return true;
}
#else
static bool set_metal_hw_render(void)
{
	return false;
}
#endif

static bool set_opengl_hw_render(u32 preferred)
{
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
	glsm_ctx_params_t params = {0};

	params.context_reset         = context_reset;
	params.context_destroy       = context_destroy;
	params.environ_cb            = environ_cb;
#ifdef TARGET_NO_STENCIL
	params.stencil               = false;
#else
	params.stencil               = true;
#endif
	params.imm_vbo_draw          = NULL;
	params.imm_vbo_disable       = NULL;
#ifdef HAVE_GL4
	if (settings.pvr.rend == 3)
	{
		params.context_type          = (enum retro_hw_context_type)preferred;
		if (preferred == RETRO_HW_CONTEXT_OPENGL)
		{
			/* Compatibility context: request no specific version and take the
			 * driver's maximum. (This code used to write a version into a local
			 * retro_hw_render_callback that was immediately discarded -- dead
			 * code.) Whether the resulting context actually has the GL 4.3
			 * features per-pixel sorting needs is checked at renderer init,
			 * which falls back to the per-triangle renderer if not. */
			params.major = 0;
			params.minor = 0;
		}
		else
		{
			/* A core context: ask for no more than the per-triangle
			 * renderer does. Drivers answer that with the newest version
			 * they have, which is 4.3 or later wherever per-pixel sorting
			 * can work, and renderer init checks, as above. Asking for 4.3
			 * outright does not come back as a refusal where there is none:
			 * the frontend finds out when it opens its video driver, and
			 * gives up on the content altogether. */
			params.major = 3;
			params.minor = 0;
		}
	}
	else
	{
		params.context_type          = (enum retro_hw_context_type)preferred;
		params.major                 = 3;
		params.minor                 = 0;
	}
#elif defined(HAVE_GL3)
	params.context_type          = (enum retro_hw_context_type)preferred;
	params.major                 = 3;
	params.minor                 = 0;
#endif

	if (glsm_ctl(GLSM_CTL_STATE_CONTEXT_INIT, &params))
		return true;

#ifdef HAVE_GL4
	/* The per-pixel (OIT) context could not be obtained -- e.g. the frontend's
	 * driver cannot provide GL 4.3 (the 2020 shape of libretro/flycast#874).
	 * Degrade to the per-triangle renderer and retry with a plain GL 3.0
	 * request so the content still loads instead of failing outright. */
	if (settings.pvr.rend == 3)
	{
		NOTICE_LOG(RENDERER, "Per-pixel (OIT) GL context unavailable, falling back to the per-triangle renderer\n");
		settings.pvr.rend = 0;
	}
#endif
	/* The retry version must be explicit and non-zero: glsm ignores zero
	 * version fields and keeps the previously requested values, which would
	 * silently re-send the request that was just rejected. */
	params.context_type       = (enum retro_hw_context_type)preferred;
	params.major              = 3;
	params.minor              = 0;
	return glsm_ctl(GLSM_CTL_STATE_CONTEXT_INIT, &params);
#else
	return false;
#endif
}

/* Loading/unloading games */
/* The game to start from a merged romset: a core option made for the
 * romset that is being loaded.
 *
 * A merged set is a game and its clones - other versions of it - in one
 * archive. A file named for a clone says which is wanted; the set under
 * the game's own name, which is how such a set comes, cannot, so there is
 * an option for it. Its values are the sets in the archive and what it
 * shows are their games' names, and both are the romset's: it cannot be
 * in the table the options are declared from. So the options are declared
 * again, with it among them, when the content turns out to be such a set
 * - and once more without it when the next content is not, should the
 * frontend not have asked for them in between.
 *
 * The frontend keeps the choice like any option's. One made for a romset
 * means nothing to another: the value is not in that one's list, and the
 * game is started. (Saved as a game option it stays with its romset.) It
 * is read here once, before the romset is loaded: changing it takes
 * effect when the content is started again.
 *
 * Before update_variables(), which says which options are to be shown: a
 * new declaration shows them all. */
#define MERGED_SET_KEY CORE_OPTION_NAME "_naomi_merged_set"

static void merged_set_option(const char *content_path)
{
   static struct retro_core_option_v2_definition *defs_with;
   static bool declared_with;
   struct retro_core_option_v2_definition *const defs = option_defs_us;
   NaomiSet sets[RETRO_NUM_CORE_OPTION_VALUES_MAX - 1];
   struct retro_variable var = { MERGED_SET_KEY, NULL };
   const char *ext = path_get_extension(content_path);
   int count = 0;
   size_t options, at, i;

   naomi_cart_WantSet(NULL);
   if (!path_get_archive_delim(content_path)
         && (!strcasecmp(ext, "zip") || !strcasecmp(ext, "7z") || !strcasecmp(ext, "rar")))
      count = naomi_cart_MergedSets(content_path, sets, (int)(sizeof(sets) / sizeof(sets[0])));

   if (count == 0)
   {
      if (declared_with)
      {
         declared_with = false;
         libretro_set_core_options(environ_cb, &categoriesSupported);
      }
      return;
   }

   /* after the option that chooses the BIOS, with the machine's others */
   for (options = 0, at = 0; defs[options].key != NULL; options++)
      if (!strcmp(defs[options].key, CORE_OPTION_NAME "_use_real_bios"))
         at = options + 1;
   free(defs_with);
   defs_with = (struct retro_core_option_v2_definition *)calloc(options + 2, sizeof(*defs_with));
   if (defs_with == NULL)
      return;
   memcpy(defs_with, defs, at * sizeof(*defs));
   memcpy(defs_with + at + 1, defs + at, (options - at) * sizeof(*defs));
   defs_with[at].key  = MERGED_SET_KEY;
   defs_with[at].desc = "Game to Start From This Merged Romset";
   defs_with[at].info = "This romset has a game and other versions of it. Choose the one to start; the change takes effect when the content is started again (Close Content, then load it). 'Save Game Options' keeps the choice with this romset.";
   for (i = 0; i < (size_t)count; i++)
   {
      defs_with[at].values[i].value = sets[i].name;
      defs_with[at].values[i].label = sets[i].description;
   }
   defs_with[at].default_value = sets[0].name;

   options_us.definitions = defs_with;
   libretro_set_core_options(environ_cb, &categoriesSupported);
   options_us.definitions = defs;
   declared_with = true;

   if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
      naomi_cart_WantSet(var.value);
}

/* The multi-region BIOS (a hack of epr-21576h or epr-23605c) reads the
 * region from the DIP switches, which the I/O board reports: whether it is
 * the one loaded is in its contents, read once as the game is loaded. */
static void naomi_bios_detect_multiregion(void)
{
   uint32_t crc;

   naomi_bios_multiregion = false;
   if (!SYSTEM_IS_NAOMI() || !bios_loaded || sys_rom.data == NULL || sys_rom.size < 0x200000)
      return;
   crc = encoding_crc32(0, sys_rom.data, 0x200000);
   naomi_bios_multiregion = crc == 0xcce01f1f		/* epr-21576h_multi.ic27 */
         || crc == 0x353fdbcd;						/* epr-23605c_multi.ic27 */
   if (naomi_bios_multiregion)
      NOTICE_LOG(NAOMI, "Multi-region BIOS: Korea set on the DIP switches\n");
}

bool retro_load_game(const struct retro_game_info *game)
{
   const char *dir = NULL;
   const char *vmu_dir = NULL;
#ifdef _WIN32
   char slash = '\\';
#else
   char slash = '/';
#endif
   const char *content_path = game->path;
   const char *delim = path_get_archive_delim(game->path);
   /* (a load is on one thread: room of its own, not the stack's) */
   static char archived[1024];
   char *ext;
   u32 preferred;
   bool foundRenderApi = false;
   int rotation;

#ifdef HOST_SWITCH
   /* The first write to a page the core protects would end the program. */
   if (!nx_faults_install())
   {
      ERROR_LOG(COMMON, "This frontend does not hand cores their page faults: it is too old for this core\n");
      return false;
   }
#endif

   /* The disc list is this content's. A load that failed is not followed
    * by retro_unload_game(), so what it read of a playlist is still here:
    * the next content would start from that playlist's first disc. */
   lr_disk_clear();
   disc_tray_open = false;
   /* (the drive starts on this content's disc, not on the last one an
    * earlier content's disc control put in) */
   settings.imgread.LoadDefaultImage = false;
   if (game_data)
      free(game_data);
   game_data = NULL;

   /* The frontend may name a member inside an archive. The archive is
    * the content: a romset when its name is a known one, else the disc
    * image inside it, which the named member stands in for unless it is
    * a disc image itself. */
   if (delim)
   {
      size_t arc_len = delim - game->path;
      if (arc_len >= sizeof(archived))
         return false;
      memcpy(archived, game->path, arc_len);
      archived[arc_len] = '\0';
      /* Named after the archive, whichever member was picked */
      extract_basename(g_base_name, archived, sizeof(g_base_name));
      extract_directory(game_dir, archived, sizeof(game_dir));
      if (naomi_cart_GetSystemType(archived) < 0
            && !archive_resolve_disc(game->path, archived, sizeof(archived)))
      {
         log_cb(RETRO_LOG_ERROR, "%s is neither a known Naomi/AtomisWave romset nor an archive holding a disc image (gdi, cue, chd, cdi)\n", game->path);
         return false;
      }
      content_path = archived;
   }
   else
   {
      extract_basename(g_base_name, game->path, sizeof(g_base_name));
      extract_directory(game_dir, game->path, sizeof(game_dir));
   }

   /* Storing rom dir for later use */
   snprintf(g_roms_dir, sizeof(g_roms_dir), "%s%c", game_dir, slash);

   if (environ_cb(RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE, &lr_rumble) && log_cb)
        log_cb(RETRO_LOG_DEBUG, "Rumble interface supported!\n");

   if (!(environ_cb(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY, &dir) && dir))
      dir = game_dir;

   snprintf(game_dir, sizeof(game_dir), "%s%cdc%c", dir, slash, slash);
   snprintf(game_dir_no_slash, sizeof(game_dir_no_slash), "%s%cdc", dir, slash);

   /* Per-content VMU additions START */
   /* > Get save directory */
   if (!(environ_cb(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY, &vmu_dir) && vmu_dir))
      vmu_dir = game_dir;

   snprintf(vmu_dir_no_slash, sizeof(vmu_dir_no_slash), "%s", vmu_dir);

   /* > Get content name */
   remove_extension(content_name, g_base_name, sizeof(content_name));

   if (content_name[0] == '\0')
      snprintf(content_name, sizeof(content_name), "vmu_save");
   /* Per-content VMU additions END */

   settings.dreamcast.cable = 3;

   ext = strrchr(g_base_name, '.');

   /* A Dreamcast program as an ELF file, not a disc: the HLE BIOS loads it
    * into memory and starts it, with the drive empty. Said before the
    * options are read, which choose the BIOS. */
   if (ext && (!strcmp(ext, ".elf") || !strcmp(ext, ".ELF")))
      strlcpy(settings.reios.ElfFile, content_path, sizeof(settings.reios.ElfFile));
   else
      settings.reios.ElfFile[0] = 0;

   merged_set_option(content_path);
   update_variables(true);

   {
      /* Check for extension .lst, .bin, .dat or .zip. If found, we will set the system type
       * automatically to Naomi or AtomisWave. */
      if (ext)
      {
         log_cb(RETRO_LOG_INFO, "File extension is: %s\n", ext);
         if (!strcmp(".lst", ext)
        	   || !strcmp(".bin", ext) || !strcmp(".BIN", ext)
        	   || !strcmp(".dat", ext) || !strcmp(".DAT", ext)
        	   || !strcmp(".zip", ext) || !strcmp(".ZIP", ext)
        	   || !strcmp(".7z", ext) || !strcmp(".7Z", ext)
        	   || !strcmp(".rar", ext) || !strcmp(".RAR", ext))
         {
            /* A content path naming a member was resolved above: it is
             * a disc image, or the romset archive itself */
            int system = path_get_archive_delim(content_path)
               ? DC_PLATFORM_DREAMCAST : naomi_cart_GetSystemType(content_path);
            if (system < 0)
            {
               /* Not a romset: a zip or 7z holding a Dreamcast disc image */
               if (!archive_resolve_disc(content_path, archived, sizeof(archived)))
               {
                  log_cb(RETRO_LOG_ERROR, "%s is neither a known Naomi/AtomisWave romset nor an archive holding a disc image (gdi, cue, chd, cdi)\n", content_path);
                  return false;
               }
               content_path = archived;
               system = DC_PLATFORM_DREAMCAST;
            }
            settings.System = system;
            /* A NAOMI 2 game goes by how long its processor takes over
             * things: with the legacy timing Virtua Fighter 4 draws
             * stages unlit. (Before the machine is made: everything timed
             * is laid out for one timing or the other.) */
            if (settings.System == DC_PLATFORM_NAOMI2 && !settings.dynarec.AccurateTiming)
            {
               settings.dynarec.AccurateTiming = true;
               NOTICE_LOG(COMMON, "SH4 timing: accurate, as a NAOMI 2 needs\n");
            }
            /* System may have changed - have to update
             * hidden core options */
            set_variable_visibility();
         }
         /* If m3u playlist found load the paths into array */
         else if (!strcmp(".m3u", ext) || !strcmp(".M3U", ext))
         {
            if (!lr_disk_read_m3u(content_path, g_roms_dir))
            {
               if (log_cb)
                  log_cb(RETRO_LOG_ERROR, "%s\n", "[libretro]: failed to read m3u file ...\n");
               return false;
            }
         }
      }
   }

   if (content_path[0] == '\0')
   {
	  if (settings.System == DC_PLATFORM_DREAMCAST)
		 boot_to_bios = true;
	  else
		 return false;
   }
   if (settings.System != DC_PLATFORM_DREAMCAST || settings.reios.ElfFile[0] != 0)
   	boot_to_bios = false;

   if (!boot_to_bios && (settings.reios.ElfFile[0] == 0))
   {
      /* (a playlist read gives the discs, or the content is the one disc) */
      game_data = lr_disk_start(content_path);
   }

   {
      static char data_dir[1024];

      snprintf(data_dir, sizeof(data_dir), "%s%s", game_dir, "data");

      if (!path_is_directory(data_dir))
         path_mkdir(data_dir);
   }

   if (!environ_cb(RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER, &preferred))
      preferred = RETRO_HW_CONTEXT_DUMMY;

   if (preferred == RETRO_HW_CONTEXT_OPENGL || preferred == RETRO_HW_CONTEXT_OPENGL_CORE
    || preferred == RETRO_HW_CONTEXT_OPENGLES2 || preferred == RETRO_HW_CONTEXT_OPENGLES3
    || preferred == RETRO_HW_CONTEXT_OPENGLES_VERSION)
   {
      foundRenderApi = set_opengl_hw_render(preferred);
   }
   else if (preferred == RETRO_HW_CONTEXT_VULKAN)
   {
      foundRenderApi = set_vulkan_hw_render();
   }
   /* (and where there is no Direct3D 11 renderer, or the frontend will not
    * have it after all, whatever else there is, as before) */
   else if (preferred == RETRO_HW_CONTEXT_D3D11 && set_dx11_hw_render())
   {
      foundRenderApi = true;
   }
   else if (preferred == RETRO_HW_CONTEXT_D3D9 && set_dx9_hw_render())
   {
      foundRenderApi = true;
   }
   else if (preferred == RETRO_HW_CONTEXT_D3D12 && set_dx12_hw_render())
   {
      foundRenderApi = true;
   }
   else if (preferred == RETRO_HW_CONTEXT_DEKO3D && set_deko3d_hw_render())
   {
      foundRenderApi = true;
   }
   else if (preferred == RETRO_HW_CONTEXT_METAL && set_metal_hw_render())
   {
      foundRenderApi = true;
   }
   else
   {
      /* fallback when not supported (or auto-switching disabled), let's try all supported drivers */
      foundRenderApi = set_vulkan_hw_render();
#if defined(HAVE_OPENGLES)
      if (!foundRenderApi)
         foundRenderApi = set_opengl_hw_render(RETRO_HW_CONTEXT_OPENGLES3);
      if (!foundRenderApi)
         foundRenderApi = set_opengl_hw_render(RETRO_HW_CONTEXT_OPENGLES2);
#else
      if (!foundRenderApi)
         foundRenderApi = set_opengl_hw_render(RETRO_HW_CONTEXT_OPENGL_CORE);
      if (!foundRenderApi)
         foundRenderApi = set_opengl_hw_render(RETRO_HW_CONTEXT_OPENGL);
#endif
      if (!foundRenderApi)
         foundRenderApi = set_dx11_hw_render();
      if (!foundRenderApi)
         foundRenderApi = set_dx12_hw_render();
      if (!foundRenderApi)
         foundRenderApi = set_dx9_hw_render();
      if (!foundRenderApi)
         foundRenderApi = set_deko3d_hw_render();
      if (!foundRenderApi)
         foundRenderApi = set_metal_hw_render();
   }

   if (!foundRenderApi)
      return false;

#ifdef HAVE_HDR_OUTPUT
   /* Color Format: asked of the frontend for a renderer that has the HDR
    * output - Vulkan, Direct3D 11, Direct3D 12, Metal - before its context is
    * made, which is what makes the picture it hands over. Any other draws
    * the 24-bit picture. */
   if (settings.pvr.rend == 4 || settings.pvr.rend == 5 || settings.pvr.rend == 6 || settings.pvr.rend == 7
         || settings.pvr.rend == 9 || settings.pvr.rend == 10 || settings.pvr.rend == 12)
   {
      if (hdr_libretro_negotiate(environ_cb))
         NOTICE_LOG(BOOT, "Color Format: HDR output, %s\n", hdr_output.format == HDR_OUTPUT_SCRGB ? "scRGB" : "HDR10");
      else if (hdr_libretro_wanted())
         WARN_LOG(BOOT, "Color Format: the frontend does not present this HDR output; 24-bit\n");
   }
   else
   {
      hdr_libretro_reset();
      if (hdr_libretro_wanted())
         WARN_LOG(BOOT, "Color Format: HDR output is for the Vulkan, Direct3D 11, Direct3D 12 and Metal renderers; 24-bit\n");
   }
#endif

   if (settings.System != DC_PLATFORM_DREAMCAST)
   {
      if (environ_cb(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY, &dir) && dir) {
         static char g_save_dir[PATH_MAX];
         strncpy(g_save_dir, dir, sizeof(g_save_dir));
         if(strcmp(g_save_dir,g_roms_dir) != 0)
            snprintf(save_dir, sizeof(save_dir), "%s%creicast%c", g_save_dir, slash, slash);
         else
            strncpy(save_dir, g_roms_dir, sizeof(save_dir));
         if (!path_is_directory(save_dir))
         {
            DEBUG_LOG(BOOT, "Creating dir: %s\n", save_dir);
            path_mkdir(save_dir);
         }
      }
      else
         strncpy(save_dir, g_roms_dir, sizeof(save_dir));
      INFO_LOG(BOOT, "Setting save dir to %s\n", save_dir);
      snprintf(eeprom_file, sizeof(eeprom_file), "%s%s.eeprom", save_dir, g_base_name);
      snprintf(nvmem_file, sizeof(nvmem_file), "%s%s.nvmem", save_dir, g_base_name);
      snprintf(nvmem_file2, sizeof(nvmem_file2), "%s%s.nvmem2", save_dir, g_base_name);
   }

   /* (a Patch Manager title's Expansion RAM: the memory the machine is made with) */
   settings.dreamcast.ExpansionRam = patch_manager_memory();
   dc_prepare_system();
   /* (again, for frames of the machine's size, now that it is known) */
   ta_set_walk_check(ta_header_check);

   naomi_ffb_clear();
   if (dc_init())
   {
   	ERROR_LOG(BOOT, "Initialization failed\n");
   	return false;
   }
   patch_manager_start();
   naomi_bios_detect_multiregion();
   midiffb_init();
   rotation = rotate_screen ? 3 : 0;
   if (naomi_cart_GetRotation() == 3)
      rotation = rotate_screen ? 0 : 1;
   environ_cb(RETRO_ENVIRONMENT_SET_ROTATION, &rotation);
   if (devices_need_refresh)
      refresh_devices(true);

   game_loaded = true;
   /* (the disc's titles' options, now that it is known which it is) */
   patch_manager_visibility();
   return true;
}

bool retro_load_game_special(unsigned game_type, const struct retro_game_info *info, size_t num_info)
{
   return false; /* TODO (?) */
}

void retro_unload_game(void)
{
   /* A load that did not go through (no renderer the frontend would give:
    * RetroArch's second instance for run-ahead asks a core it has loaded a
    * second time for a game, refuses it a context, and unloads it) has no
    * machine to stop: the processor's functions are not there to call. */
   if (!game_loaded)
   {
      if (game_data)
         free(game_data);
      game_data = NULL;
      lr_disk_clear();
      return;
   }
#if defined(HAVE_VULKAN) || defined(HAVE_D3D12)
   if (rend_warming_runs != 0)
      NOTICE_LOG(RENDERER, "%u frames showed the kept picture while a renderer's pipelines were made\n",
            rend_warming_runs);
   rend_warming_runs = 0;
   rend_warming = false;
#endif
   game_loaded = false;
   /* The machine is going, video memory with it: nothing is to be written
    * there after this (the context is destroyed later than this). */
   rtt_watch_forget();
   last_picture_drop();
#ifdef HAVE_VULKAN
   /* The pipelines made so far kept now: a frontend may not destroy the
    * context, where they are kept too, before it quits */
   lr_vk_save_pipeline_cache();
#endif
   if (game_data)
      free(game_data);
   game_data = NULL;
   settings.reios.ElfFile[0] = 0;
   /* The disc list belongs to this content: the next load starts its own */
   lr_disk_clear();
   /* (an open tray is this machine's: the next game starts with it shut) */
   disc_tray_open = false;

#if !defined(TARGET_NO_THREADS)
   if (emu_thread_started)
   {
	   /* The emulation thread is asleep between frames. Take the machine,
	    * so no save state on another thread is in the middle of it, then
	    * let the thread shut it down. */
	   DEBUG_LOG(COMMON, "Waiting for emu thread to end...\n");
	   emu_hold();
	   emu_baton_tell_thread_to_exit(&emu_baton);
	   emu_thread_join();
	   emu_thread_started = false;
	   emu_baton_thread_gone(&emu_baton);
	   DEBUG_LOG(COMMON, "...Done\n");
   }
   else
#endif
   {
	   dc_stop();
	   dc_term();
   }
   /* (its log, and its memory; the next game's options turn it on again) */
   ta_set_walk_check(false);
   /* The next game's first frame starts its own emulation thread: a
    * frontend that loads it without retro_deinit() in between waited for
    * ever on a thread that was never started. */
   first_run = true;
   /* (the machine has stopped: the next game starts with the VMUs silent) */
   vmu_beep_reset();
   /* (and with no force feedback board, a BIOS that is not the multi-region
    * one until it says so, and the wheel's rumble stopped) */
   midiffb_term();
   naomi_bios_multiregion = false;
   naomi_ffb_clear();
   rumble_stop();
   /* The devices have handed over the last of what they had to save and
    * waited for it to be written: the writer's thread goes too. */
   save_writer_stop();
}


/* Memory/Serialization */
void *retro_get_memory_data(unsigned type)
{
   if ( type == RETRO_MEMORY_SYSTEM_RAM )
      return mem_b.data;
   /* (the PowerVR's memory as its 64-bit area has it) */
   if ( type == RETRO_MEMORY_VIDEO_RAM )
      return vram.data;
   return 0; /* TODO */
}

size_t retro_get_memory_size(unsigned type)
{
   if ( type == RETRO_MEMORY_SYSTEM_RAM )
      return mem_b.size;
   if ( type == RETRO_MEMORY_VIDEO_RAM )
      return vram.size;
   return 0; /* TODO */
}

/* A frontend asks how large a state is once and keeps the answer - for
 * run-ahead and for rewind it does. A state was not the same size every
 * time: the tile accelerator's lists were in it for as long as they were
 * at that moment, and told the size of one moment the frontend had no room
 * for the state of another, which was refused, and gave up run-ahead for
 * good. Since V21 the size that is counted is the most a state of this
 * machine with these devices can be - the lists are counted at the most a
 * state carries of them (TA_STATE_MAX) - and what a state does not use of
 * that is zeroes. The little more that is told here was for the states
 * before that, and is left. */
#define STATE_HEADROOM 4096

size_t retro_serialize_size (void)
{
   unsigned int total_size = 0 ;
   void *data = NULL ;

   dc_serialize(&data, &total_size) ;

   return (size_t)total_size + STATE_HEADROOM;
}

bool retro_serialize(void *data, size_t size)
{
   unsigned int total_size = 0 ;
   void *data_ptr = data ;
   bool result = false ;

#if !defined(TARGET_NO_THREADS)
   emu_hold();
#endif

   /* (what a Patch Manager title changed for the picture alone, put back) */
   pdc_patch_manager_settle();
   /* The frontend may be going by a size it was told earlier - before a
    * device was plugged in, say. Counted first, which costs nothing: a
    * state that does not fit is refused. It used to be written past the
    * end of what the frontend had room for. */
   {
      unsigned int needed = 0;
      void *nowhere = NULL;

      dc_serialize(&nowhere, &needed);
      if (needed + LR_DISK_TRAILER_SIZE > size)
      {
#if !defined(TARGET_NO_THREADS)
         emu_release();
#endif
         return false;
      }
   }

   result = dc_serialize(&data_ptr, &total_size) ;
   /* (the same bytes for the same state, whatever was in the frontend's buffer) */
   if (total_size < size)
      memset((u8 *)data + total_size, 0, size - total_size);
   lr_disk_trailer_write((u8 *)data + total_size);

#if !defined(TARGET_NO_THREADS)
   emu_release();
#endif

    return result ;
}

bool retro_unserialize(const void * data, size_t size)
{
   unsigned int total_size = 0 ;
   void *data_ptr = (void*)data ;
   bool result = false ;
   int i ;
   bool mmu_was, strict_was;

#if !defined(TARGET_NO_THREADS)
   emu_hold();
#endif
   /* video memory is replaced whole: nothing still on its way to it is wanted */
   rtt_watch_forget();

    /* A frontend that runs frames ahead loads a state after every frame,
     * and it is the state of a frame ago: what was made from the machine's
     * memory is kept through a load wherever the state has the same
     * memory. (All of it used to be thrown away and made again, each
     * time: what the two recompilers had compiled, every texture, the
     * memory cards read from their files.) dc_unserialize() sees to that
     * as it reads each memory: bm_LoadRam() for the SH4's code,
     * arm7_rec_same_code() for the sound processor's, vram_load() for the
     * textures.
     *
     * All of the SH4's goes when the load fails, since memory is then
     * neither one thing nor the other, and when the MMU is on in one of
     * the two and off in the other, or on in another way: code is
     * compiled for the way it is. */
    mmu_was = mmu_enabled();
    strict_was = mmu_strict;
#ifndef NO_MMU
    mmu_flush_table();
#endif

    result = dc_unserialize(&data_ptr, &total_size, size) ;
    if (result)
    {
       /* (where the machine's state ends in this state, of whichever version) */
       const size_t end = (size_t)((const u8 *)data_ptr - (const u8 *)data);
       if (end + LR_DISK_TRAILER_SIZE <= size)
          lr_disk_trailer_read((const u8 *)data + end);
    }

    mmu_set_state();
    /* (the Patch Manager's words for the options in force, whatever the
     * state was saved with: code the recompiler has to make again) */
    if (pdc_patch_manager_loaded() || !result || mmu_enabled() != mmu_was || mmu_strict != strict_was)
       sh4_cpu.ResetCache();
    dsp.dyndirty = true;
    sh4_sched_ffts();
    /* Recompute the derived video timing (Line_Cycles, scanline count) from
     * the restored PVR registers, but do NOT reset the beam position or
     * reschedule the vblank event: pvr_cur_scanline and the vblank_schid slot
     * were just restored from the savestate and must be preserved, otherwise
     * every load nudges SPG timing by up to one scanline and desyncs. */
    CalculateSync(false);
    /* (the samples held back at the end of the state's frame come with the
     * state, or are dropped by lr_state_before_v23() for an older one) */
    if (!result)
       ResetAudioBuffer();

    for ( i = 0 ; i < 4 ; i++)
    {
       vmu_screen_params[i].vmu_screen_needs_update = true ;
       lightgun_params[i].dirty = true ;
    }

#if !defined(TARGET_NO_THREADS)
    emu_release();
#endif

    return result ;
}

/* Cheats */
void retro_cheat_reset(void)
{
   /* Nothing to do here */
}
void retro_cheat_set(unsigned unused, bool unused1, const char* unused2)
{
   /* Nothing to do here */
}


/* Get info */
const char* retro_get_system_directory(void)
{
   const char* dir;
   environ_cb(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY, &dir);
   return dir ? dir : ".";
}

void retro_get_system_info(struct retro_system_info *info)
{
   info->library_name = "ParaLLEl DC";
#ifndef GIT_VERSION
#define GIT_VERSION ""
#endif
   info->library_version = "0.1" GIT_VERSION;
   info->valid_extensions = "chd|cdi|elf|cue|gdi|lst|bin|dat|zip|7z|rar|m3u";
   info->need_fullpath = true;
   info->block_extract = true;
}

/* The size rendered at - the Internal Resolution option's multiple of
 * 640x480, wider for widescreen - and what the frontend is told of
 * it. Worked out from the options each time: the size used to be widened
 * once, when the game was loaded, and put back to the plain one the next
 * time any option was read. */
static void set_geometry(struct retro_game_geometry *geometry, int *width, int *height)
{
   int maximum;

   int upscaler_width, upscaler_height;

   *width  = 640 * internal_scale;
   *height = 480 * internal_scale;
   if (wide_by_cheat)
      geometry->aspect_ratio = 16.0 / 9.0;
   else if (settings.rend.WideScreen)
   {
      /* (a third wider for 16:9, three quarters for 21:9, five thirds
       * for 32:9: the game's 4:3 in the middle) */
      *width                 = (int)floor(*width * (double)settings.rend.WideScreenNum
            / settings.rend.WideScreenDen + 0.5);
      geometry->aspect_ratio = 4.0 / 3.0 * settings.rend.WideScreenNum / settings.rend.WideScreenDen;
   }
   else
      geometry->aspect_ratio = 4.0 / 3.0;
   /* The frontend's temporal upscaler asks for the size to render at,
    * which is the picture's then; the aspect is the game's as ever, and
    * the upscaler's output is the frontend's viewport (rend/upscaler.h) */
   upscaler_render_size(&upscaler_width, &upscaler_height);
   if (upscaler_width > 0 && upscaler_height > 0)
   {
      *width  = upscaler_width;
      *height = upscaler_height;
   }
   if(naomi_cart_GetRotation() == 3)
      geometry->aspect_ratio = 1 / geometry->aspect_ratio;
   maximum               = *width > *height ? *width : *height;
   geometry->base_width  = *width;
   geometry->base_height = *height;
   geometry->max_width   = maximum;
   geometry->max_height  = maximum;
   if (rotate_screen)
      geometry->aspect_ratio = 1 / geometry->aspect_ratio;
}

static void take_pending_size(void)
{
   if (pending_width != 0)
   {
      screen_width  = pending_width;
      screen_height = pending_height;
      pending_width = 0;
   }
}

/* The Internal Resolution option, or widescreen, was changed while the game
 * runs. A size larger than any so far needs more room from the frontend,
 * and RetroArch makes it by starting its video driver again, which destroys
 * the context and makes another: the renderer comes back at the new size by
 * itself, with the picture it had (rend/last_picture.h). Any other size,
 * and any frontend that keeps its context, leaves the renderer to change
 * size where it is. */
static void apply_new_size(void)
{
   const unsigned resets = context_resets;
   const unsigned room   = g_av_info.geometry.max_width;
   struct retro_game_geometry geometry;

   resize_pending = false;
   /* The size stays the old one while the frontend destroys the context:
    * the picture is kept from it, at the size it was drawn. It is the new
    * one from where the frontend makes the next context. */
   set_geometry(&geometry, &pending_width, &pending_height);
   if (geometry.max_width <= room)
   {
      /* It fits in the room the frontend has already made - a smaller
       * size, or one as large as there has been: the frontend is told the
       * new size and makes nothing again. No video restart, no new
       * context, no textures to load again. */
      geometry.max_width  = room;
      geometry.max_height = room;
      g_av_info.geometry  = geometry;
      environ_cb(RETRO_ENVIRONMENT_SET_GEOMETRY, &g_av_info.geometry);
   }
   else
   {
      g_av_info.geometry = geometry;
      if (!environ_cb(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &g_av_info))
         environ_cb(RETRO_ENVIRONMENT_SET_GEOMETRY, &g_av_info.geometry);
   }
   if (context_resets != resets)
   {
      take_pending_size();
      return;
   }
   /* The same context: the renderer changes size where it is, and takes
    * its picture with it (Renderer::Resize()) - a game that draws part of
    * the screen has the rest from it. The picture stays on the graphics
    * card: with OpenGL it is scaled inside the frontend's buffer, with
    * Vulkan the image it is in is used as it is. */
#ifdef HAVE_VULKAN
   if (settings.pvr.rend == 4 || settings.pvr.rend == 5)
      lr_vk_set_window_size(pending_width, pending_height);
#endif
   rend_resize(pending_width, pending_height);
   take_pending_size();
}

void retro_get_system_av_info(struct retro_system_av_info *info)
{
   wide_by_cheat = cheats_reset();
   if (wide_by_cheat)
   {
		struct retro_message msg;
		msg.msg = "Widescreen cheat activated";
		msg.frames = 120;
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &msg);
   }
   set_geometry(&info->geometry, &screen_width, &screen_height);

   /* Report the actual emulated refresh rate, derived from the SPG timing the
    * scheduler runs on, so the frontend's frame pacing matches the rate frames
    * and audio are really produced at (~59.94 VGA/480i, ~59.83 240p NTSC,
    * 50.00 PAL 480i, higher for NAOMI) rather than a bucketed 60/59.94/50. */
   info->timing.fps = spg_get_refresh_rate();

   info->timing.sample_rate = 44100.0;

   /* Cache so retro_run can detect a later refresh-rate change and re-report it.
    * The frontend calls this once, before the game programs its real video mode
    * (the SPG is at reset defaults here), so without a dynamic update the
    * frontend would pace at the wrong rate for the whole session -- ~16% off for
    * a 50Hz PAL title, which accumulates as frame-time drift. */
   g_av_info    = *info;
   last_av_fps  = info->timing.fps;
   /* (a rate the last content was changing to is nothing to this one) */
   pending_av_fps       = 0.0;
   pending_av_fps_count = 0;
}

unsigned retro_get_region (void)
{
   /* A Dreamcast set (or made by its game) to broadcast PAL or PAL-N, the
    * 50 Hz standards. PAL-M is 60 Hz; "Default" is what the console's flash
    * has, and the arcade machines are 60 Hz. */
   if (settings.System == DC_PLATFORM_DREAMCAST
         && (settings.dreamcast.broadcast == 1 || settings.dreamcast.broadcast == 3))
      return RETRO_REGION_PAL;
   return RETRO_REGION_NTSC;
}

/* Controller */
void retro_set_controller_port_device(unsigned in_port, unsigned device)
{
	/* (the port is checked first: a frontend may ask for more ports than there are) */
	if (in_port < MAPLE_PORTS && lr_device_type[in_port] != (int)device)
	{
		devices_need_refresh = true;
		lr_device_type[in_port] = device;
		switch (device)
		{
			case RETRO_DEVICE_JOYPAD:
				maple_devices[in_port] = MDT_SegaController;
				break;
			case RETRO_DEVICE_TWINSTICK:
			case RETRO_DEVICE_TWINSTICK_SATURN:
				maple_devices[in_port] = MDT_TwinStick;
				break;
			case RETRO_DEVICE_ASCIISTICK:
				maple_devices[in_port] = MDT_AsciiStick;
				break;
			case RETRO_DEVICE_KEYBOARD:
				maple_devices[in_port] = MDT_Keyboard;
				break;
			case RETRO_DEVICE_MOUSE:
				maple_devices[in_port] = MDT_Mouse;
				break;
			case RETRO_DEVICE_LIGHTGUN:
			/* a touchscreen or a mouse pointing: a light gun to the game */
			case RETRO_DEVICE_POINTER:
				maple_devices[in_port] = MDT_LightGun;
				break;
			default:
				maple_devices[in_port] = MDT_None;
				break;
		}
	}
}

static void refresh_devices(bool first_startup)
{
   devices_need_refresh = false;
   set_input_descriptors();

   if (!first_startup)
   {
      if (settings.System == DC_PLATFORM_DREAMCAST)
         maple_ReconnectDevices();

      rumble_stop();
   }
   else
   {
      mcfg_DestroyDevices();
      mcfg_CreateDevices();
   }
}

/* API version (to detect version mismatch) */
unsigned retro_api_version(void)
{
   return RETRO_API_VERSION;
}

/* Reicast stuff */
/* The end of a frame - of a run, a retro_run's worth: at line 0, or where
 * the game renders or reads its pads after its vertical blank in
 * interrupt (hw/pvr/spg.cpp) - on whichever thread runs the machine. */
void os_DoEvents(void)
{
	/* Mark this frame a duplicate unless the guest actually produced new
	 * content this vblank. Without this every vblank is reported VALID, so
	 * 480i off-fields, sub-refresh-rate titles and static screens are all
	 * delivered as unique frames and the frontend's pacing/frame-time
	 * tracking breaks. */
	is_dupe = !rend_frame_produced();
	/* (the machine's time, for the rumble's durations) */
	lr_input_vblank();
#if !defined(TARGET_NO_THREADS)
	/* In threaded rendering this is the emulation thread; retro_run polls. */
	if (!settings.rend.ThreadedRendering)
#endif
	{
		/* An arcade machine that did not ask for its inputs this frame has
		 * them read all the same, before the next poll: every poll's mouse
		 * motion is counted, once. */
		if (settings.System != DC_PLATFORM_DREAMCAST)
		{
			UpdateInputStateArcade();
			arcade_input_read = false;
		}
		else if (mouse_ports != 0)
		{
			/* So has a Dreamcast's mouse the game did not ask this frame. (A
			 * port that has stopped being a mouse is forgotten.) */
			u32 port;
			for (port = 0; port < MAPLE_PORTS; port++)
				if (((mouse_ports & ~mouse_ports_read) >> port) & 1)
				{
					if (maple_devices[port] == MDT_Mouse)
						UpdateInputState(port);
					else
						mouse_ports &= ~(1 << port);
				}
			mouse_ports_read = 0;
		}
		/* (this frame's poll, if the game asked for nothing in it: the
		 * next frame's is made when it first does) */
		input_poll_once();
	}

	/* Always return control to retro_run here, once a frame. Previously
	 * this was gated on the Framerate option: in 'Normal' mode control
	 * returned only when a frame was presented, so a static screen with no
	 * rendering (e.g. disc loading) never yielded and dc_run() blocked,
	 * freezing retro_run and wrecking the frontend's A/V sync. There is a
	 * frame boundary whether or not the game rendered. */
	rend_end_render();
	dc_stop();
}


int msgboxf(const char* text, unsigned int type, ...)
{
   if (log_cb)
   {
      va_list args;
      char temp[2048];

      switch (type)
      {
         case MBX_ICONERROR:
            va_start(args, type);
            vsprintf(temp, text, args);
            va_end(args);
            strcat(temp, "\n");
            log_cb(RETRO_LOG_ERROR, temp);
            break;
         default:
            break;
      }
   }
   return 0;
}

void os_DebugBreak(void)
{
	ERROR_LOG(COMMON, "DEBUGBREAK!\n");
   /* exit(-1); */
#ifdef HAVE_LIBNX
   svcExitProcess();
#else
   __builtin_trap();
#endif
}
