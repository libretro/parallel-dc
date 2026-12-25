/* The per-pixel renderers' layers.
 *
 * A game's fade is one flat translucent rectangle over the whole screen,
 * the last polygon of the translucent list. Kept in the per-pixel lists it
 * is a fragment more for every pixel of the picture. A renderer (Vulkan's
 * and OpenGL 4's) can draw such a polygon in its last pass instead, each
 * of its fragments putting its pixel together: the pixel's list, and the
 * polygon's own fragment where the list would have had it.
 *
 * That is the same picture only for a polygon this header takes:
 *  - the last translucent polygon of a sorted render pass. Its fragment
 *    would be the head of its pixel's list, the first of the fragments
 *    read, and so one of those kept where a pixel has more than are read:
 *    put first, with the list read after it up to the same count, the same
 *    fragments are sorted, and no other has its depth and polygon number;
 *  - one strip of four vertices, a rectangle along the axes at one depth:
 *    its two triangles share an edge and lie either side of it, so a pixel
 *    has one fragment of it at most;
 *  - with no texture, no fog, no second volume, no shadow, no clipping
 *    inside a rectangle, and blended with the picture, not the second
 *    accumulation buffer: its colour then needs nothing but its vertices;
 *  - of one colour, or flat shaded;
 *  - a quarter of the screen at least: a smaller one saves little.
 * oit_layer_find() finds a pass's, with no translucent modifier volumes in
 * it (they change kept fragments), and none in a render to a texture. The
 * renderer adds what is its own (no SSAA).
 *
 * The parameter's words are tested here for the parse's polygons and for
 * the header pass's (ta_gpu_prepare(), TA_GPU_LAYER), the corners by what
 * each has of them. */
#ifndef REND_OIT_LAYER_H
#define REND_OIT_LAYER_H

#include <string.h>
#include "types.h"
#include "hw/pvr/ta_ctx.h"
#include "hw/pvr/ta_words.h"

/* The header pass's mark on a draw group that is a layer (TA_GPU_LAYER):
 * a reserved bit of the control word, next to PVR_PCW_SINGLE_RATE
 * (rend/tile/pvr_tile.h). Never in the GPU's tables. */
#define OIT_PCW_LAYER 0x00000200u

/* the least of the 640 by 480 screen a layer covers */
#define OIT_LAYER_MIN_AREA (640.f * 480.f / 4.f)

/* By its parameter: the control word, the shading words (@tsp1 and @tcw1
 * all ones without a second volume) and the clipping word */
static INLINE bool oit_layer_param(u32 pcw, u32 tsp, u32 tsp1, u32 tcw1, u32 tileclip)
{
	return TAW_GET(pcw, PCW_Texture) == 0
		&& TAW_GET(pcw, PCW_Shadow) == 0
		&& TAW_GET(pcw, PCW_Volume) == 0
		&& tsp1 == 0xFFFFFFFFu && tcw1 == 0xFFFFFFFFu
		&& TAW_GET(tsp, TSP_FogCtrl) == 2
		&& TAW_GET(tsp, TSP_SrcSelect) == 0
		&& TAW_GET(tsp, TSP_DstSelect) == 0
		&& (tileclip >> 28) != 3;
}

static INLINE float oit_layer_span(float a, float b, float most)
{
	const float lo = a < b ? a : b, hi = a < b ? b : a;
	return (hi < most ? hi : most) - (lo > 0.f ? lo : 0.f);
}

/* By its four corners, in the strip's order: x, y and depth of each as the
 * game sent them. (A comparison with a NaN is false: such corners are not
 * a layer's.) */
static INLINE bool oit_layer_corners(const float *a, const float *b, const float *c, const float *d)
{
	const float w = oit_layer_span(a[0], d[0], 640.f), h = oit_layer_span(a[1], d[1], 480.f);
	if (!(a[2] == b[2] && a[2] == c[2] && a[2] == d[2]))
		return false;
	if (!(a[0] != d[0] && a[1] != d[1]))
		return false;
	if (!((b[0] == a[0] && b[1] == d[1] && c[0] == d[0] && c[1] == a[1])
			|| (b[0] == d[0] && b[1] == a[1] && c[0] == a[0] && c[1] == d[1])))
		return false;
	return w > 0.f && h > 0.f && w * h >= OIT_LAYER_MIN_AREA;
}

/* No layer, in a render pass */
#define OIT_NO_LAYER 0xFFFFFFFFu
/* render passes of a frame looked for one in */
#define OIT_LAYER_PASSES 16

/* The layer of a render pass of @rc, the one after @previous (its end; all
 * nought before the first), its place in the translucent list, or
 * OIT_NO_LAYER: the last polygon the pass draws of it. Of a frame decoded
 * on the GPU, the header pass's mark, where it was asked for one (@marked);
 * of a parsed one, its words and its vertices. */
static INLINE u32 oit_layer_find(const rend_context *rc, bool marked, const RenderPass *previous, const RenderPass *pass)
{
	const PolyParam *tr = TA_LIST_HEAD(rc->global_param_tr, PolyParam);
	const PolyParam *pp;
	const Vertex *v;
	const u32 *idx;
	u32 i = pass->tr_count, k;
	if (rc->isRTT || !pass->autosort
			|| (pass->mv_op_tr_shared ? pass->mvo_count != previous->mvo_count : pass->mvo_tr_count != previous->mvo_tr_count))
		return OIT_NO_LAYER;
	while (i > previous->tr_count && tr[i - 1].count <= 2)
		i--;
	if (i == previous->tr_count)
		return OIT_NO_LAYER;
	pp = &tr[--i];
	if (pp->count != 4)
		return OIT_NO_LAYER;
	if (rc->gpu)
		return marked && (pp->pcw & OIT_PCW_LAYER) != 0 ? i : OIT_NO_LAYER;
	if (!oit_layer_param(pp->pcw, pp->tsp, pp->tsp1, pp->tcw1, pp->tileclip))
		return OIT_NO_LAYER;
	idx = TA_LIST_HEAD(rc->idx, u32) + pp->first;
	v = TA_LIST_HEAD(rc->verts, Vertex) + idx[0];
	for (k = 1; k < 4; k++)
		if (idx[k] != idx[0] + k || (TAW_GET(pp->pcw, PCW_Gouraud) && memcmp(v[k].col, v[0].col, sizeof(v[0].col)) != 0))
			return OIT_NO_LAYER;
	return oit_layer_corners(&v[0].x, &v[1].x, &v[2].x, &v[3].x) ? i : OIT_NO_LAYER;
}

#endif
