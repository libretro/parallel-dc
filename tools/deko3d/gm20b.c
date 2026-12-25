/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "gm20b.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RZ 255

enum
{
   I_NOP, I_MOV, I_MOV32, I_FADD, I_FADD32, I_FMUL, I_FMUL32, I_FFMA, I_FFMA_RC, I_FFMA32,
   I_IMAD, I_FMNMX, I_FSETP,
   I_FSET, I_IADD, I_IADD32, I_ISCADD, I_IMNMX, I_ISETP, I_ISET, I_ICMP, I_FCMP, I_SHL, I_SHR,
   I_LOP, I_LOP32, I_BFE, I_BFI, I_SEL, I_PSETP, I_XMAD, I_XMAD_C, I_XMAD_RC, I_RRO, I_MUFU,
   I_F2F, I_F2I, I_I2F, I_I2I, I_LDC, I_ALD, I_AST, I_IPA, I_TEX, I_TEXB, I_TLD, I_TLDB, I_TXQ,
   I_TEXS, I_TLDS, I_SHFL, I_FSWZADD, I_LDG, I_STG, I_LDL, I_STL, I_ATOM, I_RED, I_KIL, I_EXIT,
   I_BRA, I_SSY,
   I_SYNC, I_PBK, I_BRK, I_PCNT, I_CONT, I_PRET, I_RET
};

/* What b is, by the table */
enum { B_NONE, B_REG, B_CB, B_IMM20, B_IMM32, B_IMM16 };

struct row
{
   uint64_t val;
   uint64_t mask;
   int      id;
   int      b;
   int      variable;  /* not at a fixed latency */
};

#define HI(x) ((uint64_t)(x) << 32)
#define ALU(r, id, v) \
   { HI(0x5C000000u | (r)), HI(0xFFF80000u), id, B_REG, v }, \
   { HI(0x4C000000u | (r)), HI(0xFFF80000u), id, B_CB, v }, \
   { HI(0x38000000u | (r)), HI(0xFEF80000u), id, B_IMM20, v }

static const struct row s_rows[] = {
   ALU(0x00980000u, I_MOV, 0),
   ALU(0x00580000u, I_FADD, 0),
   ALU(0x00680000u, I_FMUL, 0),
   ALU(0x00600000u, I_FMNMX, 0),
   ALU(0x00100000u, I_IADD, 0),
   ALU(0x00180000u, I_ISCADD, 0),
   ALU(0x00200000u, I_IMNMX, 0),
   ALU(0x00480000u, I_SHL, 0),
   ALU(0x00280000u, I_SHR, 0),
   ALU(0x00400000u, I_LOP, 0),
   ALU(0x00000000u, I_BFE, 0),
   ALU(0x00A00000u, I_SEL, 0),
   ALU(0x00900000u, I_RRO, 0),
   ALU(0x00A80000u, I_F2F, 1),
   ALU(0x00B00000u, I_F2I, 1),
   ALU(0x00B80000u, I_I2F, 1),
   ALU(0x00E00000u, I_I2I, 1),
   { HI(0x01000000u), HI(0xFFF00000u), I_MOV32, B_IMM32, 0 },
   { HI(0x08000000u), HI(0xFC000000u), I_FADD32, B_IMM32, 0 },
   { HI(0x1E000000u), HI(0xFF000000u), I_FMUL32, B_IMM32, 0 },
   { HI(0x1C000000u), HI(0xFE000000u), I_IADD32, B_IMM32, 0 },
   { HI(0x04000000u), HI(0xFC000000u), I_LOP32, B_IMM32, 0 },
   { HI(0x59800000u), HI(0xFF800000u), I_FFMA, B_REG, 0 },
   { HI(0x49800000u), HI(0xFF800000u), I_FFMA, B_CB, 0 },
   { HI(0x32800000u), HI(0xFE800000u), I_FFMA, B_IMM20, 0 },
   { HI(0x51800000u), HI(0xFF800000u), I_FFMA_RC, B_CB, 0 },
   { HI(0x0C000000u), HI(0xFC000000u), I_FFMA32, B_IMM32, 0 },
   { HI(0x5A000000u), HI(0xFF800000u), I_IMAD, B_REG, 1 },
   { HI(0x4A000000u), HI(0xFF800000u), I_IMAD, B_CB, 1 },
   { HI(0x34000000u), HI(0xFE800000u), I_IMAD, B_IMM20, 1 },
   { HI(0x5BB00000u), HI(0xFFF00000u), I_FSETP, B_REG, 0 },
   { HI(0x4BB00000u), HI(0xFFF00000u), I_FSETP, B_CB, 0 },
   { HI(0x36B00000u), HI(0xFEF00000u), I_FSETP, B_IMM20, 0 },
   { HI(0x58000000u), HI(0xFF000000u), I_FSET, B_REG, 0 },
   { HI(0x48000000u), HI(0xFE000000u), I_FSET, B_CB, 0 },
   { HI(0x30000000u), HI(0xFE000000u), I_FSET, B_IMM20, 0 },
   { HI(0x5B600000u), HI(0xFFF00000u), I_ISETP, B_REG, 0 },
   { HI(0x4B600000u), HI(0xFFF00000u), I_ISETP, B_CB, 0 },
   { HI(0x36600000u), HI(0xFEF00000u), I_ISETP, B_IMM20, 0 },
   { HI(0x5B500000u), HI(0xFFF00000u), I_ISET, B_REG, 0 },
   { HI(0x4B500000u), HI(0xFFF00000u), I_ISET, B_CB, 0 },
   { HI(0x36500000u), HI(0xFEF00000u), I_ISET, B_IMM20, 0 },
   { HI(0x5B400000u), HI(0xFFF00000u), I_ICMP, B_REG, 0 },
   { HI(0x4B400000u), HI(0xFFF00000u), I_ICMP, B_CB, 0 },
   { HI(0x36400000u), HI(0xFEF00000u), I_ICMP, B_IMM20, 0 },
   { HI(0x5BA00000u), HI(0xFFF00000u), I_FCMP, B_REG, 0 },
   { HI(0x4BA00000u), HI(0xFFF00000u), I_FCMP, B_CB, 0 },
   { HI(0x36A00000u), HI(0xFEF00000u), I_FCMP, B_IMM20, 0 },
   { HI(0x5BF00000u), HI(0xFFF80000u), I_BFI, B_REG, 0 },
   { HI(0x4BF00000u), HI(0xFFF80000u), I_BFI, B_CB, 0 },
   { HI(0x36F00000u), HI(0xFEF80000u), I_BFI, B_IMM20, 0 },
   { HI(0x5B000000u), HI(0xFFC00000u), I_XMAD, B_REG, 0 },
   { HI(0x36000000u), HI(0xFEC00000u), I_XMAD, B_IMM16, 0 },
   { HI(0x4E000000u), HI(0xFE000000u), I_XMAD_C, B_CB, 0 },
   { HI(0x51000000u), HI(0xFF800000u), I_XMAD_RC, B_CB, 0 },
   { HI(0x50900000u), HI(0xFFF80000u), I_PSETP, B_NONE, 0 },
   { HI(0x50800000u), HI(0xFFF80000u), I_MUFU, B_NONE, 1 },
   { HI(0x50B00000u), HI(0xFFF80000u), I_NOP, B_NONE, 0 },
   { HI(0x50F80000u), HI(0xFFF80000u), I_FSWZADD, B_REG, 0 },
   { HI(0xEF900000u), HI(0xFFF80000u), I_LDC, B_NONE, 1 },
   { HI(0xEFD80000u), HI(0xFFF80000u), I_ALD, B_NONE, 1 },
   { HI(0xEFF00000u), HI(0xFFF80000u), I_AST, B_NONE, 1 },
   { HI(0xE0000000u), HI(0xFF000000u), I_IPA, B_NONE, 1 },
   { HI(0xC0380000u), HI(0xFC380000u), I_TEX, B_NONE, 1 },
   { HI(0xDEB80000u), HI(0xFFF80000u), I_TEXB, B_NONE, 1 },
   { HI(0xDC380000u), HI(0xFF380000u), I_TLD, B_NONE, 1 },
   { HI(0xDD380000u), HI(0xFF380000u), I_TLDB, B_NONE, 1 },
   { HI(0xDF480000u), HI(0xFFF80000u), I_TXQ, B_NONE, 1 },
   { HI(0xD8000000u), HI(0xFE000000u), I_TEXS, B_NONE, 1 },
   { HI(0xDA000000u), HI(0xFE000000u), I_TLDS, B_NONE, 1 },
   { HI(0xEF100000u), HI(0xFFF80000u), I_SHFL, B_NONE, 1 },
   { HI(0xEED00000u), HI(0xFFF80000u), I_LDG, B_NONE, 1 },
   { HI(0xEED80000u), HI(0xFFF80000u), I_STG, B_NONE, 1 },
   { HI(0xEF400000u), HI(0xFFF80000u), I_LDL, B_NONE, 1 },
   { HI(0xEF500000u), HI(0xFFF80000u), I_STL, B_NONE, 1 },
   { HI(0xED000000u), HI(0xFF000000u), I_ATOM, B_NONE, 1 },
   { HI(0xEBF80000u), HI(0xFFF80000u), I_RED, B_NONE, 1 },
   { HI(0xE3300000u), HI(0xFFF00000u), I_KIL, B_NONE, 0 },
   { HI(0xE3000000u), HI(0xFFF00000u), I_EXIT, B_NONE, 0 },
   { HI(0xE2400000u), HI(0xFFF00000u), I_BRA, B_NONE, 0 },
   { HI(0xE2900000u), HI(0xFFF00000u), I_SSY, B_NONE, 0 },
   { HI(0xF0F80000u), HI(0xFFF80000u), I_SYNC, B_NONE, 0 },
   { HI(0xE2A00000u), HI(0xFFF00000u), I_PBK, B_NONE, 0 },
   { HI(0xE3400000u), HI(0xFFF00000u), I_BRK, B_NONE, 0 },
   { HI(0xE2B00000u), HI(0xFFF00000u), I_PCNT, B_NONE, 0 },
   { HI(0xE3500000u), HI(0xFFF00000u), I_CONT, B_NONE, 0 },
   { HI(0xE2700000u), HI(0xFFF00000u), I_PRET, B_NONE, 0 },
   { HI(0xE3200000u), HI(0xFFF00000u), I_RET, B_NONE, 0 }
};

