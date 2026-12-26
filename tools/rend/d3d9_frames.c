/* A libretro frontend that gives the core a Direct3D 9 device (as
 * RetroArch's d3d9 driver does: retro_hw_render_interface_d3d9, a device of
 * its own on a hidden window) and checksums every frame the core hands
 * over, "frame N WxH SUM" a line, as tools/gl/gl_frames.c does with
 * GLF_EVERY - so that two builds' runs can be compared frame for frame
 * (tools/rend/d3d_same.sh). The last frame is written out as vk_hdr.c
 * writes its pictures. Built with mingw-w64 and run under wine.
 *
 *   d3d9_frames.exe CORE.dll CONTENT OUT.raw FRAMES [key=value ...]
 *
 * key=value pairs are core options; D3D9F_DIR is the system/save directory
 * (the current one by default). Between two frames the shaders' constants
 * are left as a frontend that draws leaves them (D3D9F_CLEAN=1: not).
 *
 * D3D9F_KEEP=file: every frame is kept there; D3D9F_AGAINST=file: each is
 * compared with those a run before kept, and how far from them they are is
 * said at the end: "against: N frames, P pixels differ, by D at most".
 *
 * D3D9F_SMOOTH=1: flat shading asked for is smooth shading, so that two
 * shader models' runs can be compared: wine's has flat colours with shader
 * model 2 and not with 3.
 *
 * D3D9F_SM2=1: the device is one of shader model 2 (tools/rend/d3d9_models.sh).
 * It says so in its capabilities, and what such a card has not is a fault:
 * shaders of another model or of more than ps_2_0 takes, constants past the
 * last, float targets and depth buffers, a texture larger than the largest,
 * or one of any size repeated or with levels, a copy from a texture. D3D9F_SM2=bare: nor has it
 * indexes of 32 bits, dynamic textures, or a blend of its own for the alpha,
 * and a draw is two triangles at most. D3D9F_SM2=1.4: shader model 1, which
 * the core refuses. Calling the frontend's compiler is a fault with any
 * device: the core's shaders are bytecode. The faults are counted at the
 * end, "faults: N", and fail the run. C89. */
#include <windows.h>
#include <d3d9.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <libretro.h>
#include <libretro_d3d9.h>

#define VKH_MAGIC 0x52484b56u
#define VKH_RGBA8 37u

static char *opt_keys[64], *opt_vals[64];
static int nopts;
static char dir[MAX_PATH] = ".";
static struct retro_hw_render_callback hw;
static int have_hw;

static IDirect3DDevice9 *device;
static IDirect3DTexture9 *frame;   /* the last one handed over, a reference of ours */
static struct retro_hw_render_interface_d3d9 iface;
static CRITICAL_SECTION device_lock;   /* (recursive, as the interface's) */
static int frontend_used = 1;
static unsigned frame_no, frame_w, frame_h;
static unsigned char *pixels;          /* the last frame, BGRA */
static size_t pixels_size;

static void log_cb(enum retro_log_level level, const char *fmt, ...)
{
   va_list ap;
   if (level < RETRO_LOG_WARN && !getenv("D3D9F_VERBOSE"))
      return;
   va_start(ap, fmt);
   vfprintf(stderr, fmt, ap);
   va_end(ap);
}

static unsigned faults;
static void fault(const char *what)
{
   if (faults++ < 20)
      fprintf(stderr, "fault: %s\n", what);
}

/* The compiler handed over, which nothing is to call */
static HRESULT WINAPI no_compile(const void *source, SIZE_T size, const char *name, const void *defines, void *include,
      const char *entry, const char *target, UINT flags1, UINT flags2, void **code, void **errors)
{
   (void)source; (void)size; (void)name; (void)defines; (void)include; (void)entry; (void)target; (void)flags1; (void)flags2;
   if (code)
      *code = NULL;
   if (errors)
      *errors = NULL;
   fault("the compiler called");
   return E_FAIL;
}

/* ---- A device of shader model 2: this one, its calls by way of these ---- */

