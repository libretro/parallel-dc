#ifndef MTL_HDR_H
#define MTL_HDR_H
/* The HDR output with Metal (rend/hdr/): the picture handed to the
 * frontend goes through the Display Transform into one of the format the
 * frontend took, and that is handed over in its place. The renderer draws
 * as it always has; the 24-bit output never comes here. The Vulkan
 * renderer's shaders (hdr_encode.frag, hdr_post.frag, hdr_bloom.frag) as
 * passes of their own, as Direct3D 11's encoder has them. */
#include "mtl_context.h"

RETRO_BEGIN_DECLS

/* With the context, where the frontend took the HDR output
 * (hdr_output.format): the pipeline states and the tables' textures. False
 * where they could not be made: the picture goes out as 24-bit. */
bool mtl_hdr_init(void);
void mtl_hdr_term(void);
/* Between frames: what the post effects draw into, for pictures of this
 * size, where the options have them on */
void mtl_hdr_prepare(u32 width, u32 height);
/* @p's picture encoded into its hdr, in the commands being recorded */
void mtl_hdr_encode(mtl_picture *p);

RETRO_END_DECLS

#endif