static uint32_t bits(uint64_t w, unsigned pos, unsigned n)
{
   return (uint32_t)((w >> pos) & (((uint64_t)1 << n) - 1));
}

static int bit(uint64_t w, unsigned pos)
{
   return (int)((w >> pos) & 1);
}

static int32_t sbits(uint64_t w, unsigned pos, unsigned n)
{
   uint32_t v = bits(w, pos, n);
   if (v >> (n - 1))
      v |= ~(uint32_t)(((uint64_t)1 << n) - 1);
   return (int32_t)v;
}

static void add_to(int *list, unsigned cap, int first, unsigned n)
{
   unsigned i = 0;
   if (first == RZ)
      return;
   while (list[i] >= 0)
      i++;
   for (; n && i + 1 < cap; n--)
      list[i++] = first++;
   list[i] = -1;
}

static void add_p(int *list, unsigned p)
{
   unsigned i = 0;
   if ((p & 7) == 7)
      return;
   while (list[i] >= 0)
      i++;
   list[i]     = (int)(p & 7);
   list[i + 1] = -1;
}

static unsigned mem_regs(uint64_t w, unsigned pos)
{
   static const unsigned n[8] = { 1, 1, 1, 1, 1, 2, 4, 4 };
   return n[bits(w, pos, 3)];
}

static unsigned pop4(unsigned m)
{
   return (m & 1) + ((m >> 1) & 1) + ((m >> 2) & 1) + ((m >> 3) & 1);
}

/* TEXS and TLDS: which components, by the field and whether there is a
 * second pair of registers */
static unsigned texs_mask(unsigned f, int second)
{
   static const unsigned one[8] = { 1, 2, 4, 8, 3, 9, 10, 12 };
   static const unsigned two[8] = { 7, 11, 13, 14, 15, 0, 0, 0 };
   return second ? two[f] : one[f];
}

/* The operands' counts of TEXS and TLDS by target: coordinates in a and b */
static int texs_shape(int id, unsigned target, unsigned *na, unsigned *nb, struct gm_tex *t)
{
   t->array    = 0;
   t->dims     = 2;
   t->lod_mode = GM_LOD_ZERO;
   if (id == I_TEXS)
   {
      t->kind = GM_TEX_SAMPLE;
      switch (target)
      {
         case 1: *na = 1; *nb = 1; t->lod_mode = GM_LOD_AUTO; return 0;
         case 2: *na = 1; *nb = 1; return 0;
         case 3: *na = 2; *nb = 1; t->lod_mode = GM_LOD_GIVEN; return 0;
         case 7: *na = 2; *nb = 1; t->array = 1; t->lod_mode = GM_LOD_AUTO; return 0;
         case 8: *na = 2; *nb = 1; t->array = 1; return 0;
         default: return -1;
      }
   }
   t->kind = GM_TEX_FETCH;
   switch (target)
   {
      case 0: *na = 1; *nb = 0; t->dims = 1; return 0;
      case 2: *na = 1; *nb = 1; return 0;
      case 5: *na = 2; *nb = 1; t->lod_mode = GM_LOD_GIVEN; return 0;
      case 8: *na = 1; *nb = 2; t->array = 1; return 0;
      default: return -1;
   }
}