#define SM2_TEXTURE 2048
/* (room for the calls after them that only the driver knows of) */
static struct { struct IDirect3DDevice9Vtbl own; void *more[64]; } sm2_calls;
static struct { struct IDirect3D9Vtbl own; void *more[64]; } sm2_d3d_calls;
static const struct IDirect3DDevice9Vtbl *sm2_real;
static const struct IDirect3D9Vtbl *sm2_real_d3d;
static int sm2_bare, sm2_old;
static unsigned sm2_draws, sm2_shaders;
static struct { DWORD u, v; int odd, levels; } sm2_stage[3];

static int sm2_odd(UINT w, UINT h) { return (w & (w - 1)) != 0 || (h & (h - 1)) != 0; }

static HRESULT WINAPI sm2_caps(IDirect3DDevice9 *d, D3DCAPS9 *c)
{
   HRESULT hr = sm2_real->GetDeviceCaps(d, c);
   c->VertexShaderVersion = sm2_old ? D3DVS_VERSION(1, 1) : D3DVS_VERSION(2, 0);
   c->PixelShaderVersion  = sm2_old ? D3DPS_VERSION(1, 4) : D3DPS_VERSION(2, 0);
   memset(&c->VS20Caps, 0, sizeof(c->VS20Caps));
   memset(&c->PS20Caps, 0, sizeof(c->PS20Caps));
   c->PS20Caps.NumTemps            = 12;
   c->PS20Caps.NumInstructionSlots = 96;
   c->MaxVertexShader30InstructionSlots = c->MaxPixelShader30InstructionSlots = 0;
   c->NumSimultaneousRTs   = 1;
   c->TextureCaps         |= D3DPTEXTURECAPS_POW2 | D3DPTEXTURECAPS_NONPOW2CONDITIONAL;
   c->DevCaps2             = 0;
   c->DeclTypes            = 0;
   c->MaxVertexShaderConst = 256;
   c->MaxVertexIndex       = sm2_bare ? 0xffff : 0xffffff;
   c->MaxPrimitiveCount    = sm2_bare ? 2 : 0xfffff;
   c->MaxTextureWidth      = c->MaxTextureHeight = SM2_TEXTURE;
   if (sm2_bare)
   {
      c->Caps2             &= ~(DWORD)D3DCAPS2_DYNAMICTEXTURES;
      c->PrimitiveMiscCaps &= ~(DWORD)D3DPMISCCAPS_SEPARATEALPHABLEND;
   }
   return hr;
}

static void sm2_shader(const DWORD *t, int pixel)
{
   unsigned arithmetic = 0, textures = 0;
   sm2_shaders++;
   if (*t != (pixel ? 0xffff0200u : 0xfffe0200u))
      fault("a shader of another model");
   for (t++; *t != 0x0000ffffu; t += 1 + ((*t >> 24) & 15))
   {
      const unsigned op = *t & 0xffffu;
      if (op == 0xfffeu)
         t += (*t >> 16) & 0x7fffu;
      else if (op == 65 || op == 66)
         textures++;
      else if (op != 31 && op != 81)
         arithmetic += op == 18 || op == 36 ? 2 : op == 32 ? 3 : op == 37 ? 8 : 1;
   }
   if (arithmetic > (pixel ? 64u : 256u) || textures > 32)
      fault("a shader of too many instructions");
}

static HRESULT WINAPI sm2_create_vs(IDirect3DDevice9 *d, const DWORD *t, IDirect3DVertexShader9 **s)
{
   sm2_shader(t, 0);
   return sm2_real->CreateVertexShader(d, t, s);
}

static HRESULT WINAPI sm2_create_ps(IDirect3DDevice9 *d, const DWORD *t, IDirect3DPixelShader9 **s)
{
   sm2_shader(t, 1);
   return sm2_real->CreatePixelShader(d, t, s);
}

static HRESULT WINAPI sm2_ps_constants(IDirect3DDevice9 *d, UINT first, const float *v, UINT n)
{
   if (first + n > 32)
      fault("a pixel shader's constant past the last");
   return sm2_real->SetPixelShaderConstantF(d, first, v, n);
}

static HRESULT WINAPI sm2_target(IDirect3DDevice9 *d, DWORD i, IDirect3DSurface9 *s)
{
   if (i != 0)
      fault("a second render target");
   return sm2_real->SetRenderTarget(d, i, s);
}

