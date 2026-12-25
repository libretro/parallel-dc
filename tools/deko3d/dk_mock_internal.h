/* SPDX-License-Identifier: GPL-2.0-or-later */
/* What the two halves of the deko3d mock share (mock.h). */

#ifndef DEKO3D_MOCK_INTERNAL_H
#define DEKO3D_MOCK_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <deko3d.h>

#include "dk_mock.h"

#define MOCK_BLOCKS 1024

/* What the opaque structs begin with */
enum
{
   MOCK_LAYOUT  = 0x594C4B44,
   MOCK_IMAGE   = 0x4D494B44,
   MOCK_TEXTURE = 0x58544B44,
   MOCK_SAMPLER = 0x53534B44,
   MOCK_SHADER  = 0x48534B45,
   MOCK_FENCE   = 0x4E464B44
};

/* message: mock_error's arguments, in brackets of their own */
#define MOCK_CHECK(ok, message) do { if (!(ok)) mock_error message; } while (0)

struct tag_DkDevice
{
   DkDeviceMaker maker;
   unsigned      objects;
};

struct tag_DkMemBlock
{
   DkDevice dev;
   uint32_t size;
   uint32_t flags;
   uint64_t address;
   uint8_t *gpu;     /* memory */
   uint8_t *cached;  /* as the CPU sees it, for cached blocks */
   uint8_t *line;    /* as the CPU's cache last had it from memory */
};

/* Any image's layout, and the image once it has an address */
struct mock_image
{
   uint32_t magic;
   uint32_t type;
   uint32_t format;
   uint32_t flags;
   uint32_t w, h, layers, levels;
   uint32_t layer_size;
   uint32_t align;
   uint64_t size;
   uint64_t address;
};

struct mock_view
{
   struct mock_image image;
   uint32_t          level;
   uint32_t          layer;
};

struct mock_level
{
   uint32_t w, h, pitch, rows, offset;
};

struct mock_format
{
   unsigned bytes;  /* a block */
   unsigned block;  /* texels it is wide */
   int      target;
   int      depth;
};

struct mock_texture_desc
{
   uint32_t magic;
   uint32_t w;
   uint64_t address;
   uint16_t h;
   uint16_t layers;
   uint16_t swizzle;
   uint8_t  levels;
   uint8_t  type;
   uint8_t  format;
   uint8_t  pad[7];
};

struct mock_sampler_desc
{
   uint32_t magic;
   float    lod_min, lod_max, bias;
   uint8_t  min, mag, mip, wrap[2];
   uint8_t  pad[11];
};

struct mock_shader
{
   uint32_t magic;
   uint32_t code_size;
   uint64_t address;
   uint32_t program[24];
};

struct mock_fence
{
   uint32_t magic;
   bool     flushed;
   DkQueue  queue;
   uint64_t value;
};

struct mock_copy
{
   struct mock_view src;
   struct mock_view dst;
   DkImageRect      src_rect;
   DkImageRect      dst_rect;
   DkCopyBuf        buffer;
};

/* (those from MOCK_RASTERIZER to MOCK_COPY_TO_BUFFER in the order of
 * struct_words: dk_mock_api.c) */
enum mock_op
{
   MOCK_BARRIER, MOCK_SHADERS, MOCK_UNIFORM, MOCK_TEXTURES, MOCK_IMAGE_SET, MOCK_SAMPLER_SET, MOCK_TARGETS,
   MOCK_STRIDE, MOCK_VERTICES, MOCK_INDICES, MOCK_DRAW, MOCK_DRAW_INDEXED, MOCK_PUSH,
   MOCK_RASTERIZER, MOCK_COLOR, MOCK_WRITE, MOCK_BLEND, MOCK_DEPTH, MOCK_ATTRIBUTES, MOCK_VIEWPORT,
   MOCK_SCISSOR, MOCK_CLEAR_COLOR, MOCK_CLEAR_DEPTH, MOCK_BLEND_CONST, MOCK_STENCIL,
   MOCK_COPY_TO_IMAGE, MOCK_COPY_TO_BUFFER
};

struct mock_cmd
{
   enum mock_op op;
   uint32_t     a, b, c;
   int32_t      d;
   uint32_t     data;     /* offset in the list's data */
   uint64_t     address;
};