static void operands(struct gm_ins *i)
{
   const uint64_t w     = i->w;
   const struct row *t  = &s_rows[i->op];
   const int d          = (int)bits(w, 0, 8);
   const int a          = (int)bits(w, 8, 8);
   const int b          = (int)bits(w, 20, 8);
   const int c          = (int)bits(w, 39, 8);
   i->reads[0] = i->writes[0] = i->preads[0] = i->pwrites[0] = -1;
   i->cc_read = i->cc_write = 0;
   if (t->id != I_SSY && t->id != I_PBK && t->id != I_PCNT && t->id != I_PRET)
      add_p(i->preads, bits(w, 16, 3));
   if (t->b == B_REG)
      add_to(i->reads, 24, b, 1);
   switch (t->id)
   {
      case I_MOV: case I_MOV32: case I_RRO: case I_F2F: case I_F2I: case I_I2F: case I_I2I:
         add_to(i->writes, 8, d, 1);
         break;
      case I_FMNMX: case I_IMNMX: case I_SEL:
         add_p(i->preads, bits(w, 39, 3));
         add_to(i->reads, 24, a, 1);
         add_to(i->writes, 8, d, 1);
         break;
      case I_IADD: case I_IADD32: case I_ISCADD: case I_FADD: case I_FADD32: case I_FMUL:
      case I_FMUL32: case I_SHL: case I_SHR: case I_LOP: case I_LOP32: case I_BFE: case I_MUFU:
      case I_FSWZADD:
         if (t->id == I_IADD)
         {
            i->cc_read  = bit(w, 43);
            i->cc_write = bit(w, 47);
         }
         add_to(i->reads, 24, a, 1);
         add_to(i->writes, 8, d, 1);
         break;
      case I_FFMA: case I_FFMA_RC: case I_XMAD: case I_XMAD_C: case I_XMAD_RC: case I_BFI:
      case I_ICMP: case I_FCMP: case I_IMAD:
         add_to(i->reads, 24, a, 1);
         add_to(i->reads, 24, c, 1);
         add_to(i->writes, 8, d, 1);
         break;
      case I_FFMA32:
         add_to(i->reads, 24, a, 1);
         add_to(i->reads, 24, d, 1);
         add_to(i->writes, 8, d, 1);
         break;
      case I_FSET: case I_ISET:
         add_p(i->preads, bits(w, 39, 3));
         add_to(i->reads, 24, a, 1);
         add_to(i->writes, 8, d, 1);
         break;
      case I_FSETP: case I_ISETP:
         add_p(i->preads, bits(w, 39, 3));
         add_to(i->reads, 24, a, 1);
         add_p(i->pwrites, bits(w, 3, 3));
         break;
      case I_PSETP:
         add_p(i->preads, bits(w, 12, 3));
         add_p(i->preads, bits(w, 29, 3));
         add_p(i->preads, bits(w, 39, 3));
         add_p(i->pwrites, bits(w, 3, 3));
         break;
      case I_LDC:
         add_to(i->reads, 24, a, 1);
         add_to(i->writes, 8, d, mem_regs(w, 48));
         break;
      case I_ALD:
         add_to(i->reads, 24, a, 1);
         add_to(i->reads, 24, c, 1);
         add_to(i->writes, 8, d, bits(w, 47, 2) + 1);
         break;
      case I_AST:
         add_to(i->reads, 24, a, 1);
         add_to(i->reads, 24, c, 1);
         add_to(i->reads, 24, d, bits(w, 47, 2) + 1);
         break;
      case I_IPA:
         add_to(i->reads, 24, a, 1);
         add_to(i->reads, 24, b, 1);
         add_to(i->reads, 24, c, 1);
         add_to(i->writes, 8, d, 1);
         break;
      case I_TEX: case I_TEXB: case I_TLD: case I_TLDB:
      {
         const int bless = t->id == I_TEXB || t->id == I_TLDB;
         const int tex   = t->id == I_TEX || t->id == I_TEXB;
         const unsigned lod = t->id == I_TEX ? bits(w, 55, 2) : t->id == I_TEXB ? bits(w, 37, 2) :
               bit(w, 55) ? 3u : 1u;
         const int off = tex ? (bless ? bit(w, 36) : bit(w, 54)) : bit(w, 35);
         add_to(i->reads, 24, a, 1 + bits(w, 29, 2) + bits(w, 28, 1));
         add_to(i->reads, 24, b, (unsigned)bless + (lod >= 2 ? 1u : 0u) + (unsigned)off);
         add_to(i->writes, 8, d, pop4(bits(w, 31, 4)));
         break;
      }
      case I_TXQ:
         add_to(i->reads, 24, a, 1);
         add_to(i->writes, 8, d, pop4(bits(w, 31, 4)));
         break;
      case I_TEXS: case I_TLDS:
      {
         struct gm_tex tmp;
         unsigned na, nb;
         const int d2     = (int)bits(w, 28, 8);
         const unsigned n = pop4(texs_mask(bits(w, 50, 3), d2 != RZ));
         if (texs_shape(t->id, bits(w, 53, 4), &na, &nb, &tmp))
         {
            i->op = -1;
            break;
         }
         add_to(i->reads, 24, a, na);
         add_to(i->reads, 24, b, nb);
         add_to(i->writes, 8, d, n > 2 ? 2 : n);
         add_to(i->writes, 8, d2, n > 2 ? n - 2 : 0);
         break;
      }
      case I_SHFL:
         add_to(i->reads, 24, a, 1);
         add_to(i->writes, 8, d, 1);
         break;
      case I_LDG:
         add_to(i->reads, 24, a, 1 + bits(w, 45, 1));
         add_to(i->writes, 8, d, mem_regs(w, 48));
         break;
      case I_STG:
         add_to(i->reads, 24, a, 1 + bits(w, 45, 1));
         add_to(i->reads, 24, d, mem_regs(w, 48));
         break;
      case I_LDL:
         add_to(i->reads, 24, a, 1);
         add_to(i->writes, 8, d, mem_regs(w, 48));
         break;
      case I_STL:
         add_to(i->reads, 24, a, 1);
         add_to(i->reads, 24, d, mem_regs(w, 48));
         break;
      case I_ATOM:
         add_to(i->reads, 24, a, 1 + bits(w, 48, 1));
         add_to(i->reads, 24, b, 1);
         add_to(i->writes, 8, d, 1);
         break;
      case I_RED:
         add_to(i->reads, 24, a, 1 + bits(w, 48, 1));
         add_to(i->reads, 24, d, 1);
         break;
      default:
         break;
   }
}

static uint64_t load64(const uint8_t *p)
{
   uint64_t v = 0;
   unsigned i;
   for (i = 0; i < 8; i++)
      v |= (uint64_t)p[i] << (8 * i);
   return v;
}

struct gm_shader *gm_load(const uint8_t *code, size_t size, char *err, size_t err_cap)
{
   struct gm_shader *s = (struct gm_shader*)calloc(1, sizeof(*s));
   const size_t total  = size / 32 * 3;
   size_t i, end = 0;
   unsigned r;
   s->ins = (struct gm_ins*)calloc(total ? total : 1, sizeof(*s->ins));
   for (i = 0; i < total; i++)
   {
      struct gm_ins *x     = &s->ins[i];
      const uint64_t sched = load64(code + i / 3 * 32);
      x->w     = load64(code + i / 3 * 32 + 8 + i % 3 * 8);
      x->sched = (uint32_t)(sched >> (21 * (i % 3))) & 0x1FFFFF;
      x->op    = -1;
      for (r = 0; r < sizeof(s_rows) / sizeof(s_rows[0]); r++)
         if ((x->w & s_rows[r].mask) == s_rows[r].val)
         {
            x->op = (int)r;
            break;
         }
      if (x->op >= 0)
         operands(x);
      if (x->op < 0)
      {
         sprintf(err, "instruction %u is not known: %08x%08x", (unsigned)i,
               (unsigned)(x->w >> 32), (unsigned)x->w);
         gm_free(s);
         return NULL;
      }
      x->target = -1;
      switch (s_rows[x->op].id)
      {
         case I_BRA: case I_SSY: case I_PBK: case I_PCNT: case I_PRET:
         {
            const int32_t here = (int32_t)(i / 3 * 32 + 8 + i % 3 * 8);
            int32_t to         = here + 8 + sbits(x->w, 20, 24);
            if ((to & 31) == 0)
               to += 8;   /* a scheduling word: what it leads is meant */
            if (to < 0 || (size_t)to >= size || (to & 7))
            {
               sprintf(err, "instruction %u goes out of the code", (unsigned)i);
               gm_free(s);
               return NULL;
            }
            x->target = to / 32 * 3 + (to % 32) / 8 - 1;
            break;
         }
         default:
            break;
      }
      s->n = (uint32_t)i + 1;
      /* the program ends at the branch to itself */
      if (s_rows[x->op].id == I_BRA && x->target == (int32_t)i)
      {
         end = i;
         break;
      }
   }
   (void)err_cap;
   (void)end;
   return s;
}

void gm_free(struct gm_shader *s)
{
   if (s)
      free(s->ins);
   free(s);
}