static HRESULT WINAPI sm2_create_texture(IDirect3DDevice9 *d, UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT f,
      D3DPOOL pool_of, IDirect3DTexture9 **t, HANDLE *shared)
{
   if (w > SM2_TEXTURE || h > SM2_TEXTURE)
      return D3DERR_INVALIDCALL;
   if (sm2_odd(w, h) && levels != 1)
      fault("a texture of any size with levels");
   if (sm2_bare && (usage & D3DUSAGE_DYNAMIC))
      fault("a dynamic texture");
   if (f >= D3DFMT_R16F && f <= D3DFMT_A32B32G32R32F)
      fault("a float texture");
   return sm2_real->CreateTexture(d, w, h, levels, usage, f, pool_of, t, shared);
}

static HRESULT WINAPI sm2_stretch(IDirect3DDevice9 *d, IDirect3DSurface9 *from, const RECT *fr, IDirect3DSurface9 *to,
      const RECT *tr, D3DTEXTUREFILTERTYPE f)
{
   fault("a copy from a texture");
   return sm2_real->StretchRect(d, from, fr, to, tr, f);
}

static HRESULT WINAPI sm2_create_depth(IDirect3DDevice9 *d, UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE m, DWORD q,
      BOOL discard, IDirect3DSurface9 **s, HANDLE *shared)
{
   if (w > SM2_TEXTURE || h > SM2_TEXTURE)
      return D3DERR_INVALIDCALL;
   if (f != D3DFMT_D24S8)
      fault("a depth buffer it lacks");
   return sm2_real->CreateDepthStencilSurface(d, w, h, f, m, q, discard, s, shared);
}

static HRESULT WINAPI sm2_create_indexes(IDirect3DDevice9 *d, UINT n, DWORD usage, D3DFORMAT f, D3DPOOL pool_of,
      IDirect3DIndexBuffer9 **b, HANDLE *shared)
{
   if (sm2_bare && f != D3DFMT_INDEX16)
      fault("indexes of 32 bits");
   return sm2_real->CreateIndexBuffer(d, n, usage, f, pool_of, b, shared);
}

static HRESULT WINAPI sm2_set_texture(IDirect3DDevice9 *d, DWORD stage, IDirect3DBaseTexture9 *t)
{
   D3DSURFACE_DESC desc;
   if (stage < 3)
      sm2_stage[stage].odd = t && SUCCEEDED(IDirect3DTexture9_GetLevelDesc((IDirect3DTexture9*)t, 0, &desc))
         && sm2_odd(desc.Width, desc.Height);
   return sm2_real->SetTexture(d, stage, t);
}

static HRESULT WINAPI sm2_set_sampler(IDirect3DDevice9 *d, DWORD stage, D3DSAMPLERSTATETYPE s, DWORD v)
{
   if (stage < 3 && s == D3DSAMP_ADDRESSU)
      sm2_stage[stage].u = v;
   if (stage < 3 && s == D3DSAMP_ADDRESSV)
      sm2_stage[stage].v = v;
   return sm2_real->SetSamplerState(d, stage, s, v);
}

static HRESULT WINAPI sm2_draw(IDirect3DDevice9 *d, D3DPRIMITIVETYPE t, UINT first, UINT n)
{
   sm2_draws++;
   return sm2_real->DrawPrimitive(d, t, first, n);
}

static HRESULT WINAPI sm2_draw_indexed(IDirect3DDevice9 *d, D3DPRIMITIVETYPE t, INT base, UINT least, UINT vertices, UINT first,
      UINT n)
{
   sm2_draws++;
   if (n > (sm2_bare ? 2u : 0xfffffu))
      fault("a draw of too many triangles");
   if (sm2_bare && least + vertices > 0x10000)
      fault("a vertex past an index of 16 bits");
   if (sm2_stage[0].odd && (sm2_stage[0].u != D3DTADDRESS_CLAMP || sm2_stage[0].v != D3DTADDRESS_CLAMP))
      fault("a texture of any size repeated");
   return sm2_real->DrawIndexedPrimitive(d, t, base, least, vertices, first, n);
}

