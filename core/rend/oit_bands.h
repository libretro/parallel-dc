/* Where the per-pixel renderers (Vulkan's vk_oit_drawer_draw(), OpenGL 4's
 * gl4DrawStrips(), Direct3D 11's oit_draw_frame() and Direct3D 12's
 * draw_frame()) cut a frame into horizontal bands, so that the translucent
 * fragments of one band fit in the fragment buffer (rend/oit_size.h): from
 * the counts of the frames drawn before, which the CPU reads once a frame
 * slot's GPU work is done, a count for each band.
 *
 * A frame's bands are of uneven heights. The counts of the bands the last
 * frame was drawn in say where on the picture its fragments were (spread
 * evenly over each band's rows, as far as they tell), and the next frame
 * is cut where they are: rows with few fragments in one tall band, rows
 * with many in short ones. As few bands as hold every fragment with a
 * quarter more room, and their edges placed so that the fullest band is
 * as empty as it can be.
 *
 * A band that had fragments with no room is taken to have had twice the
 * fragments it counted, as it may have had them all in part of its rows:
 * its rows are cut into enough bands at once. When the fragments grew
 * from the frame read before, the counts are taken to grow as much again
 * (at most twice) by the time the bands are drawn: frames are drawn ahead
 * of the counts that are read.
 *
 * The screen's frames and renders to a texture take turns at the frame
 * slots, as many of each as the game draws, and each kind has bands of
 * its own: what a slot counted goes to the kind of frame that was drawn in
 * it. Fewer bands only when a second of frames in a row would have fitted
 * in fewer; till then the bands kept share the fragments out. Edges are
 * kept as parts of the picture's height, for a kind's pictures need not
 * all be of one size. No allocation: the state is OIT_BANDS_SLOTS frames
 * of OIT_BANDS_MAX bands. C89. */
#ifndef OIT_BANDS_H
#define OIT_BANDS_H

#include <string.h>
#include <retro_inline.h>

#define OIT_BANDS_MAX 64
/* frame slots: the command pool's, a place for each render of a frame (vk_cmd_pool.sub) */
#define OIT_BANDS_SLOTS 32
/* frames in a row that would have fitted in fewer bands before there are */
#define OIT_BANDS_ROOMY 60
/* the picture's height, as a kind's edges are kept */
#define OIT_BANDS_UNIT 65536u
/* where a kind's fragments were, in this many rows of cells */
#define OIT_BANDS_CELLS 256u
#define OIT_BANDS_CELL (OIT_BANDS_UNIT / OIT_BANDS_CELLS)

typedef unsigned long long oit_bands_u64;

typedef struct oit_bands_kind
{
   unsigned n;                            /* bands of the next frame */
   unsigned held;                         /* the fewest, till a second of frames fits in fewer */
   unsigned roomy;                        /* frames in a row that would have fitted in fewer */
   unsigned edge[OIT_BANDS_MAX + 1];      /* band i: edge[i] to edge[i + 1], of OIT_BANDS_UNIT */
   oit_bands_u64 total;                   /* the fragments of the frame read last */
   unsigned total_seq;                    /* ...and which of the kind's frames it was */
   unsigned total_height;                 /* ...and its rows */
   unsigned seq;                          /* the kind's frames begun */
   int known;                             /* cell[] holds what the frames before counted */
   double cell[OIT_BANDS_CELLS];          /* where the fragments were, in OIT_BANDS_CELLS rows of cells */
} oit_bands_kind_t;

typedef struct oit_bands_frame
{
   unsigned n;                            /* bands it was drawn in (0: none) */
   unsigned height;                       /* rows */
   unsigned per_band;                     /* counts each band left */
   unsigned rtt;
   unsigned seq;                          /* which of its kind's frames */
   unsigned top[OIT_BANDS_MAX + 1];       /* band i: rows top[i] to top[i + 1] */
} oit_bands_frame_t;

typedef struct oit_bands
{
   oit_bands_kind_t kind[2];              /* the screen's [0], renders to a texture [1] */
   /* (and one more, for a frame whose counts are not kept) */
   oit_bands_frame_t slot[OIT_BANDS_SLOTS + 1];
} oit_bands_t;

