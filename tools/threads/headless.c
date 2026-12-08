/* A libretro frontend with no screen: it loads a core, gives it an OpenGL
 * whose every function does nothing, runs some frames of a content file,
 * writes the sound to a file and prints a word of the machine's memory.
 *
 * It is here so that the test disc can be run where there is no display
 * and no RetroArch - above all a core built for another processor, under
 * qemu's user-mode emulation, which is the only way the ARM recompilers
 * get run on an x86-64 machine. Nothing is drawn, so what is checked is
 * what the disc's program says of itself (live_verdict, in live_prog.c)
 * and the sound (live_audio.py). See headless.sh.
 *
 *   headless CORE CONTENT FRAMES [key=value ...]
 *
 * key=value pairs are core options. The environment:
 *   HEADLESS_SOUND   file to write the sound to, as audio_tap.c does
 *   HEADLESS_PEEK    address in main memory (0x8c......) of a 32-bit word
 *                    to print after the last frame
 *   HEADLESS_GLES    set for a core built for OpenGL ES
 *   HEADLESS_STAGE   address of bench_prog.c's stage word: time its kernels
 *   HEADLESS_RESET   frame to press reset before
 *   HEADLESS_SWAP    frame to open the drive's lid before; it is shut 20 frames on
 *   HEADLESS_SAVE    frame to save a state before
 *   HEADLESS_LOAD    frame to load that state back before
 *   HEADLESS_DUMP    "frame:file": a state saved before that frame, written to the file
 *   HEADLESS_DUMP2   the same, for a second state at another frame
 *   HEADLESS_AHEAD   frame from which the frames are run as a frontend's
 *                    run-ahead of one frame runs them: the frame with its
 *                    sound thrown away, a state saved, the frame after it
 *                    for its sound, and the state loaded. The sound is then
 *                    that of the plain run less one frame's where this
 *                    began: whatever else differs is something a state does
 *                    not carry. (The verdict word and the stage word are
 *                    not looked at in such a run.) And each frame is
 *                    then run twice from what should be one state - heard,
 *                    from the machine as the frame before left it, and
 *                    unheard, from the state loaded - so the states after
 *                    the two are compared, byte for byte: a difference is
 *                    something a load does not put back, whether or not
 *                    it is ever heard, and the run ends badly. At the end,
 *                    the processor time a frame, a save, the frame after
 *                    it and a load each took is printed.
 *   HEADLESS_AHEAD_OTHER  a mask of the first pad's buttons: with HEADLESS_AHEAD,
 *                    the frame run for its sound and then thrown away has
 *                    presses of its own (those of the mask, held or not by
 *                    the frame's number) where the frame that is kept has
 *                    HEADLESS_PRESS's - a frontend's run-ahead whose hidden
 *                    frame had another pad than the frame shown after it.
 *                    The states after the two are then not compared: what
 *                    is checked is where the run ends (HEADLESS_UNTIL,
 *                    HEADLESS_PEEK, HEADLESS_HASH) against a plain run.
 *   HEADLESS_DRAWN   set: a line "drawn FRAME VERTICES" after each frame, the
 *                    vertices the core drew in it through glDrawArrays and
 *                    glDrawElements (headless_gl.py's library counts them;
 *                    none is printed with another)
 *   HEADLESS_POKE    "frame:address:value[,frame:address:value...]": 32-bit
 *                    words written to main memory before those frames
 *                    (data: a recompiler does not see code written so)
 *   HEADLESS_POKE_WHEN  "address:value:address2:value2[,...]": value2 written
 *                    to the word at address2, once, before the first frame
 *                    that finds the word at address to be value (up to 8)
 *   HEADLESS_DUMP_WHEN  "frame:address:value:mask:file": a state saved, once,
 *                    before the first frame from that one on that finds
 *                    the word of main memory at that address, under the
 *                    mask, to be that value; "state saved before frame N"
 *                    is printed
 *   HEADLESS_UNTIL   "address:value": the run ends after the frame that leaves
 *                    the word of main memory at that address at that value
 *                    (or after FRAMES); "until frame N" is printed
 *   HEADLESS_HASH    "address:bytes[,address:bytes...]": after the last frame,
 *                    "hash XXXXXXXX" of those ranges of main memory
 *   HEADLESS_UNDUMP  "frame:file": the state in that file loaded before that
 *                    frame. "state loaded" or "state refused" is printed,
 *                    and the run goes on either way.
 *   HEADLESS_OPTION  "frame:key=value[,key=value...]": core options changed before
 *                    that frame, as from the frontend's menu while the game runs.
 *                    Whatever size the core then tells the frontend is printed,
 *                    "size WxH".
 *   HEADLESS_OPTION2 the same, for a second change at another frame
 *   HEADLESS_PRESS   "frame:button[:frames][,frame:button[:frames]...]": the
 *                    first pad's button of that number (a
 *                    RETRO_DEVICE_ID_JOYPAD_ one: 14 is a cabinet's TEST
 *                    switch, 15 its SERVICE switch) held from that frame for
 *                    ten frames, or as many as are given. Up to 1024 of them.
 *   HEADLESS_LOG     "count:base:words:most": after each frame, the entries
 *                    of a log the game was made to keep (HEADLESS_POKE),
 *                    "log FRAME WORD...", a count at count, each entry so
 *                    many words from base, at most most; the count is put
 *                    back to 0
 *   HEADLESS_STICK   "frame:x:y[:frames][,...]": the first pad's left stick
 *                    (-32768 to 32767 each way) from that frame, ten frames
 *                    or as many as are given.
 *   HEADLESS_AHEAD_PRESS  the pad of the frame after of a HEADLESS_AHEAD
 *                    run (the one a frontend shows). "same": what
 *                    HEADLESS_PRESS has for that frame, a guess that turns
 *                    out right, so that the states compared are of one
 *                    frame with one pad. Or presses as HEADLESS_PRESS has
 *                    them, a guess that turns out wrong: the states are
 *                    then not compared, and what is looked at is what the
 *                    frames that are kept leave (HEADLESS_RAM). Without
 *                    it, the frame after has the pad of the frame before.
 *   HEADLESS_POKE    "frame:address:value[,...]": 32-bit words written to
 *                    main memory before that frame, after a state loaded
 *                    before it. The recompiler is not told: for data, or
 *                    for program that has not run yet in this process.
 *   HEADLESS_RAM     "frame:file[,...]": main memory written to the file
 *                    after that frame (in a HEADLESS_AHEAD run, after the
 *                    frame that is kept)
 *   HEADLESS_VRAM    the same for video memory, as its 64-bit area has it
 *   HEADLESS_WATCH   "address[,address...]": the 32-bit words there are
 *                    printed after every frame, "w FRAME WORD WORD..."
 *   HEADLESS_SETTLE  set: a state is saved after every frame and thrown
 *                    away, and "settled N of M" is printed at the end: how
 *                    many of the saves changed main memory (what a Patch
 *                    Manager title puts back before a state is saved)
 *   HEADLESS_VISIBLE an option's key: whether the core last said it is shown
 *                    is printed once the game is loaded ("loaded KEY 1") and
 *                    at the end ("visible KEY 1"): 0 hidden, -1 never said
 *   HEADLESS_SHOW    an option's key: what the core declares for it is printed,
 *                    "option DESCRIPTION; VALUE|VALUE...", each time it declares
 *                    its options (the plain list of them, which is the form a
 *                    frontend that answers no more than this one is given).
 *   HEADLESS_AV      set: what the core first tells of the picture, once the
 *                    game is loaded: "av WxH aspect A"
 *   HEADLESS_REGION  set: at the end, "region PAL" or "region NTSC", as
 *                    retro_get_region() says
 *
 * It has to be started with the do-nothing OpenGL library preloaded:
 * headless.sh does all of it.
 */