static HRESULT WINAPI sm2_format(IDirect3D9 *d, UINT a, D3DDEVTYPE type, D3DFORMAT mode, DWORD usage, D3DRESOURCETYPE r, D3DFORMAT f)
{
   if (f == D3DFMT_D24FS8 || (f >= D3DFMT_R16F && f <= D3DFMT_A32B32G32R32F))
      return D3DERR_NOTAVAILABLE;
   return sm2_real_d3d->CheckDeviceFormat(d, a, type, mode, usage, r, f);
}

static HRESULT WINAPI smooth_state(IDirect3DDevice9 *d, D3DRENDERSTATETYPE state, DWORD value)
{
   return sm2_real->SetRenderState(d, state, state == D3DRS_SHADEMODE ? (DWORD)D3DSHADE_GOURAUD : value);
}

static void sm2_wrap(IDirect3D9 *d3d)
{
   const char *how = getenv("D3D9F_SM2");
   sm2_real = device->lpVtbl;
   memcpy(&sm2_calls, sm2_real, sizeof(sm2_calls));
   if (getenv("D3D9F_SMOOTH"))
   {
      sm2_calls.own.SetRenderState = smooth_state;
      device->lpVtbl = &sm2_calls.own;
   }
   if (!how)
      return;
   sm2_bare = !strcmp(how, "bare");
   sm2_old  = !strcmp(how, "1.4");
   sm2_calls.own.GetDeviceCaps             = sm2_caps;
   sm2_calls.own.CreateVertexShader        = sm2_create_vs;
   sm2_calls.own.CreatePixelShader         = sm2_create_ps;
   sm2_calls.own.SetPixelShaderConstantF   = sm2_ps_constants;
   sm2_calls.own.SetRenderTarget           = sm2_target;
   sm2_calls.own.CreateTexture             = sm2_create_texture;
   sm2_calls.own.StretchRect               = sm2_stretch;
   sm2_calls.own.CreateDepthStencilSurface = sm2_create_depth;
   sm2_calls.own.CreateIndexBuffer         = sm2_create_indexes;
   sm2_calls.own.SetTexture                = sm2_set_texture;
   sm2_calls.own.SetSamplerState           = sm2_set_sampler;
   sm2_calls.own.DrawPrimitive             = sm2_draw;
   sm2_calls.own.DrawIndexedPrimitive      = sm2_draw_indexed;
   device->lpVtbl = &sm2_calls.own;
   sm2_real_d3d = d3d->lpVtbl;
   memcpy(&sm2_d3d_calls, sm2_real_d3d, sizeof(sm2_d3d_calls));
   sm2_d3d_calls.own.CheckDeviceFormat = sm2_format;
   d3d->lpVtbl = &sm2_d3d_calls.own;
}

/* ---- The frames kept, and compared with ---- */

static FILE *kept, *against;
static unsigned long against_frames, against_pixels;
static int against_most;

static void compare_frame(unsigned w, unsigned h)
{
   const size_t size = (size_t)w * h * 4;
   unsigned header[3];
   unsigned char *other;
   size_t i;
   int c;
   header[0] = frame_no;
   header[1] = w;
   header[2] = h;
   if (kept)
   {
      fwrite(header, sizeof(header), 1, kept);
      fwrite(pixels, size, 1, kept);
   }
   if (!against)
      return;
   other = (unsigned char*)malloc(size);
   if (!other || fread(header, sizeof(header), 1, against) != 1 || header[0] != frame_no || header[1] != w || header[2] != h
         || fread(other, size, 1, against) != 1)
   {
      fault("not the frames there were");
      free(other);
      return;
   }
   against_frames++;
   for (i = 0; i < size; i += 4)
   {
      int most = 0;
      for (c = 0; c < 3; c++)
      {
         const int by = abs((int)pixels[i + c] - (int)other[i + c]);
         if (by > most)
            most = by;
      }
      if (most > 0)
         against_pixels++;
      if (most > against_most)
         against_most = most;
   }
   free(other);
}

static bool lock_context(void *handle)
{
   bool used;
   (void)handle;
   EnterCriticalSection(&device_lock);
   used = frontend_used != 0;
   frontend_used = 0;
   return used;
}

static void unlock_context(void *handle)
{
   (void)handle;
   LeaveCriticalSection(&device_lock);
}

static void set_texture(void *handle, LPDIRECT3DTEXTURE9 texture)
{
   (void)handle;
   if (texture)
      IDirect3DTexture9_AddRef(texture);
   if (frame)
      IDirect3DTexture9_Release(frame);
   frame = texture;
}