/* ---- what each does ---- */

static float f32(uint32_t v)
{
   float f;
   memcpy(&f, &v, 4);
   return f;
}

static uint32_t u32(float f)
{
   uint32_t v;
   memcpy(&v, &f, 4);
   return v;
}

static float mods(float v, int ab, int neg)
{
   uint32_t u = u32(v);
   if (ab)
      u &= 0x7FFFFFFFu;
   if (neg)
      u ^= 0x80000000u;
   return f32(u);
}

static float satf(float v, int on)
{
   if (!on)
      return v;
   return v > 0.0f ? v < 1.0f ? v : 1.0f : 0.0f;
}

static int cmpf(unsigned c, float a, float b)
{
   const int un = a != a || b != b;
   if (c == 15)
      return 1;
   if (c == 7)
      return !un;
   if (c == 8)
      return un;
   return ((c & 1) && a < b) || ((c & 2) && a == b) || ((c & 4) && a > b) || ((c & 8) && un);
}

static int cmpi(unsigned c, int sgn, uint32_t a, uint32_t b)
{
   const int lt = sgn ? (int32_t)a < (int32_t)b : a < b;
   return ((c & 1) && lt) || ((c & 2) && a == b) || ((c & 4) && !lt && a != b);
}

static double roundd(double v, unsigned mode)
{
   double f = floor(v);
   switch (mode)
   {
      case 1: return f;
      case 2: return ceil(v);
      case 3: return v < 0 ? ceil(v) : f;
      default: break;
   }
   if (v - f > 0.5 || (v - f == 0.5 && fmod(f, 2.0) != 0))
      f += 1.0;
   return f;
}

static int logic(unsigned op, int a, int b)
{
   return op == 0 ? a && b : op == 1 ? a || b : (!a) != (!b);
}

static uint32_t cb_read(const struct gm_env *env, unsigned cb, uint32_t off)
{
   uint32_t v = 0;
   if (cb < 18 && env->cb[cb] && off + 4 <= env->cb_size[cb] && off < 0x10000)
      memcpy(&v, env->cb[cb] + off, 4);
   return v;
}

static uint32_t operand_b(const struct gm_ins *i, const struct gm_env *env, const uint32_t *r,
      int is_float)
{
   const uint64_t w = i->w;
   uint32_t v;
   switch (s_rows[i->op].b)
   {
      case B_REG:
         return r[bits(w, 20, 8)];
      case B_CB:
         return cb_read(env, bits(w, 34, 5), bits(w, 20, 14) * 4);
      case B_IMM20:
         v = bits(w, 20, 19);
         if (is_float)
            return v << 12 | bits(w, 56, 1) << 31;
         return bit(w, 56) ? v | 0xFFF80000u : v;
      case B_IMM32:
         return bits(w, 20, 32);
      case B_IMM16:
         return bits(w, 20, 16);
      default:
         return 0;
   }
}

static uint32_t f2i(float v, unsigned mode, int sgn, unsigned size)
{
   double d        = v;
   const double hi = sgn ? (size == 1 ? 32767.0 : 2147483647.0) :
         size == 1 ? 65535.0 : 4294967295.0;
   const double lo = sgn ? -hi - 1.0 : 0.0;
   if (v != v)
      return 0;
   if (d > hi)
      d = hi;
   if (d < lo)
      d = lo;
   d = roundd(d, mode);
   return sgn ? (uint32_t)(int32_t)d : (uint32_t)d;
}

static uint32_t int_of(uint32_t v, unsigned size, int sgn)
{
   if (size == 0)
      return sgn ? (uint32_t)(int32_t)(int8_t)v : v & 0xFF;
   if (size == 1)
      return sgn ? (uint32_t)(int32_t)(int16_t)v : v & 0xFFFF;
   return v;
}