/* The fragments a part of a frame is taken to hold: the counts of its
 * bands, each spread over its edges (of OIT_BANDS_UNIT) */
typedef struct oit_bands_profile
{
   unsigned n;
   unsigned edge[OIT_BANDS_CELLS + 1];
   oit_bands_u64 load[OIT_BANDS_CELLS];
} oit_bands_profile_t;

static INLINE void oit_bands_kind_init(oit_bands_kind_t *k)
{
   memset(k, 0, sizeof(*k));
   k->n = 1;
   k->held = 1;
   k->edge[1] = OIT_BANDS_UNIT;
}

static INLINE void oit_bands_init(oit_bands_t *b)
{
   memset(b, 0, sizeof(*b));
   oit_bands_kind_init(&b->kind[0]);
   oit_bands_kind_init(&b->kind[1]);
}

/* The load of @p from the top to @u (of OIT_BANDS_UNIT) */
static INLINE oit_bands_u64 oit_bands_load_to(const oit_bands_profile_t *p, unsigned u)
{
   oit_bands_u64 sum = 0;
   unsigned j;
   for (j = 0; j < p->n && p->edge[j + 1] <= u; j++)
      sum += p->load[j];
   if (j < p->n && u > p->edge[j])
      sum += p->load[j] * (u - p->edge[j]) / (p->edge[j + 1] - p->edge[j]);
   return sum;
}

/* Edges of bands of at most @most each, from the start of @p: how many,
 * and (@edge, when not NULL) where they end, at most @max of them; more
 * than @max when they do not fit in that many */
static INLINE unsigned oit_bands_cut(const oit_bands_profile_t *p, oit_bands_u64 most, unsigned *edge, unsigned max)
{
   unsigned pos = 0, j = 0, count = 0;
   while (pos < OIT_BANDS_UNIT)
   {
      oit_bands_u64 room = most;
      unsigned end = pos;
      /* as far as the band's room goes */
      while (j < p->n)
      {
         const unsigned width = p->edge[j + 1] - p->edge[j];
         const unsigned left = p->edge[j + 1] - end;
         const oit_bands_u64 rest = p->load[j] * left / width;
         if (rest <= room)
         {
            room -= rest;
            end = p->edge[j + 1];
            j++;
            continue;
         }
         end += (unsigned)(room * width / p->load[j]);
         break;
      }
      /* (a band is never empty: a piece fuller than a band takes a part at least) */
      if (end <= pos)
         end = pos + 1;
      if (count >= max)
         return max + 1;
      if (edge != NULL)
         edge[count] = end;
      count++;
      pos = end;
      while (j < p->n && p->edge[j + 1] <= pos)
         j++;
   }
   return count;
}

/* @k's next frames in @n bands, the fullest band of @p as empty as it can be */
static INLINE void oit_bands_spread(oit_bands_kind_t *k, const oit_bands_profile_t *p, unsigned n)
{
   oit_bands_u64 lo = 0, hi = 0, load[OIT_BANDS_MAX];
   unsigned i, count;
   for (i = 0; i < p->n; i++)
      hi += p->load[i];
   /* the least band load @n bands can do with */
   while (lo < hi)
   {
      const oit_bands_u64 mid = lo + (hi - lo) / 2;
      if (oit_bands_cut(p, mid, NULL, n) <= n)
         hi = mid;
      else
         lo = mid + 1;
   }
   count = oit_bands_cut(p, lo, &k->edge[1], n);
   k->edge[0] = 0;
   /* and the bands left over cut the fullest in two (the tallest, when none has any) */
   for (i = 0; i < count; i++)
      load[i] = oit_bands_load_to(p, k->edge[i + 1]) - oit_bands_load_to(p, k->edge[i]);
   while (count < n)
   {
      unsigned best = count, at;
      for (i = 0; i < count; i++)
         if (k->edge[i + 1] - k->edge[i] >= 2 && (best == count || load[i] > load[best]
               || (load[i] == load[best] && k->edge[i + 1] - k->edge[i] > k->edge[best + 1] - k->edge[best])))
            best = i;
      if (best == count)
         break;
      at = k->edge[best] + (k->edge[best + 1] - k->edge[best]) / 2;
      if (load[best] != 0)
      {
         /* where half of its load is */
         const oit_bands_u64 half = oit_bands_load_to(p, k->edge[best]) + load[best] / 2;
         unsigned a = k->edge[best] + 1, z = k->edge[best + 1] - 1;
         while (a < z)
         {
            const unsigned m = a + (z - a) / 2;
            if (oit_bands_load_to(p, m) >= half)
               z = m;
            else
               a = m + 1;
         }
         at = a;
      }
      memmove(&k->edge[best + 2], &k->edge[best + 1], (count - best) * sizeof(k->edge[0]));
      memmove(&load[best + 1], &load[best], (count - best) * sizeof(load[0]));
      k->edge[best + 1] = at;
      load[best] = oit_bands_load_to(p, at) - oit_bands_load_to(p, k->edge[best]);
      load[best + 1] -= load[best];
      count++;
   }
   k->n = count;
}

