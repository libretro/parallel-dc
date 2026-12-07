/* The polygons a band of a frame drawn in bands (rend/oit_bands.h) can do
 * without: the per-pixel renderers draw every polygon once a band, cut to
 * the band by the scissor, and one whose vertices are all above or below
 * the band leaves its pixels as they are - it is not drawn there.
 *
 * Of a frame whose geometry is the processor's (TA processing on the CPU):
 * each polygon's rows, from its vertices' (the renderer's matrix to
 * pixels, xform's), worked out once a frame drawn in bands. A polygon
 * keeps every band when a vertex is not a number, or is at or behind the
 * eye (z <= 0: its position's w, 1/z, is negative or infinite, and what is
 * drawn of it is not between its vertices on the picture); and two rows
 * more either side, for rounding and for the temporal upscaler's jitter.
 * A frame decoded on the GPU has no geometry here: every polygon is drawn
 * in every band.
 *
 * The rows, a word a polygon, are made at the renderer's start
 * (oit_cull_init()), as many as OIT_CULL_POLYS: a frame with more draws
 * the rest in every band. Nothing is allocated during play. C89. */
#ifndef REND_OIT_CULL_H
#define REND_OIT_CULL_H

#include <stdlib.h>
#include "hw/pvr/ta_ctx.h"
#include "rend/xform.h"
#include <retro_inline.h>

#define OIT_CULL_POLYS 65536u
/* (a polygon's rows that every band has) */
#define OIT_CULL_ALL 0xFFFF0000u

typedef struct oit_cull
{
	u32 *rows;		/* a polygon's: its first row, and its last << 16 */
	u32 first[3];		/* where the opaque, punch-through and translucent lists' start */
	u32 used;		/* polygons with rows: none when the frame is drawn whole, or decoded on the GPU */
} oit_cull_t;

static INLINE bool oit_cull_init(oit_cull_t *c)
{
	c->used = 0;
	if (c->rows == NULL)
		c->rows = (u32 *)malloc(OIT_CULL_POLYS * sizeof(u32));
	return c->rows != NULL;
}

static INLINE void oit_cull_term(oit_cull_t *c)
{
	free(c->rows);
	c->rows = NULL;
	c->used = 0;
}

/* A row, clamped to what a word's half holds */
static INLINE u32 oit_cull_row(float r)
{
	return r <= 0.f ? 0u : r >= 65535.f ? 65535u : (u32)r;
}

static INLINE u32 oit_cull_poly(const PolyParam *pp, const u32 *idx, const Vertex *verts, const xform *toPixels)
{
	float lo = 1e30f, hi = -1e30f, a, b;
	u32 i;
	for (i = 0; i < pp->count; i++)
	{
		const Vertex *v = &verts[idx[pp->first + i]];
		/* (not a number, infinite, or at or behind the eye: every band) */
		if (!(v->z > 0.f) || v->z - v->z != 0.f || v->y - v->y != 0.f || v->x - v->x != 0.f)
			return OIT_CULL_ALL;
		if (v->y < lo)
			lo = v->y;
		if (v->y > hi)
			hi = v->y;
	}
	if (pp->count == 0)
		return 0;
	a = toPixels->sy * lo + toPixels->ty;
	b = toPixels->sy * hi + toPixels->ty;
	if (a > b)
	{
		const float t = a;
		a = b;
		b = t;
	}
	return oit_cull_row(a - 2.f) | (oit_cull_row(b + 3.f) << 16);
}

/* The frame of @rc, drawn in bands: its polygons' rows, @toPixels taking a
 * vertex to the rows the bands are of */
static INLINE void oit_cull_frame(oit_cull_t *c, const rend_context *rc, const xform *toPixels)
{
	const PolyParam *lists[3];
	const u32 *idx = TA_LIST_HEAD(rc->idx, u32);
	const Vertex *verts = TA_LIST_HEAD(rc->verts, Vertex);
	u32 counts[3], l, n = 0;
	c->used = 0;
	if (c->rows == NULL || rc->gpu)
		return;
	lists[0] = TA_LIST_HEAD(rc->global_param_op, PolyParam);
	lists[1] = TA_LIST_HEAD(rc->global_param_pt, PolyParam);
	lists[2] = TA_LIST_HEAD(rc->global_param_tr, PolyParam);
	counts[0] = (u32)TA_LIST_USED(rc->global_param_op, PolyParam);
	counts[1] = (u32)TA_LIST_USED(rc->global_param_pt, PolyParam);
	counts[2] = (u32)TA_LIST_USED(rc->global_param_tr, PolyParam);
	for (l = 0; l < 3; l++)
	{
		u32 i;
		c->first[l] = n;
		for (i = 0; i < counts[l] && n < OIT_CULL_POLYS; i++)
			c->rows[n++] = oit_cull_poly(&lists[l][i], idx, verts, toPixels);
	}
	c->used = n;
}

/* Whether polygon @index of list @listType has no row from @top to
 * before @bottom */
static INLINE bool oit_cull_skip(const oit_cull_t *c, u32 listType, u32 index, u32 top, u32 bottom)
{
	const u32 l = listType == ListType_Opaque ? 0 : listType == ListType_Punch_Through ? 1 : 2;
	u32 at, rows;
	if (c->used == 0)
		return false;
	at = c->first[l] + index;
	/* (beyond the rows made, or of the next list's: drawn) */
	if (at >= c->used || (l < 2 && at >= c->first[l + 1]))
		return false;
	rows = c->rows[at];
	return (rows & 0xFFFFu) >= bottom || (rows >> 16) < top;
}

#endif