#define _GNU_SOURCE
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../../core/libretro-common/include/libretro.h"

static void *core;
static struct retro_hw_render_callback hw;
static int have_hw;
static FILE *sound;
static int sound_off;   /* the frame being run is one whose sound is not wanted: HEADLESS_AHEAD */
static char **options;
static int option_count;
static int gles;

#define SYM(ret, name, args) ret (*name) args = (ret (*) args)core_symbol(core, #name); \
   if (!name) { fprintf(stderr, "headless: no %s in the core\n", #name); return 1; }

/* ---- an OpenGL that does nothing ----
 *
 * The functions a core calls by name come from a library written by
 * headless_gl.py and loaded ahead of everything else (headless.sh); the
 * ones it asks the frontend for are looked up in the same library, and
 * anything that is not there does nothing and returns 0. */

static long gl_nothing(void) { return 0; }

#ifdef _WIN32
/* On Windows the library is an opengl32.dll put beside this program, which
 * the core's own imports find before the system's (under wine, with
 * WINEDLLOVERRIDES=opengl32=n). */
static void *core_open(const char *path)
{
   return (void *)LoadLibraryA(path);
}

static void *core_symbol(void *lib, const char *name)
{
   return (void *)GetProcAddress((HMODULE)lib, name);
}

static const char *core_error(void)
{
   static char text[64];
   snprintf(text, sizeof(text), "LoadLibrary failed, error %lu", (unsigned long)GetLastError());
   return text;
}

static retro_proc_address_t gl_proc(const char *name)
{
   HMODULE gl = GetModuleHandleA("opengl32.dll");
   void *fn = gl ? (void *)GetProcAddress(gl, name) : NULL;
   return fn ? (retro_proc_address_t)fn : (retro_proc_address_t)gl_nothing;
}
#else
static void *core_open(const char *path)
{
   return dlopen(path, RTLD_NOW | RTLD_GLOBAL);
}

static void *core_symbol(void *lib, const char *name)
{
   return dlsym(lib, name);
}

static const char *core_error(void)
{
   return dlerror();
}

static retro_proc_address_t gl_proc(const char *name)
{
   void *fn = dlsym(RTLD_DEFAULT, name);
   return fn ? (retro_proc_address_t)fn : (retro_proc_address_t)gl_nothing;
}
#endif

static uintptr_t gl_framebuffer(void) { return 0; }

/* ---- the frontend ---- */

static void log_line(enum retro_log_level level, const char *fmt, ...)
{
   va_list ap;
   (void)level;
   va_start(ap, fmt);
   vfprintf(stderr, fmt, ap);
   va_end(ap);
}

/* The core's disc tray, for HEADLESS_SWAP */
static struct retro_disk_control_callback disk;
static int have_disk;

static char changed_text[2][512];    /* HEADLESS_OPTION and HEADLESS_OPTION2, from their frames on */
static const char *changed_options[16];
static int changed_count;
static int option_changed;

static void change_options(const char *name, int which, int frame)
{
   const char *env = getenv(name);
   char *next;

   if (!env || frame != atoi(env) || !strchr(env, ':'))
      return;
   snprintf(changed_text[which], sizeof(changed_text[which]), "%s", strchr(env, ':') + 1);
   for (next = changed_text[which]; next && changed_count < 16; )
   {
      changed_options[changed_count++] = next;
      next = strchr(next, ',');
      if (next)
         *next++ = '\0';
   }
   option_changed = 1;
}
static unsigned told_width, told_height;
/* HEADLESS_SKIP=n: the core is asked for video on every n-th frame only,
 * as a frontend's fast-forward frameskip asks, and the frames it hands
 * over are counted */
static int run_frame, skip_every;
static unsigned frames_shown;

/* HEADLESS_VISIBLE's option: -1 until the core says, then 0 or 1 */
static int option_shown = -1;

static bool environment(unsigned cmd, void *data)
{
   switch (cmd)
   {
      case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
         ((struct retro_log_callback *)data)->log = log_line;
         return true;
      case RETRO_ENVIRONMENT_GET_CAN_DUPE:
         *(bool *)data = true;
         return true;
      case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
         return true;
      case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
      case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
         *(const char **)data = getenv("HEADLESS_DIR") ? getenv("HEADLESS_DIR") : "/tmp";
         return true;
      case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:
         *(unsigned *)data = gles ? RETRO_HW_CONTEXT_OPENGLES3 : RETRO_HW_CONTEXT_OPENGL_CORE;
         return true;
      case RETRO_ENVIRONMENT_SET_HW_RENDER:
      {
         struct retro_hw_render_callback *cb = (struct retro_hw_render_callback *)data;
         if (cb->context_type == RETRO_HW_CONTEXT_VULKAN)
            return false;
         cb->get_current_framebuffer = gl_framebuffer;
         cb->get_proc_address = gl_proc;
         hw = *cb;
         have_hw = 1;
         return true;
      }
      case RETRO_ENVIRONMENT_GET_VARIABLE:
      {
         struct retro_variable *var = (struct retro_variable *)data;
         size_t len = strlen(var->key);
         int i;
         /* (the latest change of an option is the one in force) */
         for (i = changed_count - 1; i >= 0; i--)
            if (!strncmp(changed_options[i], var->key, len) && changed_options[i][len] == '=')
            {
               var->value = changed_options[i] + len + 1;
               return true;
            }
         for (i = 0; i < option_count; i++)
            if (!strncmp(options[i], var->key, len) && options[i][len] == '=')
            {
               var->value = options[i] + len + 1;
               return true;
            }
         var->value = NULL;
         return false;
      }
      case RETRO_ENVIRONMENT_SET_VARIABLES:
      {
         /* HEADLESS_SHOW: the option of that key, as the core declares it */
         const struct retro_variable *var = (const struct retro_variable *)data;
         const char *show = getenv("HEADLESS_SHOW");
         for (; show && var && var->key; var++)
            if (!strcmp(var->key, show))
               printf("option %s\n", var->value);
         return true;
      }
      case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY:
      {
         /* HEADLESS_VISIBLE: whether the option of that key is shown, as
          * the core last said (printed at the end) */
         const struct retro_core_option_display *d = (const struct retro_core_option_display *)data;
         const char *key = getenv("HEADLESS_VISIBLE");
         if (key && d && d->key && !strcmp(d->key, key))
            option_shown = d->visible ? 1 : 0;
         return true;
      }
      case RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE:
         disk = *(const struct retro_disk_control_callback *)data;
         have_disk = 1;
         return true;
      case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
         if (skip_every <= 0)
            return false;
         if (data)
            *(int *)data = RETRO_AV_ENABLE_AUDIO
               | ((run_frame % skip_every) ? 0 : RETRO_AV_ENABLE_VIDEO);
         return true;
      case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
         *(bool *)data = option_changed != 0;
         option_changed = 0;
         return true;
      case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
         told_width  = ((const struct retro_system_av_info *)data)->geometry.base_width;
         told_height = ((const struct retro_system_av_info *)data)->geometry.base_height;
         return true;
      case RETRO_ENVIRONMENT_SET_GEOMETRY:
         told_width  = ((const struct retro_game_geometry *)data)->base_width;
         told_height = ((const struct retro_game_geometry *)data)->base_height;
         return true;
      default:
         return false;
   }
}

static void video_refresh(const void *data, unsigned width, unsigned height, size_t pitch)
{
   (void)width; (void)height; (void)pitch;
   if (data)
      frames_shown++;
}

static void audio_sample(int16_t left, int16_t right)
{
   int16_t frame[2];
   frame[0] = left;
   frame[1] = right;
   if (sound && !sound_off)
      fwrite(frame, sizeof(frame), 1, sound);
}

static size_t audio_sample_batch(const int16_t *data, size_t frames)
{
   if (sound && !sound_off)
      fwrite(data, 2 * sizeof(int16_t), frames, sound);
   return frames;
}

static void input_poll(void) { }

/* HEADLESS_PRESS: what is held, and when */
static struct { int from, button, frames; } presses[1024];
static int press_count;
static int frame_now;
static int other_presses;   /* HEADLESS_AHEAD_OTHER, while the frame thrown away runs */

/* HEADLESS_AHEAD_PRESS: the same for the frame after of a run ahead */
static struct { int from, button, frames; } guesses[1024];
static int guess_count;
static int guessing;

static void presses_read(const char *spec, int guess)
{
   while (spec && *spec && (guess ? guess_count : press_count) < 1024)
   {
      int from = 0, button = 0, frames = 10;
      if (sscanf(spec, "%d:%d:%d", &from, &button, &frames) >= 2)
      {
         if (guess)
         {
            guesses[guess_count].from   = from;
            guesses[guess_count].button = button;
            guesses[guess_count].frames = frames;
            guess_count++;
         }
         else
         {
            presses[press_count].from   = from;
            presses[press_count].button = button;
            presses[press_count].frames = frames;
            press_count++;
         }
      }
      spec = strchr(spec, ',');
      if (spec)
         spec++;
   }
}

/* HEADLESS_STICK: the first pad's left stick, "frame:x:y[:frames][,...]"
 * (x and y -32768 to 32767), held from that frame for as many frames
 * (ten if not given) */
static int16_t stick_at(int frame, int axis)
{
   const char *spec = getenv("HEADLESS_STICK");
   while (spec && *spec)
   {
      long from, x, y, frames = 10;
      char *end;
      from = strtol(spec, &end, 10);
      if (*end != ':')
         break;
      x = strtol(end + 1, &end, 10);
      if (*end != ':')
         break;
      y = strtol(end + 1, &end, 10);
      if (*end == ':')
         frames = strtol(end + 1, &end, 10);
      if (frame >= from && frame < from + frames)
         return (int16_t)(axis ? y : x);
      spec = strchr(end, ',');
      if (spec)
         spec++;
   }
   return 0;
}

static int16_t input_state(unsigned port, unsigned device, unsigned index, unsigned id)
{
   int16_t held = 0;
   int i;

   if (port == 0 && device == RETRO_DEVICE_ANALOG && index == RETRO_DEVICE_INDEX_ANALOG_LEFT && id < 2)
      return stick_at(frame_now, (int)id);
   if (port != 0 || device != RETRO_DEVICE_JOYPAD)
      return 0;
   if (guessing == 2)
   {
      for (i = 0; i < press_count; i++)
         if (frame_now + 1 >= presses[i].from && frame_now + 1 < presses[i].from + presses[i].frames)
            held |= (int16_t)(1 << presses[i].button);
   }
   else if (guessing)
   {
      for (i = 0; i < guess_count; i++)
         if (frame_now >= guesses[i].from && frame_now < guesses[i].from + guesses[i].frames)
            held |= (int16_t)(1 << guesses[i].button);
   }
   else
      for (i = 0; i < press_count; i++)
         if (frame_now >= presses[i].from && frame_now < presses[i].from + presses[i].frames)
            held |= (int16_t)(1 << presses[i].button);
   if (other_presses)
      held = (int16_t)((((unsigned)frame_now * 2654435761u) >> 13) & (unsigned)other_presses);
   if (id == RETRO_DEVICE_ID_JOYPAD_MASK)
      return held;
   return id < 16 ? (held >> id) & 1 : 0;
}

/* HEADLESS_POKE, before a frame */
static void pokes_make(int frame, uint8_t *ram, size_t size)
{
   const char *e = getenv("HEADLESS_POKE");

   while (ram && e && *e)
   {
      char *end;
      const long at = strtol(e, &end, 0);
      const char *next = strchr(e, ',');

      if (*end == ':')
      {
         const unsigned long addr = strtoul(end + 1, &end, 0);
         const uint32_t word = *end == ':' ? (uint32_t)strtoul(end + 1, NULL, 0) : 0;

         if (at == frame && (addr & (size - 1)) + 4 <= size)
            memcpy(ram + (addr & (size - 1)), &word, 4);
      }
      e = next ? next + 1 : NULL;
   }
}

/* the core's, for what follows (main() finds them) */
static void *(*core_memory_data)(unsigned);
static size_t (*core_memory_size)(unsigned);
static size_t (*core_serialize_size)(void);
static bool (*core_serialize)(void *, size_t);

/* "frame:file[,...]" (HEADLESS_RAM, HEADLESS_VRAM): the memory written to
 * the file after that frame */
static void dump_at(const char *e, int frame, const uint8_t *mem, size_t size)
{
   while (mem && e && *e)
   {
      const char *colon = strchr(e, ':');
      const char *next = strchr(e, ',');

      if (colon && atoi(e) == frame)
      {
         char path[1024];
         size_t len = next ? (size_t)(next - colon - 1) : strlen(colon + 1);
         FILE *out;

         if (len >= sizeof(path))
            len = sizeof(path) - 1;
         memcpy(path, colon + 1, len);
         path[len] = 0;
         out = fopen(path, "wb");
         if (out)
         {
            fwrite(mem, 1, size, out);
            fclose(out);
         }
      }
      e = next ? next + 1 : NULL;
   }
}

/* HEADLESS_DRAWN, HEADLESS_RAM, HEADLESS_VRAM and HEADLESS_WATCH, after a frame */
static void ram_tell(int frame, const uint8_t *ram, size_t size)
{
   if (getenv("HEADLESS_DRAWN"))
   {
      static const unsigned long *drawn;
      static unsigned long drawn_last;

      if (!drawn)
         drawn = (const unsigned long *)dlsym(RTLD_DEFAULT, "headless_gl_drawn");
      if (drawn)
      {
         printf("drawn %d %lu\n", frame, *drawn - drawn_last);
         drawn_last = *drawn;
      }
   }
   const char *e;

   dump_at(getenv("HEADLESS_RAM"), frame, ram, size);
   if (getenv("HEADLESS_VRAM") && core_memory_data)
      dump_at(getenv("HEADLESS_VRAM"), frame,
            (const uint8_t *)core_memory_data(RETRO_MEMORY_VIDEO_RAM),
            core_memory_size(RETRO_MEMORY_VIDEO_RAM));
   /* HEADLESS_LOG: a log the game was made to keep (by HEADLESS_POKE):
    * a count of entries, each of some words, printed and the count put
    * back to 0 */
   e = getenv("HEADLESS_LOG");
   if (ram && e)
   {
      unsigned long count_at = 0, base = 0, words = 0, most = 0, n, i, k;
      char *end;

      count_at = strtoul(e, &end, 0);
      if (*end == ':')
         base = strtoul(end + 1, &end, 0);
      if (*end == ':')
         words = strtoul(end + 1, &end, 0);
      if (*end == ':')
         most = strtoul(end + 1, &end, 0);
      if (words && (count_at & (size - 1)) + 4 <= size
            && (base & (size - 1)) + most * words * 4 <= size)
      {
         uint32_t c;

         memcpy(&c, ram + (count_at & (size - 1)), 4);
         n = c < most ? c : most;
         for (i = 0; i < n; i++)
         {
            printf("log %d", frame);
            for (k = 0; k < words; k++)
            {
               uint32_t w;
               memcpy(&w, ram + (base & (size - 1)) + (i * words + k) * 4, 4);
               printf(" %08x", (unsigned)w);
            }
            printf("\n");
         }
         c = 0;
         memcpy((uint8_t *)ram + (count_at & (size - 1)), &c, 4);
      }
   }
   e = getenv("HEADLESS_WATCH");
   if (ram && e)
   {
      printf("w %d", frame);
      while (e && *e)
      {
         char *end;
         const unsigned long addr = strtoul(e, &end, 0);
         uint32_t word = 0;

         if ((addr & (size - 1)) + 4 <= size)
            memcpy(&word, ram + (addr & (size - 1)), 4);
         printf(" %08x", (unsigned)word);
         e = *end == ',' ? end + 1 : NULL;
      }
      printf("\n");
   }
}


/* Main memory, for HEADLESS_POKE, HEADLESS_DUMP_WHEN, HEADLESS_UNTIL and
 * HEADLESS_HASH: the word at an address of the machine's (0x8c......),
 * or NULL */
static uint8_t *memory_word(unsigned long address, size_t bytes)
{
   uint8_t *ram = (uint8_t *)core_memory_data(RETRO_MEMORY_SYSTEM_RAM);
   size_t size = core_memory_size(RETRO_MEMORY_SYSTEM_RAM);

   if (!ram || size < bytes || (address & (size - 1)) + bytes > size)
      return NULL;
   return ram + (address & (size - 1));
}

/* HEADLESS_POKE: the words of this frame */
static void pokes(int frame)
{
   const char *spec = getenv("HEADLESS_POKE");

   while (spec && *spec)
   {
      int at = 0;
      unsigned long address = 0, value = 0;
      uint8_t *word;

      if (sscanf(spec, "%d:%li:%li", &at, (long *)&address, (long *)&value) == 3
            && at == frame && (word = memory_word(address, 4)) != NULL)
      {
         uint32_t v = (uint32_t)value;
         memcpy(word, &v, 4);
      }
      spec = strchr(spec, ',');
      if (spec)
         spec++;
   }
}

/* HEADLESS_POKE_WHEN: those whose word is what they wait for */
static void pokes_when(void)
{
   static int done[8];
   const char *spec = getenv("HEADLESS_POKE_WHEN");
   int n;

   for (n = 0; spec && *spec && n < 8; n++)
   {
      unsigned long address = 0, value = 0, address2 = 0, value2 = 0;
      uint8_t *word, *word2;
      uint32_t v;

      if (!done[n] && sscanf(spec, "%li:%li:%li:%li", (long *)&address, (long *)&value,
            (long *)&address2, (long *)&value2) == 4
            && (word = memory_word(address, 4)) != NULL
            && (word2 = memory_word(address2, 4)) != NULL)
      {
         memcpy(&v, word, 4);
         if (v == (uint32_t)value)
         {
            v = (uint32_t)value2;
            memcpy(word2, &v, 4);
            done[n] = 1;
         }
      }
      spec = strchr(spec, ',');
      if (spec)
         spec++;
   }
}

/* HEADLESS_DUMP_WHEN: its state, once the word is what it waits for */
static void dump_when(int frame)
{
   static int done;
   const char *spec = getenv("HEADLESS_DUMP_WHEN");
   unsigned long address = 0, value = 0, mask = 0;
   int used = 0, from = 0;
   uint8_t *word;
   uint32_t v;

   if (done || !spec || sscanf(spec, "%d:%li:%li:%li:%n", &from, (long *)&address,
         (long *)&value, (long *)&mask, &used) < 4 || !used || frame < from
         || !(word = memory_word(address, 4)))
      return;
   memcpy(&v, word, 4);
   if ((v & (uint32_t)mask) != (uint32_t)value)
      return;
   {
      size_t dump_size = core_serialize_size();
      void *dump = malloc(dump_size);
      FILE *out = fopen(spec + used, "wb");

      if (dump && out && core_serialize(dump, dump_size))
      {
         fwrite(dump, 1, dump_size, out);
         printf("state saved before frame %d\n", frame);
      }
      if (out)
         fclose(out);
      free(dump);
   }
   done = 1;
}

/* HEADLESS_UNTIL: whether the run is over */
static int until(int frame)
{
   const char *spec = getenv("HEADLESS_UNTIL");
   unsigned long address = 0, value = 0;
   uint8_t *word;
   uint32_t v;

   if (!spec || sscanf(spec, "%li:%li", (long *)&address, (long *)&value) != 2
         || !(word = memory_word(address, 4)))
      return 0;
   memcpy(&v, word, 4);
   if (v != (uint32_t)value)
      return 0;
   printf("until frame %d\n", frame);
   return 1;
}

int main(int argc, char **argv)
{
   struct retro_game_info game;
   int frames, i;

   if (argc < 4)
   {
      fprintf(stderr, "usage: %s CORE CONTENT FRAMES [key=value ...]\n", argv[0]);
      return 2;
   }
   options = argv + 4;
   option_count = argc - 4;
   frames = atoi(argv[3]);
   gles = getenv("HEADLESS_GLES") != NULL;
   skip_every = getenv("HEADLESS_SKIP") ? atoi(getenv("HEADLESS_SKIP")) : 0;

   core = core_open(argv[1]);
   if (!core)
   {
      fprintf(stderr, "headless: %s\n", core_error());
      return 1;
   }
   {
      SYM(void, retro_set_environment, (retro_environment_t))
      SYM(void, retro_set_video_refresh, (retro_video_refresh_t))
      SYM(void, retro_set_audio_sample, (retro_audio_sample_t))
      SYM(void, retro_set_audio_sample_batch, (retro_audio_sample_batch_t))
      SYM(void, retro_set_input_poll, (retro_input_poll_t))
      SYM(void, retro_set_input_state, (retro_input_state_t))
      SYM(void, retro_init, (void))
      SYM(bool, retro_load_game, (const struct retro_game_info *))
      SYM(void, retro_get_system_av_info, (struct retro_system_av_info *))
      SYM(void, retro_run, (void))
      SYM(void, retro_reset, (void))
      SYM(size_t, retro_serialize_size, (void))
      SYM(bool, retro_serialize, (void *, size_t))
      SYM(bool, retro_unserialize, (const void *, size_t))
      SYM(void *, retro_get_memory_data, (unsigned))
      SYM(size_t, retro_get_memory_size, (unsigned))
      SYM(unsigned, retro_get_region, (void))

      core_memory_data    = retro_get_memory_data;
      core_memory_size    = retro_get_memory_size;
      core_serialize_size = retro_serialize_size;
      core_serialize      = retro_serialize;
      if (getenv("HEADLESS_SOUND"))
         sound = fopen(getenv("HEADLESS_SOUND"), "wb");

      retro_set_environment(environment);
      retro_set_video_refresh(video_refresh);
      retro_set_audio_sample(audio_sample);
      retro_set_audio_sample_batch(audio_sample_batch);
      retro_set_input_poll(input_poll);
      retro_set_input_state(input_state);
      retro_init();

      memset(&game, 0, sizeof(game));
      game.path = argv[2];
      if (!retro_load_game(&game))
      {
         fprintf(stderr, "headless: the core would not load %s\n", argv[2]);
         return 1;
      }
      /* (as the core left it when the game was loaded: before a context
       * is made or a frame run, which not every frontend does next) */
      if (getenv("HEADLESS_VISIBLE"))
         printf("loaded %s %d\n", getenv("HEADLESS_VISIBLE"), option_shown);
      /* As every frontend does once the game is loaded: the core works out
       * its size here, and which of its cheats the game has. */
      {
         struct retro_system_av_info av_info;
         memset(&av_info, 0, sizeof(av_info));
         retro_get_system_av_info(&av_info);
         if (getenv("HEADLESS_AV"))
            printf("av %ux%u aspect %.4f\n", av_info.geometry.base_width,
                  av_info.geometry.base_height, av_info.geometry.aspect_ratio);
      }
      if (have_hw && hw.context_reset)
         hw.context_reset();

      {
         /* HEADLESS_STAGE: a word the program counts its stages in, as
          * bench_prog.c does. Each change is reported with the processor
          * time used so far; at 0x600DBE4C the run is over and the words
          * after it are printed. */
         unsigned long stage_at = getenv("HEADLESS_STAGE")
            ? strtoul(getenv("HEADLESS_STAGE"), NULL, 0) : 0;
         uint32_t last = 0, word = 0;
         int reset_at = getenv("HEADLESS_RESET") ? atoi(getenv("HEADLESS_RESET")) : -1;
         presses_read(getenv("HEADLESS_PRESS"), 0);
         const int guess_same = getenv("HEADLESS_AHEAD_PRESS") && !strcmp(getenv("HEADLESS_AHEAD_PRESS"), "same");
         const int guess_wrong = getenv("HEADLESS_AHEAD_PRESS") && !guess_same;
         if (guess_wrong)
            presses_read(getenv("HEADLESS_AHEAD_PRESS"), 1);
         int swap_at = getenv("HEADLESS_SWAP") ? atoi(getenv("HEADLESS_SWAP")) : -1;
         int save_at = getenv("HEADLESS_SAVE") ? atoi(getenv("HEADLESS_SAVE")) : -1;
         int load_at = getenv("HEADLESS_LOAD") ? atoi(getenv("HEADLESS_LOAD")) : -1;
         int ahead_at = getenv("HEADLESS_AHEAD") ? atoi(getenv("HEADLESS_AHEAD")) : -1;
         void *ahead_state = NULL;
         size_t ahead_room = 0;
         /* the machine after the frame that was heard, which is the frame
          * run again next from the state loaded */
         unsigned char *ahead_heard = NULL;
         int ahead_wrong = 0;
         /* processor time spent, in turn: on the frame, on saving the state,
          * on the frame after it, on loading the state */
         clock_t ahead_spent[4] = { 0, 0, 0, 0 };
         int ahead_count = 0;
         void *state = NULL;
         size_t state_size = 0;
         clock_t t0 = clock();
         const int settle = getenv("HEADLESS_SETTLE") != NULL;
         void *settle_state = NULL;
         uint8_t *settle_ram = NULL;
         size_t settle_room = 0;
         int settled = 0, settles = 0;

         for (i = 0; i < frames; i++)
         {
            uint8_t *ram;
            size_t size;

            frame_now = i;
            pokes(i);
            pokes_when();
            dump_when(i);

            if (i == reset_at)
               retro_reset();
            if (i == save_at)
            {
               state_size = retro_serialize_size();
               state = malloc(state_size);
               if (!state || !retro_serialize(state, state_size))
               {
                  fprintf(stderr, "the state could not be saved\n");
                  return 1;
               }
            }
            if (i == load_at && state && !retro_unserialize(state, state_size))
            {
               fprintf(stderr, "the state could not be loaded\n");
               return 1;
            }
            change_options("HEADLESS_OPTION", 0, i);
            change_options("HEADLESS_OPTION2", 1, i);
            {
               static const char *const dumps[2] = { "HEADLESS_DUMP", "HEADLESS_DUMP2" };
               int d;
               for (d = 0; d < 2; d++)
               {
                  const char *at = getenv(dumps[d]);
                  if (at && i == atoi(at) && strchr(at, ':'))
                  {
                     size_t dump_size = retro_serialize_size();
                     void *dump = malloc(dump_size);
                     FILE *out = fopen(strchr(at, ':') + 1, "wb");

                     if (dump && out && retro_serialize(dump, dump_size))
                        fwrite(dump, 1, dump_size, out);
                     if (out)
                        fclose(out);
                     free(dump);
                  }
               }
            }
            if (getenv("HEADLESS_UNDUMP") && i == atoi(getenv("HEADLESS_UNDUMP")) && strchr(getenv("HEADLESS_UNDUMP"), ':'))
            {
               FILE *in = fopen(strchr(getenv("HEADLESS_UNDUMP"), ':') + 1, "rb");
               long in_size = 0;
               void *in_state = NULL;

               if (in && !fseek(in, 0, SEEK_END) && (in_size = ftell(in)) > 0
                     && !fseek(in, 0, SEEK_SET) && (in_state = malloc(in_size))
                     && fread(in_state, 1, in_size, in) == (size_t)in_size)
                  printf(retro_unserialize(in_state, in_size) ? "state loaded\n" : "state refused\n");
               else
                  fprintf(stderr, "the state's file could not be read\n");
               if (in)
                  fclose(in);
               free(in_state);
            }
            /* the lid opened, and shut again on the same disc 20 frames later */
            if (have_disk && i == swap_at)
               disk.set_eject_state(true);
            if (have_disk && swap_at >= 0 && i == swap_at + 20)
               disk.set_eject_state(false);
            run_frame = i;
            ram = (uint8_t *)retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
            size = retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM);
            pokes_make(i, ram, size);
            if (ahead_at >= 0 && i >= ahead_at)
            {
               size_t ahead_size;

               /* The frame itself, unheard; a state of the machine after
                * it; the frame after it, heard; and back to the state. */
               clock_t t1 = clock(), t2;

               sound_off = 1;
               retro_run();
               sound_off = 0;
               ram_tell(i, (const uint8_t *)retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM),
                     retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM));
               t2 = clock(); ahead_spent[0] += t2 - t1; t1 = t2;
               ahead_size = retro_serialize_size();
               if (ahead_size > ahead_room)
               {
                  /* (the size a frontend is told first has to do for good) */
                  if (ahead_state)
                  {
                     fprintf(stderr, "a state grew from %lu to %lu bytes\n",
                           (unsigned long)ahead_room, (unsigned long)ahead_size);
                     return 1;
                  }
                  ahead_state = calloc(1, ahead_size);
                  ahead_heard = calloc(1, ahead_size);
                  ahead_room = ahead_size;
               }
               if (!ahead_state || !ahead_heard || !retro_serialize(ahead_state, ahead_room))
               {
                  fprintf(stderr, "the state could not be saved (frame %d)\n", i);
                  return 1;
               }
               t2 = clock(); ahead_spent[1] += t2 - t1;
               if (ahead_count && !guess_wrong && !getenv("HEADLESS_AHEAD_OTHER")
                     && memcmp(ahead_state, ahead_heard, ahead_room) != 0)
               {
                  if (!ahead_wrong++)
                  {
                     size_t at = 0, n = 0, k;

                     for (k = ahead_room; k-- > 0; )
                        if (((unsigned char *)ahead_state)[k] != ahead_heard[k])
                        {
                           at = k;
                           n++;
                        }
                     fprintf(stderr, "frame %d from the state loaded is not the frame it was: "
                           "%lu bytes of the state after it differ, the first at %lu\n",
                           i, (unsigned long)n, (unsigned long)at);
                  }
               }
               t1 = clock();
               guessing = guess_same ? 2 : guess_wrong;
               if (getenv("HEADLESS_AHEAD_OTHER"))
               {
                  other_presses = (int)strtol(getenv("HEADLESS_AHEAD_OTHER"), NULL, 0);
                  frame_now     = i + 1;
               }
               retro_run();
               other_presses = 0;
               guessing = 0;
               t2 = clock(); ahead_spent[2] += t2 - t1;
               if (!retro_serialize(ahead_heard, ahead_room))
               {
                  fprintf(stderr, "the state could not be saved (frame %d)\n", i);
                  return 1;
               }
               t1 = clock();
               if (!retro_unserialize(ahead_state, ahead_room))
               {
                  fprintf(stderr, "the state could not be loaded (frame %d)\n", i);
                  return 1;
               }
               ahead_spent[3] += clock() - t1;
               ahead_count++;
               if (until(i))
                  break;
               continue;
            }
            retro_run();
            if (until(i))
               break;
            ram = (uint8_t *)retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
            size = retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM);
            if (settle && ram)
            {
               const size_t room = retro_serialize_size();

               if (room > settle_room)
               {
                  free(settle_state);
                  settle_state = malloc(room);
                  settle_room  = room;
               }
               if (!settle_ram)
                  settle_ram = (uint8_t *)malloc(size);
               if (settle_state && settle_ram)
               {
                  memcpy(settle_ram, ram, size);
                  if (retro_serialize(settle_state, settle_room))
                  {
                     settles++;
                     if (memcmp(settle_ram, ram, size) != 0)
                        settled++;
                  }
               }
            }
            ram_tell(i, ram, size);
            if (!stage_at)
               continue;
            if (!ram || size < 64)
               continue;
            memcpy(&word, ram + (stage_at & (size - 1)), 4);
            if (word == last)
               continue;
            last = word;
            printf("stage %08x frame %d cpu %.3f\n", (unsigned)word, i,
                  (double)(clock() - t0) / CLOCKS_PER_SEC);
            if (word == 0x600DBE4C)
            {
               int k;
               for (k = 1; k <= 13; k++)
               {
                  memcpy(&word, ram + ((stage_at + 4 * k) & (size - 1)), 4);
                  printf("result %d = %08x\n", k, (unsigned)word);
               }
               break;
            }
         }
         if (settle)
            printf("settled %d of %d\n", settled, settles);
         if (ahead_count)
            printf("ahead: %d frames; ms each: frame %.2f, state saved %.2f, frame after it %.2f, state loaded %.2f\n",
                  ahead_count,
                  1000.0 * ahead_spent[0] / CLOCKS_PER_SEC / ahead_count,
                  1000.0 * ahead_spent[1] / CLOCKS_PER_SEC / ahead_count,
                  1000.0 * ahead_spent[2] / CLOCKS_PER_SEC / ahead_count,
                  1000.0 * ahead_spent[3] / CLOCKS_PER_SEC / ahead_count);
         if (ahead_wrong)
         {
            fprintf(stderr, "%d of %d frames run from the state loaded were not the frames they had been\n",
                  ahead_wrong, ahead_count);
            return 1;
         }
      }

      if (sound)
         fclose(sound);
      if (getenv("HEADLESS_HASH"))
      {
         const char *spec = getenv("HEADLESS_HASH");
         uint32_t hash = 2166136261u;

         while (spec && *spec)
         {
            unsigned long address = 0, bytes = 0, k;
            uint8_t *from;

            if (sscanf(spec, "%li:%li", (long *)&address, (long *)&bytes) == 2
                  && (from = memory_word(address, bytes)) != NULL)
               for (k = 0; k < bytes; k++)
                  hash = (hash ^ from[k]) * 16777619u;
            spec = strchr(spec, ',');
            if (spec)
               spec++;
         }
         printf("hash %08x\n", (unsigned)hash);
      }
      if (getenv("HEADLESS_PEEK"))
      {
         unsigned long addr = strtoul(getenv("HEADLESS_PEEK"), NULL, 0);
         uint8_t *ram = (uint8_t *)retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
         size_t size = retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM);
         uint32_t word;
         if (!ram || (addr & (size - 1)) + 4 > size)
         {
            fprintf(stderr, "headless: no main memory to look at\n");
            return 1;
         }
         memcpy(&word, ram + (addr & (size - 1)), 4);
         if (told_width != 0)
            printf("size %ux%u\n", told_width, told_height);
         if (skip_every > 0)
            printf("shown %u\n", frames_shown);
         printf("peek %08lx = %08x\n", addr, (unsigned)word);
      }
      if (getenv("HEADLESS_VISIBLE"))
         printf("visible %s %d\n", getenv("HEADLESS_VISIBLE"), option_shown);
      /* HEADLESS_REGION: the broadcast standard the core says the machine has now */
      if (getenv("HEADLESS_REGION"))
         printf("region %s\n", retro_get_region() == RETRO_REGION_PAL ? "PAL" : "NTSC");
      fflush(stdout);
      /* No retro_deinit: the test is over, and a core's shutdown under an
       * OpenGL that does nothing is not what is being tested. */
      _exit(0);
   }
}