/* What the frame last drawn in @slot counted: @written counts, @per_band
 * of them each band in the order of its bands (the largest of a band's
 * counts its own), the fragments a render pass of the band asked for,
 * with room for @room. Its kind's next bands; 1 if as many changed.
 *
 * A band's count is shared out among its cells as the cells had it before
 * (fifteen sixteenths of it; a sixteenth evenly, for fragments that moved), so
 * bands cut in other places frame after frame tell, between them, where
 * in a band its fragments are. */
static INLINE int oit_bands_count(oit_bands_t *b, unsigned slot, const unsigned *counts, unsigned written, unsigned room)
{
   oit_bands_frame_t *f = &b->slot[slot];
   oit_bands_kind_t *k = &b->kind[f->rtt ? 1 : 0];
   const unsigned was = k->n;
   const unsigned per = f->per_band != 0 ? f->per_band : 1;
   double cell[OIT_BANDS_CELLS], load[OIT_BANDS_MAX];
   unsigned char over[OIT_BANDS_CELLS];
   unsigned edge[OIT_BANDS_MAX + 1];
   oit_bands_profile_t p, plain;
   oit_bands_u64 total = 0, most, known = 0, grow = 0;
   unsigned i, j, w, need, plain_need;

   if (f->n == 0 || written == 0 || f->height == 0)
      return 0;
   if (room == 0)
      room = 1;
   for (i = 0; i < f->n; i++)
   {
      unsigned c = 0;
      int seen = 0;
      for (w = i * per; w < (i + 1) * per && w < written; w++)
      {
         if (counts[w] > c)
            c = counts[w];
         seen = 1;
      }
      /* (a band whose counts did not fit in the slot: as full as the fullest, below) */
      load[i] = seen ? (double)c : -1.0;
      if (seen && c > known)
         known = c;
      edge[i] = (unsigned)((oit_bands_u64)f->top[i] * OIT_BANDS_UNIT / f->height);
   }
   edge[f->n] = OIT_BANDS_UNIT;

   /* The cells */
   memset(cell, 0, sizeof(cell));
   memset(over, 0, sizeof(over));
   for (i = 0; i < f->n; i++)
   {
      const unsigned a = edge[i], z = edge[i + 1];
      const double width = (double)(z - a);
      double had = 0.0;
      if (z <= a)
         continue;
      if (load[i] < 0.0)
         load[i] = (double)known;
      total += (oit_bands_u64)load[i];
      for (j = a / OIT_BANDS_CELL; j * OIT_BANDS_CELL < z; j++)
      {
         const unsigned lo = a > j * OIT_BANDS_CELL ? a : j * OIT_BANDS_CELL;
         const unsigned hi = z < (j + 1) * OIT_BANDS_CELL ? z : (j + 1) * OIT_BANDS_CELL;
         had += k->cell[j] * (hi - lo) / OIT_BANDS_CELL;
      }
      for (j = a / OIT_BANDS_CELL; j * OIT_BANDS_CELL < z; j++)
      {
         const unsigned lo = a > j * OIT_BANDS_CELL ? a : j * OIT_BANDS_CELL;
         const unsigned hi = z < (j + 1) * OIT_BANDS_CELL ? z : (j + 1) * OIT_BANDS_CELL;
         const double even = (hi - lo) / width;
         if (k->known && had > 0.0)
            cell[j] += load[i] * (0.9375 * k->cell[j] * (hi - lo) / OIT_BANDS_CELL / had + 0.0625 * even);
         else
            cell[j] += load[i] * even;
         if (load[i] > (double)room)
            over[j] = 1;
      }
   }
   memcpy(k->cell, cell, sizeof(cell));
   k->known = 1;

   /* The fragments growing: taken to grow as fast till the next frame of
    * the kind is drawn, at most twice as many (in 256ths); not from a
    * picture of another size */
   if (k->total != 0 && total > k->total && f->seq > k->total_seq && k->total_height == f->height)
   {
      const unsigned apart = f->seq - k->total_seq;
      const unsigned ahead = k->seq + 1 - f->seq;
      /* (a frame's growth, and the frames ahead's) */
      const oit_bands_u64 step = 256 + (total - k->total) * 256 / k->total / apart;
      oit_bands_u64 g = 256;
      for (i = 0; i < ahead && g < 512; i++)
         g = g * step / 256;
      grow = (g < 512 ? g : 512) - 256;
   }
   if (f->seq > k->total_seq || k->total == 0)
   {
      k->total = total;
      k->total_seq = f->seq;
      k->total_height = f->height;
   }
   p.n = plain.n = OIT_BANDS_CELLS;
   for (j = 0; j < OIT_BANDS_CELLS; j++)
   {
      p.edge[j] = plain.edge[j] = j * OIT_BANDS_CELL;
      plain.load[j] = (oit_bands_u64)(cell[j] + 0.999);
      /* (a band without room for its fragments may have had them all in some of its rows) */
      p.load[j] = over[j] ? 2 * plain.load[j] : plain.load[j];
      p.load[j] += p.load[j] * grow / 256;
   }
   p.edge[OIT_BANDS_CELLS] = plain.edge[OIT_BANDS_CELLS] = OIT_BANDS_UNIT;

   most = (oit_bands_u64)room - room / 5;
   if (most == 0)
      most = 1;
   need = oit_bands_cut(&p, most, NULL, OIT_BANDS_MAX);
   plain_need = oit_bands_cut(&plain, most, NULL, OIT_BANDS_MAX);
   if (need > OIT_BANDS_MAX)
      need = OIT_BANDS_MAX;
   if (plain_need > OIT_BANDS_MAX)
      plain_need = OIT_BANDS_MAX;
   if (plain_need >= k->held)
   {
      k->held = plain_need;
      k->roomy = 0;
   }
   else if (++k->roomy >= OIT_BANDS_ROOMY)
   {
      k->held = plain_need;
      k->roomy = 0;
   }
   oit_bands_spread(k, &p, need > k->held ? need : k->held);
   return k->n != was;
}