/* One thread's part of an instruction that needs no other thread's */
static int one(const struct gm_ins *i, const struct gm_env *env, struct gm_quad *q, unsigned l,
      char *err)
{
   const uint64_t w = i->w;
   uint32_t *r      = q->r[l];
   uint8_t *p       = q->p[l];
   const int id     = s_rows[i->op].id;
   const unsigned d = bits(w, 0, 8);
   const uint32_t a = r[bits(w, 8, 8)];
   const uint32_t c = r[bits(w, 39, 8)];
   uint32_t v       = 0;
   uint32_t b;
   unsigned n, k;
   int set          = 1;

   switch (id)
   {
      case I_NOP:
         set = 0;
         break;
      case I_MOV:
         v = operand_b(i, env, r, 0);
         if (bits(w, 39, 4) != 0xF)
            goto odd;
         break;
      case I_MOV32:
         v = operand_b(i, env, r, 0);
         if (bits(w, 12, 4) != 0xF)
            goto odd;
         break;
      case I_FADD:
         v = u32(satf(mods(f32(a), bit(w, 46), bit(w, 48)) +
               mods(f32(operand_b(i, env, r, 1)), bit(w, 49), bit(w, 45)), bit(w, 50)));
         break;
      case I_FADD32:
         v = u32(mods(f32(a), bit(w, 54), bit(w, 56)) +
               mods(f32(operand_b(i, env, r, 1)), bit(w, 57), bit(w, 53)));
         break;
      case I_FMUL:
      case I_FMUL32:
      {
         const float x = f32(a);
         const float y = f32(operand_b(i, env, r, 1));
         const unsigned fmz = id == I_FMUL ? bits(w, 44, 2) : bits(w, 53, 2);
         float m = fmz == 2 && (x == 0.0f || y == 0.0f) ? 0.0f : x * y;
         if (id == I_FMUL)
         {
            static const float scale[8] = { 1.0f, 0.5f, 0.25f, 0.125f, 8.0f, 4.0f, 2.0f, 1.0f };
            m = mods(m * scale[bits(w, 41, 3)], 0, bit(w, 48));
         }
         v = u32(satf(m, id == I_FMUL ? bit(w, 50) : bit(w, 55)));
         break;
      }
      case I_FFMA:
      case I_FFMA_RC:
      {
         const float x = mods(f32(a), 0, bit(w, 48));
         const float y = f32(id == I_FFMA ? operand_b(i, env, r, 1) : c);
         const float z = mods(f32(id == I_FFMA ? c : operand_b(i, env, r, 1)), 0, bit(w, 49));
         v = u32(satf((float)((double)x * y + z), bit(w, 50)));
         break;
      }
      case I_FFMA32:
         v = u32(satf((float)((double)mods(f32(a), 0, bit(w, 56)) * f32(operand_b(i, env, r, 1)) +
               mods(f32(r[d]), 0, bit(w, 57))), bit(w, 55)));
         break;
      case I_IMAD:
         if (bit(w, 54) || bit(w, 50) || bit(w, 49) || bit(w, 47))
            goto odd;
         v  = a * operand_b(i, env, r, 0);
         v  = bit(w, 52) ? 0u - v : v;
         v += bit(w, 51) ? 0u - c : c;
         break;
      case I_FMNMX:
      {
         const float x = mods(f32(a), bit(w, 46), bit(w, 48));
         const float y = mods(f32(operand_b(i, env, r, 1)), bit(w, 49), bit(w, 45));
         const int mn  = p[bits(w, 39, 3)] != bit(w, 42);
         v = u32(x != x ? y : y != y ? x : mn ? (x < y ? x : y) : (x > y ? x : y));
         break;
      }
      case I_FSETP:
      {
         const float x = mods(f32(a), bit(w, 7), bit(w, 43));
         const float y = mods(f32(operand_b(i, env, r, 1)), bit(w, 44), bit(w, 6));
         const int with = p[bits(w, 39, 3)] != bit(w, 42);
         const int res = cmpf(bits(w, 48, 4), x, y);
         if (bits(w, 0, 3) != 7)
            goto odd;
         if (bits(w, 3, 3) != 7)
            p[bits(w, 3, 3)] = (uint8_t)logic(bits(w, 45, 2), res, with);
         set = 0;
         break;
      }
      case I_FSET:
      {
         const float x = mods(f32(a), bit(w, 54), bit(w, 43));
         const float y = mods(f32(operand_b(i, env, r, 1)), bit(w, 44), bit(w, 53));
         const int with = p[bits(w, 39, 3)] != bit(w, 42);
         const int res = logic(bits(w, 45, 2), cmpf(bits(w, 48, 4), x, y), with);
         v = res ? (bit(w, 52) ? 0x3F800000u : 0xFFFFFFFFu) : 0;
         break;
      }
      case I_ISETP:
      case I_ISET:
      {
         const int with = p[bits(w, 39, 3)] != bit(w, 42);
         const int res  = logic(bits(w, 45, 2),
               cmpi(bits(w, 49, 3), bit(w, 48), a, operand_b(i, env, r, 0)), with);
         if (bit(w, 43))
            goto odd;
         if (id == I_ISET)
         {
            v = res ? (bit(w, 44) ? 0x3F800000u : 0xFFFFFFFFu) : 0;
            break;
         }
         if (bits(w, 0, 3) != 7)
            goto odd;
         if (bits(w, 3, 3) != 7)
            p[bits(w, 3, 3)] = (uint8_t)res;
         set = 0;
         break;
      }
      case I_ICMP:
         v = cmpi(bits(w, 49, 3), bit(w, 48), c, 0) ? a : operand_b(i, env, r, 0);
         break;
      case I_FCMP:
         v = cmpf(bits(w, 48, 4), f32(c), 0.0f) ? a : operand_b(i, env, r, 1);
         break;
      case I_PSETP:
      {
         const int x = p[bits(w, 12, 3)] != bit(w, 15);
         const int y = p[bits(w, 29, 3)] != bit(w, 32);
         const int z = p[bits(w, 39, 3)] != bit(w, 42);
         if (bits(w, 0, 3) != 7)
            goto odd;
         if (bits(w, 3, 3) != 7)
            p[bits(w, 3, 3)] = (uint8_t)logic(bits(w, 45, 2), logic(bits(w, 24, 2), x, y), z);
         set = 0;
         break;
      }
      case I_IADD:
      case I_IADD32:
      {
         const int x32 = id == I_IADD32;
         uint64_t sum;
         uint32_t x = a;
         b = operand_b(i, env, r, 0);
         sum = 0;
         if (x32 ? bit(w, 56) : bit(w, 49))
         {
            x = ~x;
            sum++;
         }
         if (!x32 && bit(w, 48))
         {
            b = ~b;
            sum++;
         }
         if (sum == 2)
            goto odd;
         if (x32 ? bit(w, 53) : bit(w, 43))
            sum = q->cc[l];
         sum += (uint64_t)x + b;
         v = (uint32_t)sum;
         if (x32 ? bit(w, 52) : bit(w, 47))
            q->cc[l] = (uint8_t)(sum >> 32);
         break;
      }
      case I_ISCADD:
         b = operand_b(i, env, r, 0);
         v = (bit(w, 49) ? 0u - (a << bits(w, 39, 5)) : a << bits(w, 39, 5)) +
               (bit(w, 48) ? 0u - b : b);
         break;
      case I_IMNMX:
      {
         const int mn = p[bits(w, 39, 3)] != bit(w, 42);
         const int lt = (b = operand_b(i, env, r, 0), cmpi(1, bit(w, 48), a, b));
         v = mn == lt ? a : b;
         break;
      }
      case I_SHL:
         b = operand_b(i, env, r, 0);
         if (bit(w, 39))
            b &= 31;
         v = b > 31 ? 0 : a << b;
         break;
      case I_SHR:
         b = operand_b(i, env, r, 0);
         if (bit(w, 39))
            b &= 31;
         if (bit(w, 48))
            v = (uint32_t)((int32_t)a >> (b > 31 ? 31 : b));
         else
            v = b > 31 ? 0 : a >> b;
         break;
      case I_LOP:
      case I_LOP32:
      {
         const int x32     = id == I_LOP32;
         const uint32_t x  = (x32 ? bit(w, 55) : bit(w, 39)) ? ~a : a;
         const unsigned op = x32 ? bits(w, 53, 2) : bits(w, 41, 2);
         b = operand_b(i, env, r, 0);
         if (x32 ? bit(w, 56) : bit(w, 40))
            b = ~b;
         if (!x32 && bits(w, 48, 3) != 7)
            goto odd;
         v = op == 0 ? x & b : op == 1 ? x | b : op == 2 ? x ^ b : b;
         break;
      }
      case I_BFE:
      {
         unsigned pos, len;
         b   = operand_b(i, env, r, 0);
         pos = b & 0xFF;
         len = (b >> 8) & 0xFF;
         if (bit(w, 40))
            goto odd;
         if (len > 32)
            len = 32;
         v = 0;
         for (n = 0; n < 32; n++)
         {
            const unsigned from = pos + (n < len ? n : len - 1);
            if (n >= len && (!bit(w, 48) || !len))
               break;
            if ((from < 32 ? a >> from : bit(w, 48) ? a >> 31 : 0) & 1)
               v |= 1u << n;
         }
         break;
      }
      case I_BFI:
      {
         unsigned pos, len;
         uint32_t m;
         b   = operand_b(i, env, r, 0);
         pos = b & 0xFF;
         len = (b >> 8) & 0xFF;
         m   = pos > 31 ? 0 : (len > 31 ? 0xFFFFFFFFu : (1u << len) - 1) << pos;
         v   = (c & ~m) | (pos > 31 ? 0 : (a << pos) & m);
         break;
      }
      case I_SEL:
         v = p[bits(w, 39, 3)] != bit(w, 42) ? a : operand_b(i, env, r, 0);
         break;
      case I_XMAD:
      case I_XMAD_C:
      case I_XMAD_RC:
      {
         const int cbuf      = id != I_XMAD;
         const int imm       = s_rows[i->op].b == B_IMM16;
         const uint32_t bb   = id == I_XMAD_RC ? c : operand_b(i, env, r, 0);
         const uint32_t cc   = id == I_XMAD_RC ? operand_b(i, env, r, 0) : c;
         const int psl       = id == I_XMAD ? bit(w, 36) : id == I_XMAD_C ? bit(w, 55) : 0;
         const int mrg       = id == I_XMAD ? bit(w, 37) : id == I_XMAD_C ? bit(w, 56) : 0;
         const unsigned mode = bits(w, 50, cbuf ? 2 : 3);
         const int hb        = imm ? 0 : cbuf ? bit(w, 52) : bit(w, 35);
         uint32_t x = bit(w, 53) ? a >> 16 : a & 0xFFFF;
         uint32_t y = hb ? bb >> 16 : bb & 0xFFFF;
         uint32_t z = cc;
         if (cbuf ? bit(w, 54) : bit(w, 38))
            goto odd;
         if (bit(w, 48))
            x = int_of(x, 1, 1);
         if (bit(w, 49))
            y = int_of(y, 1, 1);
         x *= y;
         if (psl)
            x <<= 16;
         if (mode == 1)
            z &= 0xFFFF;
         else if (mode == 2)
            z >>= 16;
         else if (mode == 4)
            z += bb << 16;
         else if (mode)
            goto odd;
         v = x + z;
         if (mrg)
            v = (v & 0xFFFF) | bb << 16;
         break;
      }
      case I_RRO:
         /* the function's range reduction: the value itself here */
         v = u32(mods(f32(operand_b(i, env, r, 1)), bit(w, 49), bit(w, 45)));
         break;
      case I_MUFU:
      {
         const float x = mods(f32(a), bit(w, 46), bit(w, 48));
         float y;
         switch (bits(w, 20, 4))
         {
            case 0: y = (float)cos(x); break;
            case 1: y = (float)sin(x); break;
            case 2: y = (float)pow(2.0, x); break;
            case 3: y = (float)(log(x) / log(2.0)); break;
            case 4: y = 1.0f / x; break;
            case 5: y = (float)(1.0 / sqrt(x)); break;
            case 8: y = (float)sqrt(x); break;
            default: goto odd;
         }
         v = u32(satf(y, bit(w, 50)));
         break;
      }
      case I_F2F:
      {
         float x = mods(f32(operand_b(i, env, r, 1)), bit(w, 49), bit(w, 45));
         if (bits(w, 8, 4) != 0xA)
            goto odd;
         if (bit(w, 42) && x == x && fabs(x) < 1e9)
            x = mods((float)roundd(x, bits(w, 39, 2)), 0, 0);
         v = u32(satf(x, bit(w, 50)));
         break;
      }
      case I_F2I:
         if (bits(w, 10, 2) != 2)
            goto odd;
         v = f2i(mods(f32(operand_b(i, env, r, 1)), bit(w, 49), bit(w, 45)), bits(w, 39, 2),
               bit(w, 12), bits(w, 8, 2));
         break;
      case I_I2F:
         if (bits(w, 8, 2) != 2 || bit(w, 49) || bit(w, 45))
            goto odd;
         /* a byte or half of the operand */
         b = int_of(operand_b(i, env, r, 0) >> (8 * bits(w, 41, 2)), bits(w, 10, 2), bit(w, 13));
         v = u32(bit(w, 13) ? (float)(int32_t)b : (float)b);
         break;
      case I_I2I:
         b = int_of(operand_b(i, env, r, 0), bits(w, 10, 2), bit(w, 13));
         if (bits(w, 41, 2))
            goto odd;
         if (bit(w, 49) && (int32_t)b < 0)
            b = 0u - b;
         if (bit(w, 45))
            b = 0u - b;
         if (bit(w, 50) && bits(w, 8, 2) == 1 && !bit(w, 12))
            v = bit(w, 13) && (int32_t)b < 0 ? 0 : b > 65535 ? 65535 : b;
         else
            v = int_of(b, bits(w, 8, 2), bit(w, 12));
         break;
      case I_LDC:
         n = mem_regs(w, 48);
         for (k = 0; k < n; k++)
            if (d + k < RZ)
               r[d + k] = cb_read(env, bits(w, 36, 5), a + (uint32_t)sbits(w, 20, 16) + 4 * k);
         if (bits(w, 48, 3) < 4)
            goto odd;
         set = 0;
         break;
      case I_ALD:
         n = bits(w, 47, 2) + 1;
         if (bits(w, 8, 8) != RZ)
            goto odd;
         for (k = 0; k < n; k++)
            if (d + k < RZ)
               r[d + k] = env->attr(env->ud, l, bits(w, 20, 10) + 4 * k, 0);
         set = 0;
         break;
      case I_AST:
         n = bits(w, 47, 2) + 1;
         if (bits(w, 8, 8) != RZ)
            goto odd;
         for (k = 0; k < n; k++)
            env->out(env->ud, l, bits(w, 20, 10) + 4 * k, d == RZ ? 0 : r[d + k]);
         set = 0;
         break;
      case I_IPA:
      {
         const unsigned mode = bits(w, 54, 2);
         float x;
         if (bits(w, 8, 8) != RZ)
            goto odd;
         v = env->attr(env->ud, l, bits(w, 28, 10), mode);
         x = f32(v);
         if (bits(w, 20, 8) != RZ)
            x *= f32(r[bits(w, 20, 8)]);
         if (mode != 2)
            v = u32(satf(x, bit(w, 51)));
         break;
      }
      case I_LDL:
      case I_STL:
      {
         const uint32_t at = a + (uint32_t)sbits(w, 20, 24);
         n = mem_regs(w, 48);
         if (bits(w, 48, 3) < 4 || (at & 3) || at + 4 * n > sizeof(q->local[0]))
            goto odd;
         for (k = 0; k < n; k++)
            if (id == I_STL)
               q->local[l][at / 4 + k] = d == RZ ? 0 : r[d + k];
            else if (d + k < RZ)
               r[d + k] = q->local[l][at / 4 + k];
         set = 0;
         break;
      }
      case I_LDG:
      case I_STG:
      case I_ATOM:
      case I_RED:
      {
         const int e      = id == I_LDG || id == I_STG ? bit(w, 45) : bit(w, 48);
         const int32_t im = id == I_LDG || id == I_STG ? sbits(w, 20, 24) : sbits(w, 28, 20);
         const unsigned ra = bits(w, 8, 8);
         uint64_t addr    = ra == RZ ? 0 : r[ra] | (e ? (uint64_t)r[ra + 1] << 32 : 0);
         uint8_t *m;
         n     = id == I_LDG || id == I_STG ? mem_regs(w, 48) : 1;
         addr += (uint64_t)(int64_t)im;
         m     = env->mem(env->ud, addr, 4 * n);
         if (!m)
         {
            sprintf(err, "a fault at %08x%08x", (unsigned)(addr >> 32), (unsigned)addr);
            return -1;
         }
         set = 0;
         if (id == I_LDG)
         {
            for (k = 0; k < n; k++)
               if (d + k < RZ)
                  memcpy(&r[d + k], m + 4 * k, 4);
            break;
         }
         /* a pixel that is not drawn writes nothing */
         if (((env->helpers | q->killed) >> l) & 1)
            break;
         if (id == I_STG)
         {
            for (k = 0; k < n; k++)
               memcpy(m + 4 * k, &r[d + k], 4);
            break;
         }
         {
            const unsigned op = id == I_ATOM ? bits(w, 52, 4) : bits(w, 23, 3);
            const unsigned ty = id == I_ATOM ? bits(w, 49, 3) : bits(w, 20, 3);
            const uint32_t y  = r[id == I_ATOM ? bits(w, 20, 8) : d];
            uint32_t old, now;
            if (ty > 1)
               goto odd;
            memcpy(&old, m, 4);
            switch (op)
            {
               case 0: now = old + y; break;
               case 1: now = cmpi(1, (int)ty, old, y) ? old : y; break;
               case 2: now = cmpi(1, (int)ty, old, y) ? y : old; break;
               case 5: now = old & y; break;
               case 6: now = old | y; break;
               case 7: now = old ^ y; break;
               case 8: now = y; break;
               default: goto odd;
            }
            memcpy(m, &now, 4);
            if (id == I_ATOM && d != RZ)
               r[d] = old;
         }
         break;
      }
      default:
         goto odd;
   }
   if (set && d != RZ)
      r[d] = v;
   return 0;
odd:
   sprintf(err, "a form that is not known: %08x%08x", (unsigned)(w >> 32), (unsigned)w);
   return -1;
}