static unsigned get_sync_index(void *handle) { (void)handle; return 0; }
static unsigned get_sync_index_mask(void *handle) { (void)handle; return 1; }
static void wait_sync_index(void *handle) { (void)handle; }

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
      case RETRO_ENVIRONMENT_GET_CORE_ASSETS_DIRECTORY:
         *(const char**)data = dir;
         return true;
      case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
         return *(const enum retro_pixel_format*)data == RETRO_PIXEL_FORMAT_XRGB8888
               || *(const enum retro_pixel_format*)data == RETRO_PIXEL_FORMAT_RGB565;
      case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
      case RETRO_ENVIRONMENT_SET_VARIABLES:
         return true;
      case RETRO_ENVIRONMENT_GET_CAN_DUPE:
         *(bool*)data = true;
         return true;
      case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
         *(bool*)data = false;
         return true;
      case RETRO_ENVIRONMENT_GET_VARIABLE:
      {
         struct retro_variable *var = (struct retro_variable*)data;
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
         *(unsigned*)data = RETRO_HW_CONTEXT_D3D9;
         return true;
      case RETRO_ENVIRONMENT_SET_HW_RENDER:
      {
         const struct retro_hw_render_callback *cb = (const struct retro_hw_render_callback*)data;
         if (cb->context_type != RETRO_HW_CONTEXT_D3D9)
            return false;
         hw = *cb;
         have_hw = 1;
         return true;
      }
      case RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE:
         *(const struct retro_hw_render_interface**)data = (const struct retro_hw_render_interface*)&iface;
         return true;
      default:
         return false;
   }
}

/* The frame handed over, read back: its rows to pixels, and its sum */
static void video_cb(const void *d, unsigned w, unsigned h, size_t p)
{
   IDirect3DSurface9 *level = NULL, *copy = NULL;
   D3DSURFACE_DESC desc;
   D3DLOCKED_RECT rect;
   unsigned y, x, sum = 2166136261u;
   float left[32][4];
   (void)p;
   frame_no++;
   EnterCriticalSection(&device_lock);
   frontend_used = 1;
   /* (the constants of its own shaders, as a frontend that draws leaves them) */
   if (!getenv("D3D9F_CLEAN"))
   {
      for (y = 0; y < 32; y++)
         for (x = 0; x < 4; x++)
            left[y][x] = 640.f;
      IDirect3DDevice9_SetPixelShaderConstantF(device, 0, &left[0][0], 32);
      IDirect3DDevice9_SetVertexShaderConstantF(device, 0, &left[0][0], 32);
   }
   if (d != RETRO_HW_FRAME_BUFFER_VALID || frame == NULL)
   {
      LeaveCriticalSection(&device_lock);
      return;
   }
   if (SUCCEEDED(IDirect3DTexture9_GetSurfaceLevel(frame, 0, &level))
         && SUCCEEDED(IDirect3DSurface9_GetDesc(level, &desc))
         && SUCCEEDED(IDirect3DDevice9_CreateOffscreenPlainSurface(device, desc.Width, desc.Height,
               desc.Format, D3DPOOL_SYSTEMMEM, &copy, NULL))
         && SUCCEEDED(IDirect3DDevice9_GetRenderTargetData(device, level, copy))
         && SUCCEEDED(IDirect3DSurface9_LockRect(copy, &rect, NULL, D3DLOCK_READONLY)))
   {
      /* (the picture is the top left w x h of the texture) */
      if (w > desc.Width)
         w = desc.Width;
      if (h > desc.Height)
         h = desc.Height;
      if ((size_t)w * h * 4 > pixels_size)
      {
         free(pixels);
         pixels_size = (size_t)w * h * 4;
         pixels = (unsigned char*)malloc(pixels_size);
      }
      for (y = 0; y < h && pixels; y++)
      {
         const unsigned char *row = (const unsigned char*)rect.pBits + (size_t)y * rect.Pitch;
         memcpy(pixels + (size_t)y * w * 4, row, (size_t)w * 4);
         /* (the colour only: what is in the unused byte is no one's) */
         for (x = 0; x < w * 4; x++)
            if ((x & 3) != 3)
               sum = (sum ^ row[x]) * 16777619u;
      }
      IDirect3DSurface9_UnlockRect(copy);
      frame_w = w;
      frame_h = h;
      printf("frame %u %ux%u %08x\n", frame_no, w, h, sum);
      if (pixels)
         compare_frame(w, h);
   }
   else
      printf("frame %u: not read back\n", frame_no);
   if (copy)
      IDirect3DSurface9_Release(copy);
   if (level)
      IDirect3DSurface9_Release(level);
   LeaveCriticalSection(&device_lock);
}