/* A frame about to be drawn in @slot, of @height rows, a render to a
 * texture if @rtt, whose bands each leave @per_band counts: the bands it
 * is drawn in (oit_bands_top()), which the slot keeps for its counts */
static INLINE unsigned oit_bands_begin(oit_bands_t *b, unsigned slot, int rtt, unsigned height, unsigned per_band)
{
   oit_bands_kind_t *k = &b->kind[rtt ? 1 : 0];
   oit_bands_frame_t *f = &b->slot[slot];
   unsigned i, n = 0;
   if (height == 0)
      height = 1;
   f->rtt = rtt ? 1u : 0u;
   f->seq = ++b->kind[rtt ? 1 : 0].seq;
   f->height = height;
   f->per_band = per_band;
   f->top[0] = 0;
   for (i = 1; i <= k->n; i++)
   {
      const unsigned row = i == k->n ? height
            : (unsigned)(((oit_bands_u64)k->edge[i] * height + OIT_BANDS_UNIT / 2) / OIT_BANDS_UNIT);
      /* (bands of no rows at this height left out) */
      if (row > f->top[n])
         f->top[++n] = row;
   }
   f->n = n;
   return n;
}

/* The first row of band @i of the frame in @slot, and (@i = its bands) the end */
static INLINE unsigned oit_bands_top(const oit_bands_t *b, unsigned slot, unsigned i)
{
   return b->slot[slot].top[i];
}

#endif
