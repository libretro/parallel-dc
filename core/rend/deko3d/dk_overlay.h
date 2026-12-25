#ifndef DK_OVERLAY_H
#define DK_OVERLAY_H
/* The VMUs' screens and the light guns' crosshairs, over the picture. */
#include "dk_texture.h"

RETRO_BEGIN_DECLS

/* Images for all of them: none is made in a frame */
bool dk_overlay_init(void);
void dk_overlay_term(void);
/* Their pictures copied, those that changed: before the frame is drawn */
void dk_overlay_prepare(void);
void dk_overlay_draw(void);

RETRO_END_DECLS

#endif