static int texture(const struct gm_ins *i, const struct gm_env *env, struct gm_quad *q,
      unsigned mask, char *err)
{
   const uint64_t w  = i->w;
   const int id      = s_rows[i->op].id;
   const unsigned ra = bits(w, 8, 8);
   const unsigned rb = bits(w, 20, 8);
   const unsigned d  = bits(w, 0, 8);
   unsigned comps    = bits(w, 31, 4);
   unsigned l, k, n;
   struct gm_tex t;

   memset(&t, 0, sizeof(t));
   t.mask = mask;
   if (id == I_TXQ)
   {
      if (bits(w, 22, 6) != 1)
         goto odd;
      t.kind = GM_TEX_SIZE;
      for (l = 0; l < GM_LANES; l++)
      {
         t.handle[l] = cb_read(env, 0, bits(w, 36, 13) * 4);
         t.lod[l]    = q->r[l][ra];
      }
   }
   else if (id == I_TEXS || id == I_TLDS)
   {
      unsigned na, nb;
      comps = texs_mask(bits(w, 50, 3), bits(w, 28, 8) != RZ);
      if (texs_shape(id, bits(w, 53, 4), &na, &nb, &t))
         goto odd;
      for (l = 0; l < GM_LANES; l++)
      {
         uint32_t s[4];
         for (k = 0; k < na; k++)
            s[k] = ra == RZ ? 0 : q->r[l][ra + k];
         for (k = 0; k < nb; k++)
            s[na + k] = rb == RZ ? 0 : q->r[l][rb + k];
         n = 0;
         if (t.array)
            t.layer[l] = s[n++] & 0xFFFF;
         t.coord[l][0] = s[n++];
         if (t.dims == 2)
            t.coord[l][1] = s[n++];
         if (t.lod_mode == GM_LOD_GIVEN)
            t.lod[l] = s[n++];
         t.handle[l] = cb_read(env, 0, bits(w, 36, 13) * 4);
      }
   }
   else
   {
      const int bless    = id == I_TEXB || id == I_TLDB;
      const int tex      = id == I_TEX || id == I_TEXB;
      const unsigned lod = id == I_TEX ? bits(w, 55, 2) : id == I_TEXB ? bits(w, 37, 2) :
            bit(w, 55) ? 3u : 1u;
      const int off      = tex ? (bless ? bit(w, 36) : bit(w, 54)) : bit(w, 35);
      if (bits(w, 29, 2) > 1 || bit(w, 50))
         goto odd;
      t.kind     = tex ? GM_TEX_SAMPLE : GM_TEX_FETCH;
      t.lod_mode = lod == 0 ? GM_LOD_AUTO : lod == 1 ? GM_LOD_ZERO : lod == 2 ? GM_LOD_BIAS :
            GM_LOD_GIVEN;
      t.array    = bit(w, 28);
      t.dims     = (int)bits(w, 29, 2) + 1;
      for (l = 0; l < GM_LANES; l++)
      {
         const uint32_t *r = q->r[l];
         n = ra;
         if (t.array)
            t.layer[l] = r[n++] & 0xFFFF;
         t.coord[l][0] = ra == RZ ? 0 : r[n++];
         if (t.dims == 2)
            t.coord[l][1] = ra == RZ ? 0 : r[n++];
         n = rb;
         t.handle[l] = bless ? r[n++] : cb_read(env, 0, bits(w, 36, 13) * 4);
         if (lod >= 2)
            t.lod[l] = rb == RZ ? 0 : r[n++];
         if (off)
         {
            t.offset[l][0] = sbits(r[n], 0, 4);
            t.offset[l][1] = sbits(r[n], 4, 4);
         }
      }
   }
   env->tex(env->ud, &t);
   for (l = 0; l < GM_LANES; l++)
   {
      unsigned to = d;
      if (!((mask >> l) & 1))
         continue;
      for (k = 0, n = 0; k < 4; k++)
      {
         if (!((comps >> k) & 1))
            continue;
         if (n == 2 && (id == I_TEXS || id == I_TLDS))
            to = bits(w, 28, 8);
         if (to != RZ)
            q->r[l][to] = t.out[l][k];
         to++;
         n++;
      }
   }
   return 0;
odd:
   sprintf(err, "a texture form that is not known: %08x%08x", (unsigned)(w >> 32), (unsigned)w);
   return -1;
}

