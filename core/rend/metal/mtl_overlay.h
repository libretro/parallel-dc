#ifndef MTL_OVERLAY_H
#define MTL_OVERLAY_H
/* The VMUs' screens and the light guns' crosshairs, over the picture. */
#include "mtl_texture.h"

RETRO_BEGIN_DECLS

/* Images for all of them: none is made in a frame */
bool mtl_overlay_init(void);
void mtl_overlay_term(void);
/* Their pictures copied, those that changed: before the frame is drawn */
void mtl_overlay_prepare(void);
bool mtl_overlay_shown(void);	/* whether there is anything to draw */
void mtl_overlay_draw(void);

RETRO_END_DECLS

#endif