static void audio_cb(int16_t l, int16_t r) { (void)l; (void)r; }
static size_t audio_batch_cb(const int16_t *d, size_t f) { (void)d; return f; }
static void input_poll_cb(void) { }
static int16_t input_state_cb(unsigned p, unsigned d, unsigned i, unsigned id) { (void)p; (void)d; (void)i; (void)id; return 0; }

static int write_raw(const char *path)
{
   unsigned int header[4];
   unsigned y, x;
   unsigned char *line;
   FILE *f = fopen(path, "wb");
   if (!f || !pixels)
      return 0;
   header[0] = VKH_MAGIC;
   header[1] = VKH_RGBA8;
   header[2] = frame_w;
   header[3] = frame_h;
   fwrite(header, sizeof(header), 1, f);
   line = (unsigned char*)malloc((size_t)frame_w * 4);
   for (y = 0; y < frame_h && line; y++)
   {
      memcpy(line, pixels + (size_t)y * frame_w * 4, (size_t)frame_w * 4);
      for (x = 0; x < frame_w; x++)
      {
         unsigned char t = line[x * 4];
         line[x * 4] = line[x * 4 + 2];
         line[x * 4 + 2] = t;
         line[x * 4 + 3] = 255;
      }
      fwrite(line, 1, (size_t)frame_w * 4, f);
   }
   free(line);
   fclose(f);
   return 1;
}

typedef void (*set_env_t)(retro_environment_t);
typedef void (*set_video_t)(retro_video_refresh_t);
typedef void (*set_audio_t)(retro_audio_sample_t);
typedef void (*set_audio_batch_t)(retro_audio_sample_batch_t);
typedef void (*set_poll_t)(retro_input_poll_t);
typedef void (*set_state_t)(retro_input_state_t);
typedef void (*init_t)(void);
typedef bool (*load_game_t)(const struct retro_game_info*);
typedef void (*run_t)(void);
typedef void (*deinit_t)(void);
typedef void (*unload_t)(void);