/* ---- control flow: the stack of pushes ---- */

struct token
{
   int      kind;   /* I_SSY, I_PBK, I_PCNT, I_PRET, or I_BRA for the other side of a branch */
   unsigned mask;
   uint32_t pc;
};

#define STACK 64

int gm_run(const struct gm_shader *s, const struct gm_env *env, struct gm_quad *q, unsigned mask,
      char *err, size_t err_cap)
{
   struct token stack[STACK];
   unsigned depth  = 0;
   unsigned active = mask;
   unsigned broke = 0, went_on = 0, returned = 0, gone = 0;
   uint32_t pc     = 0;
   uint32_t written[GM_LANES][8];
   unsigned l, k;
   (void)err_cap;

   memset(written, 0, sizeof(written));
   q->undefined = 0;

   for (l = 0; l < GM_LANES; l++)
   {
      q->p[l][7]  = 1;
      q->r[l][RZ] = 0;
   }
   for (;;)
   {
      const struct gm_ins *i;
      unsigned run = 0;
      int id;
      while (!active)
      {
         struct token t;
         if (!depth)
            return 0;
         t = stack[--depth];
         if (t.kind == I_PBK)
            broke &= ~t.mask;
         else if (t.kind == I_PCNT)
            went_on &= ~t.mask;
         else if (t.kind == I_PRET)
            returned &= ~t.mask;
         active = t.mask & ~(broke | went_on | returned | gone);
         pc     = t.pc;
      }
      if (pc >= s->n || ++q->steps > 100000000u)
      {
         sprintf(err, "ran off at %u", (unsigned)pc);
         return -1;
      }
      i  = &s->ins[pc];
      id = s_rows[i->op].id;
      if (id == I_SSY || id == I_PBK || id == I_PCNT || id == I_PRET)
      {
         if (depth >= STACK)
         {
            sprintf(err, "too many pushes at %u", (unsigned)pc);
            return -1;
         }
         stack[depth].kind   = id;
         stack[depth].mask   = active;
         stack[depth++].pc   = (uint32_t)i->target;
         if (depth > q->deepest)
            q->deepest = depth;
         pc++;
         continue;
      }
      for (l = 0; l < GM_LANES; l++)
         if (((active >> l) & 1) && q->p[l][bits(i->w, 16, 3)] != bit(i->w, 19))
            run |= 1u << l;
      for (l = 0; l < GM_LANES; l++)
      {
         if (!((run >> l) & 1))
            continue;
         for (k = 0; i->reads[k] >= 0; k++)
            if (!((written[l][i->reads[k] >> 5] >> (i->reads[k] & 31)) & 1) && i->reads[k] != RZ
                  && !q->undefined++)
               q->undefined_pc = pc;
         for (k = 0; i->writes[k] >= 0; k++)
            written[l][i->writes[k] >> 5] |= 1u << (i->writes[k] & 31);
      }
      switch (id)
      {
         case I_KIL:
            q->killed |= run;
            pc++;
            continue;
         case I_EXIT:
            gone   |= run;
            active &= ~run;
            pc++;
            continue;
         case I_SYNC:
            active &= ~run;
            pc++;
            continue;
         case I_BRK:
            broke  |= run;
            active &= ~run;
            pc++;
            continue;
         case I_CONT:
            went_on |= run;
            active  &= ~run;
            pc++;
            continue;
         case I_RET:
            returned |= run;
            active   &= ~run;
            pc++;
            continue;
         case I_BRA:
            if (run == active)
               pc = (uint32_t)i->target;
            else
            {
               if (run)
               {
                  if (depth >= STACK)
                  {
                     sprintf(err, "too many pushes at %u", (unsigned)pc);
                     return -1;
                  }
                  stack[depth].kind = I_BRA;
                  stack[depth].mask = run;
                  stack[depth++].pc = (uint32_t)i->target;
                  if (depth > q->deepest)
                     q->deepest = depth;
                  active &= ~run;
               }
               pc++;
            }
            continue;
         case I_TEX: case I_TEXB: case I_TLD: case I_TLDB: case I_TXQ: case I_TEXS: case I_TLDS:
            if (run && texture(i, env, q, run, err))
               return -1;
            break;
         case I_SHFL:
         {
            uint32_t v[GM_LANES];
            const unsigned x = bits(i->w, 20, 5);
            if (bits(i->w, 28, 4) != 0xF || bits(i->w, 34, 13) != 0x1C03 || x > 3)
            {
               sprintf(err, "a shuffle that is not known at %u", (unsigned)pc);
               return -1;
            }
            for (l = 0; l < GM_LANES; l++)
               v[l] = q->r[l ^ x][bits(i->w, 8, 8)];
            for (l = 0; l < GM_LANES; l++)
               if (((run >> l) & 1) && bits(i->w, 0, 8) != RZ)
                  q->r[l][bits(i->w, 0, 8)] = v[l];
            break;
         }
         case I_FSWZADD:
            for (l = 0; l < GM_LANES; l++)
               if ((run >> l) & 1)
               {
                  /* a thread's two bits, the first thread's highest: +a +b, +a -b, -a +b, b */
                  const unsigned op = bits(i->w, 28 + 2 * (3 - l), 2);
                  const float x     = f32(q->r[l][bits(i->w, 8, 8)]);
                  const float y     = f32(q->r[l][bits(i->w, 20, 8)]);
                  if (bits(i->w, 0, 8) != RZ)
                     q->r[l][bits(i->w, 0, 8)] = u32(op == 0 ? x + y : op == 1 ? y - x :
                           op == 2 ? x - y : y);
               }
            break;
         default:
            for (l = 0; l < GM_LANES; l++)
               if (((run >> l) & 1) && one(i, env, q, l, err))
                  return -1;
            break;
      }
      pc++;
   }
}