struct mock_list
{
   struct mock_list *next;
   struct mock_cmd  *cmds;
   uint32_t          n, cap;
   uint8_t          *data;
   uint32_t          data_size, data_cap;
   bool              pending;
   bool              draws;     /* mock_draws() */
   bool              orphan;    /* its command buffer has let go of it */
   uint8_t          *from, *to; /* the command memory it is in */
};

struct tag_DkCmdBuf
{
   DkCmdBufMaker     maker;
   struct mock_list *lists;
   struct mock_list *cur;
   uint8_t          *mem;
   uint32_t          room, whole;
};

struct mock_gfx;

struct tag_DkQueue
{
   DkDevice         dev;
   struct mock_gfx *gfx;
   bool             unflushed;
};

struct mock_job
{
   struct mock_job  *next;
   DkQueue           queue;
   struct mock_list *list;
   uint64_t          fence;
   bool              kicked;
};

struct mock_state
{
   DkMemBlock       blocks[MOCK_BLOCKS];
   DkMemBlock       last_block;  /* the last one looked into */
   uint64_t         next_address;
   uint64_t         memory, most_memory;
   struct mock_job *jobs;
   unsigned         pending;
   uint64_t         fence_next, fence_done;
   unsigned         errors;
   unsigned         blocks_made;
   bool             no_draws;
   unsigned long    num_lists, num_draws, num_triangles, num_pixels, num_clears, num_copies;
   unsigned long    num_barriers[3], num_waits;
};

extern struct mock_state mock;

/* What was last done with an image, by the count of the barriers that end
 * it, as in the queue's state: 0 for never */
struct mock_use
{
   uint64_t address;
   uint32_t drawn;        /* fragments */
   uint32_t drawn_idle;   /* idle */
   uint32_t sampled;      /* fragments */
   uint32_t sampled_idle; /* idle */
   uint32_t copied_to;    /* full */
   uint32_t copied_from;  /* full */
   uint32_t written;      /* the image cache's invalidations */
};

#define MOCK_USES 8192
#define MOCK_DESCRIPTORS 16384

/* A queue's state: what is bound stays so from one list to the next */
struct mock_gfx
{
   struct mock_shader  shaders[2];
   DkBufExtents        uniforms[2][16];
   uint32_t            textures[2][DK_NUM_TEXTURE_BINDINGS];
   uint64_t            image_set, sampler_set;
   uint32_t            num_images, num_samplers;
   struct mock_view    color, depth;
   uint32_t            has_color, has_depth;
   DkRasterizerState   rasterizer;
   DkColorState        color_state;
   DkColorWriteState   write;
   DkBlendState        blend;
   DkDepthStencilState depth_state;
   DkVtxAttribState    attributes[16];
   uint32_t            stride;
   uint64_t            vertices, indices;
   uint32_t            vertices_size;
   DkViewport          viewport;
   DkScissor           scissor;
   float               blend_const[4];
   uint32_t            stencil_ref, stencil_write, stencil_read;
   uint64_t            samples;
   bool                draws;
   /* barriers so far */
   uint32_t            frag, idle, full, inval, desc_inval;
   /* the image descriptors as the GPU's cache of them has them */
   uint8_t             desc[MOCK_DESCRIPTORS][32];
   uint32_t            desc_at[MOCK_DESCRIPTORS];
   struct mock_use     uses[MOCK_USES];
};

void mock_error(const char *fmt, ...)
#ifdef __GNUC__
      __attribute__((format(printf, 1, 2)))
#endif
      ;
void mock_run_all(void);
/* GPU memory, or NULL where a block does not hold all of it */
uint8_t *mock_memory(uint64_t address, uint64_t size);
struct mock_format mock_format(uint32_t format);
void mock_level(const struct mock_image *im, uint32_t level, struct mock_level *out);
const struct mock_image *mock_view_image(DkImageView const *view, struct mock_view *out);
/* New images are where others were: what was done with those is over */
void mock_forget_image(uint64_t address, uint64_t size);

struct mock_gfx *mock_gfx_create(void);
void mock_gfx_destroy(struct mock_gfx *g);
void mock_run_list(struct mock_gfx *g, const struct mock_list *list);

#endif