int main(int argc, char **argv)
{
   HMODULE core;
   WNDCLASSA wc;
   HWND window;
   IDirect3D9 *d3d;
   D3DPRESENT_PARAMETERS pp;
   struct retro_game_info game;
   unsigned frames, n;
   int i;
   set_env_t retro_set_environment;
   set_video_t retro_set_video_refresh;
   set_audio_t retro_set_audio_sample;
   set_audio_batch_t retro_set_audio_sample_batch;
   set_poll_t retro_set_input_poll;
   set_state_t retro_set_input_state;
   init_t retro_init;
   load_game_t retro_load_game;
   run_t retro_run;
   unload_t retro_unload_game;
   deinit_t retro_deinit;

   if (argc < 5)
   {
      fprintf(stderr, "usage: d3d9_frames core.dll content out.raw frames [key=value ...]\n");
      return 2;
   }
   if (getenv("D3D9F_DIR"))
      strncpy(dir, getenv("D3D9F_DIR"), sizeof(dir) - 1);
   frames = (unsigned)atoi(argv[4]);
   for (i = 5; i < argc && nopts < 64; i++)
   {
      char *eq = strchr(argv[i], '=');
      if (!eq)
         continue;
      *eq = '\0';
      opt_keys[nopts] = argv[i];
      opt_vals[nopts++] = eq + 1;
   }
   setvbuf(stdout, NULL, _IOLBF, 0);
   InitializeCriticalSection(&device_lock);

   /* the device first, on a window no one sees, as the frontend has it before it loads the content */
   memset(&wc, 0, sizeof(wc));
   wc.lpfnWndProc = DefWindowProcA;
   wc.hInstance = GetModuleHandleA(NULL);
   wc.lpszClassName = "d3d9_frames";
   RegisterClassA(&wc);
   window = CreateWindowA("d3d9_frames", "d3d9_frames", WS_OVERLAPPEDWINDOW, 0, 0, 640, 480,
         NULL, NULL, wc.hInstance, NULL);
   d3d = Direct3DCreate9(D3D_SDK_VERSION);
   if (!window || !d3d)
   {
      fprintf(stderr, "d3d9_frames: no window or no Direct3D 9\n");
      return 2;
   }
   memset(&pp, 0, sizeof(pp));
   pp.Windowed = TRUE;
   pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
   pp.BackBufferFormat = D3DFMT_X8R8G8B8;
   pp.BackBufferWidth = 640;
   pp.BackBufferHeight = 480;
   pp.hDeviceWindow = window;
   if (FAILED(IDirect3D9_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, window,
         D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_MULTITHREADED | D3DCREATE_FPU_PRESERVE, &pp, &device)))
   {
      fprintf(stderr, "d3d9_frames: no Direct3D 9 device\n");
      return 2;
   }
   sm2_wrap(d3d);
   if (getenv("D3D9F_KEEP"))
      kept = fopen(getenv("D3D9F_KEEP"), "wb");
   if (getenv("D3D9F_AGAINST"))
      against = fopen(getenv("D3D9F_AGAINST"), "rb");
   iface.interface_type = RETRO_HW_RENDER_INTERFACE_D3D9;
   iface.interface_version = RETRO_HW_RENDER_INTERFACE_D3D9_VERSION;
   iface.handle = NULL;
   iface.device = device;
   iface.D3DCompile = (retro_d3d9_compile_t)(void (*)(void))no_compile;
   iface.lock_context = lock_context;
   iface.unlock_context = unlock_context;
   iface.set_texture = set_texture;
   iface.get_sync_index = get_sync_index;
   iface.get_sync_index_mask = get_sync_index_mask;
   iface.wait_sync_index = wait_sync_index;

   core = LoadLibraryA(argv[1]);
   if (!core)
   {
      fprintf(stderr, "d3d9_frames: cannot load %s\n", argv[1]);
      return 2;
   }
#define CORE_FN(type, name) name = (type)(void (*)(void))GetProcAddress(core, #name)
   CORE_FN(set_env_t, retro_set_environment);
   CORE_FN(set_video_t, retro_set_video_refresh);
   CORE_FN(set_audio_t, retro_set_audio_sample);
   CORE_FN(set_audio_batch_t, retro_set_audio_sample_batch);
   CORE_FN(set_poll_t, retro_set_input_poll);
   CORE_FN(set_state_t, retro_set_input_state);
   CORE_FN(init_t, retro_init);
   CORE_FN(load_game_t, retro_load_game);
   CORE_FN(run_t, retro_run);
   CORE_FN(unload_t, retro_unload_game);
   CORE_FN(deinit_t, retro_deinit);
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
      fprintf(stderr, "d3d9_frames: retro_load_game failed\n");
      return 1;
   }
   if (!have_hw)
   {
      fprintf(stderr, "d3d9_frames: the core did not ask for Direct3D 9\n");
      return 1;
   }
   hw.context_reset();
   for (n = 0; n < frames; n++)
      retro_run();
   if (!write_raw(argv[3]))
   {
      fprintf(stderr, "d3d9_frames: no picture was handed over\n");
      return 1;
   }
   hw.context_destroy();
   set_texture(NULL, NULL);
   retro_unload_game();
   retro_deinit();
   IDirect3DDevice9_Release(device);
   IDirect3D9_Release(d3d);
   if (kept)
      fclose(kept);
   if (against)
   {
      printf("against: %lu frames, %lu pixels differ, by %d at most\n", against_frames, against_pixels, against_most);
      fclose(against);
   }
   if (getenv("D3D9F_SM2"))
      printf("shader model 2: %u shaders, %u draws\n", sm2_shaders, sm2_draws);
   printf("faults: %u\n", faults);
   printf("d3d9_frames: %u frames, the last %ux%u\n", frames, frame_w, frame_h);
   fflush(stdout);
   /* (as the other frontends: no handler of the core's at exit) */
   ExitProcess(faults ? 1 : 0);
   return 0;
}