/* ---- the scheduling words ---- */

int gm_check_sched(const struct gm_shader *s, char *err, size_t err_cap)
{
   uint32_t ready[256], ready_p[8], ready_cc = 0, cycle = 0;
   uint32_t bar_set[6];
   unsigned char wr[256], rd[256];
   unsigned busy = 0;
   uint32_t i;
   int bad = 0;
   unsigned k;
   (void)err_cap;
   memset(ready, 0, sizeof(ready));
   memset(ready_p, 0, sizeof(ready_p));
   memset(bar_set, 0, sizeof(bar_set));
   memset(wr, 0, sizeof(wr));
   memset(rd, 0, sizeof(rd));
#define BAD(what, n) \
   do { if (!bad++) sprintf(err, "instruction %u: %s %d", (unsigned)i, what, n); } while (0)
   for (i = 0; i < s->n; i++)
   {
      const struct gm_ins *x = &s->ins[i];
      const struct row *t    = &s_rows[x->op];
      const unsigned stall   = x->sched & 15;
      const unsigned set_wr  = (x->sched >> 5) & 7;
      const unsigned set_rd  = (x->sched >> 8) & 7;
      const unsigned wait    = (x->sched >> 11) & 63;
      const int flow         = t->id == I_BRA || t->id == I_SYNC || t->id == I_BRK ||
            t->id == I_CONT || t->id == I_RET || t->id == I_EXIT || t->id == I_KIL;
      if (t->id == I_BRA && x->target == (int32_t)i)
         break;
      for (k = 0; k < 6; k++)
         if ((wait >> k) & 1)
         {
            unsigned n;
            if ((busy >> k) & 1 && cycle < bar_set[k] + 2)
               BAD("waits too soon for barrier", (int)k);
            for (n = 0; n < 256; n++)
            {
               if (wr[n] == k + 1)
                  wr[n] = 0;
               rd[n] = (unsigned char)(rd[n] & ~(1u << k));
            }
            busy &= ~(1u << k);
         }
      for (k = 0; x->reads[k] >= 0; k++)
      {
         if (wr[x->reads[k]])
            BAD("reads what is not there yet, register", x->reads[k]);
         if (cycle < ready[x->reads[k]])
            BAD("reads too soon register", x->reads[k]);
      }
      for (k = 0; x->preads[k] >= 0; k++)
         if (cycle < ready_p[x->preads[k]])
            BAD("reads too soon predicate", x->preads[k]);
      if (x->cc_read && cycle < ready_cc)
         BAD("reads the carry too soon", 0);
      for (k = 0; x->writes[k] >= 0; k++)
      {
         if (wr[x->writes[k]])
            BAD("writes over what is not there yet, register", x->writes[k]);
         if (rd[x->writes[k]])
            BAD("writes over what is still to be read, register", x->writes[k]);
      }
      if (t->variable)
      {
         if (x->writes[0] >= 0 && set_wr == 7)
            BAD("sets no barrier for its result", 0);
         for (k = 0; set_wr < 7 && x->writes[k] >= 0; k++)
            wr[x->writes[k]] = (unsigned char)(set_wr + 1);
         if (set_rd < 7)
            for (k = 0; x->reads[k] >= 0; k++)
               rd[x->reads[k]] = (unsigned char)(rd[x->reads[k]] | 1u << set_rd);
         else if (x->writes[0] < 0 && x->reads[0] >= 0)
         {
            /* nothing says when a store has read: nothing may write there after */
            uint32_t j;
            unsigned a, b;
            for (j = i + 1; j < s->n; j++)
               for (a = 0; s->ins[j].writes[a] >= 0; a++)
                  for (b = 0; x->reads[b] >= 0; b++)
                     if (s->ins[j].writes[a] == x->reads[b])
                        BAD("a store's register is written with no barrier", x->reads[b]);
         }
         else
         {
            /* until its result is waited for, nothing may write its operands */
            uint32_t j;
            unsigned a, b;
            for (j = i + 1; j < s->n && !((s->ins[j].sched >> (11 + set_wr)) & 1); j++)
               for (a = 0; s->ins[j].writes[a] >= 0; a++)
                  for (b = 0; x->reads[b] >= 0; b++)
                     if (s->ins[j].writes[a] == x->reads[b])
                        BAD("an operand is written with no barrier", x->reads[b]);
         }
         if (set_wr < 7)
         {
            if ((busy >> set_wr) & 1)
               BAD("sets a barrier that is set", (int)set_wr);
            busy |= 1u << set_wr;
            bar_set[set_wr] = cycle;
         }
         if (set_rd < 7)
         {
            if ((busy >> set_rd) & 1)
               BAD("sets a barrier that is set", (int)set_rd);
            busy |= 1u << set_rd;
            bar_set[set_rd] = cycle;
         }
      }
      else
         for (k = 0; x->writes[k] >= 0; k++)
            ready[x->writes[k]] = cycle + 6;
      for (k = 0; x->pwrites[k] >= 0; k++)
         ready_p[x->pwrites[k]] = cycle + 13;
      if (x->cc_write)
         ready_cc = cycle + 6;
      if (flow && stall < (t->id == I_EXIT ? 15u : 5u))
         BAD("control flow without its delay", (int)stall);
      /* other threads may go on elsewhere: nothing is left open for them */
      if (flow && busy)
         BAD("control flow with a barrier not waited for", (int)busy);
      cycle += stall;
   }
#undef BAD
   return bad;
}
