/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A Maxwell shader run on the CPU, four threads at once as a quad of pixels
 * is, for tests of the deko3d backend's compiler: it reads the 64-bit words
 * the GPU would, by tables of its own (after envytools' envydis/gm107.c), so
 * that a wrong field shows as a wrong result, and checks the scheduling words
 * against the latencies and barriers each instruction needs. Covers what the
 * compiler writes and what uam, deko3d's own compiler, writes for the tests'
 * shaders. C89. */

#ifndef GM20B_H
#define GM20B_H

#include <stddef.h>
#include <stdint.h>

#define GM_LANES 4

struct gm_ins
{
   uint64_t w;
   uint32_t sched;
   int32_t  target;   /* an instruction's number, for a branch or push */
   int      op;       /* a row of the table in gm20b.c, -1 for unknown */
   int      reads[24]; /* registers: what it reads and writes, -1 ended */
   int      writes[8];
   int      preads[4];
   int      pwrites[2];
   int      cc_read;
   int      cc_write;
};

struct gm_shader
{
   struct gm_ins *ins;
   uint32_t       n;
};

/* A texture instruction, for all four threads */
struct gm_tex
{
   enum { GM_TEX_SAMPLE, GM_TEX_FETCH, GM_TEX_SIZE } kind;
   enum { GM_LOD_AUTO, GM_LOD_ZERO, GM_LOD_BIAS, GM_LOD_GIVEN } lod_mode;
   int      array;
   int      dims;
   uint32_t handle[GM_LANES];
   uint32_t layer[GM_LANES];
   uint32_t coord[GM_LANES][2];
   uint32_t lod[GM_LANES];
   int      offset[GM_LANES][2];
   uint32_t out[GM_LANES][4];
   unsigned mask;     /* the threads that run it */
};

struct gm_env
{
   void *ud;
   const uint8_t *cb[18];
   uint32_t cb_size[18];
   /* an attribute as IPA (mode 0 pass, 1 perspective: over w, 2 constant) or ALD reads it */
   uint32_t (*attr)(void *ud, unsigned lane, uint32_t addr, unsigned mode);
   void (*out)(void *ud, unsigned lane, uint32_t addr, uint32_t value);
   void (*tex)(void *ud, struct gm_tex *t);
   /* GPU memory as the CPU sees it, NULL for a fault */
   uint8_t *(*mem)(void *ud, uint64_t addr, uint32_t size);
   unsigned helpers;  /* threads whose writes to memory do not happen */
};

struct gm_quad
{
   uint32_t r[GM_LANES][256];
   uint8_t  p[GM_LANES][8];
   uint8_t  cc[GM_LANES];
   uint32_t local[GM_LANES][1024];  /* a thread's own memory */
   unsigned killed;
   uint64_t steps;
   unsigned deepest;   /* pushes on the stack at once */
   unsigned undefined; /* registers read before anything wrote them */
   uint32_t undefined_pc;
};

/* code: size bytes from the first scheduling word on. NULL with err filled
 * for an instruction that is not known or a branch out of the code. */
struct gm_shader *gm_load(const uint8_t *code, size_t size, char *err, size_t err_cap);
void gm_free(struct gm_shader *s);

/* Runs the lanes in mask from the start; 0, or -1 with err filled */
int gm_run(const struct gm_shader *s, const struct gm_env *env, struct gm_quad *q, unsigned mask,
      char *err, size_t err_cap);

/* Whether every result is there when it is read, by the scheduling words
 * alone; the number of violations, the first in err */
int gm_check_sched(const struct gm_shader *s, char *err, size_t err_cap);

#endif
