#ifndef MTL_TA_H
#define MTL_TA_H
/* GPU-side TA processing with Metal: a frame's vertices, indices and
 * modifier volume triangles made by the kernels of rend/ta_gpu.h from the
 * blocks the game sent, and drawn from there, as vulkan/vk_ta_decoder.h has
 * it for Vulkan. docs/metal.md says what is otherwise. */
#include "mtl_context.h"
#include "hw/pvr/ta_ctx.h"

RETRO_BEGIN_DECLS

/* Made, or let go of, as the option says (@wanted): with the renderer, and
 * between frames when the option changes, which waits for the GPU. Where it
 * cannot be made frames are parsed on the CPU. */
void mtl_ta_setup(bool wanted);
void mtl_ta_term(void);

/* Before a frame is parsed: @ctx made ready to be drawn from what the GPU
 * makes of it, and that recorded. False: it is to be parsed; else @drawn is
 * whether it has anything to draw. */
bool mtl_ta_decode(TA_context *ctx, bool *drawn);

/* Of a render of such a frame (pvrrc.gpu), before its first pass: room for
 * its vertex constants, whose depth_scale the GPU writes. False without. */
bool mtl_ta_begin_render(mtl_span *constants);
/* What it is drawn from: its vertices, indices, volumes, and the indices of
 * its sorted translucent triangles. Asked for after the last thing that may
 * read a texture back: nothing is submitted between this and the render. */
void mtl_ta_geometry(mtl_span *vertices, mtl_span *indices, mtl_span *modvols, mtl_span *sorted);

/* A draw group drawn: an opaque or punch-through one by its place among
 * the commands (PolyParam::first), or @again for its shadows; and
 * translucent strips that are not sorted by their polygon's number */
void mtl_ta_draw(u32 first, bool again);
void mtl_ta_draw_translucent(u32 poly);

RETRO_END_DECLS

#endif
