#ifndef MTL_OIT_H
#define MTL_OIT_H
/* The memory of the per-pixel renderer: each pixel's list of the
 * translucent fragments on it, which a pass keeps as it draws them and one
 * after it sorts and blends (metal/oit_lists.glsl, docs/metal.md). What is
 * drawn, and in which passes, is mtl_renderer.c's. */
#include "mtl_context.h"

RETRO_BEGIN_DECLS

/* For pictures of this size, and @samples a pixel, of which each has
 * fragments of its own; made with the renderer or a new size. The buffer's
 * size is rend/oit_size.h's. False where it cannot be. */
bool mtl_oit_make(u32 width, u32 height, u32 samples, u32 rtt_scale);
void mtl_oit_term(void);
/* Whether there are lists, for a picture of this many pixels */
bool mtl_oit_has_room(u32 width, u32 height);

/* A render begun, of @height rows and @passes passes with lists: how many
 * bands it is drawn in, one after the other (rend/oit_bands.h), so that the
 * fragments of each have room; 0 where its polygons' words have none. The
 * polygons are pvrrc's, and @width the row's pixels. */
u32 mtl_oit_begin(bool rtt, u32 width, u32 height, u32 passes);
u32 mtl_oit_band_top(u32 band);
/* Before a pass that keeps fragments (none is open): none are kept yet */
void mtl_oit_reset(void);
/* ...and where the pixels were put together by each sample, whose function
 * does not leave them empty for the next as the others do */
void mtl_oit_empty(void);
/* After it: how many there were, for the bands of the frames after */
void mtl_oit_count(void);
/* What the shaders read and write, to the pass that is open */
void mtl_oit_bind(void);

RETRO_END_DECLS

#endif
