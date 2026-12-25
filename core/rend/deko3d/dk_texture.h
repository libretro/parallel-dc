#ifndef DK_TEXTURE_H
#define DK_TEXTURE_H
/* The deko3d renderer's textures: images of a pool made when it starts
 * (rend/tex_pool.h), handed out to the texture cache's textures. */
#include "dk_context.h"
#include "rend/TexCache.h"
#include "rend/texdecode.h"
#include "rend/tex_pool.h"

RETRO_BEGIN_DECLS

/* The pool's formats: by what a texel takes, as an image of 16 bits is
 * read in any of the 16-bit formats, through a descriptor for each */
enum { DK_POOL_16, DK_POOL_32, DK_POOL_8, DK_POOL_TARGET, DK_POOL_FORMATS };

/* How the texels lie: TEX_TYPE_*, or the PowerVR's own order of bits (a
 * planar texture copied as it is) */
enum { DK_VIEW_565, DK_VIEW_5551, DK_VIEW_4444, DK_VIEW_1555_PVR, DK_VIEW_4444_PVR, DK_VIEWS_16 };

typedef struct dk_image dk_image;
struct dk_image
{
	TexPoolEntry entry;
	DkImage image;
	dk_memory memory;	/* its own, for a shape the pool does not have */
	u32 width, height, levels;
	u32 format;			/* DK_POOL_* */
	u32 descriptor;		/* the first of its descriptors */
	bool own;			/* this is memory of its own, not one of the pool's */
	dk_image *all;
	dk_image *next_loose;
};

typedef struct dk_texture
{
	texcache_data base;
	dk_image *image;
	u32 view;			/* which of the image's descriptors */
	/* A render to this texture is drawn into this other image, and the two
	 * change places when it is done: it may be drawn with itself */
	dk_image *spare;
	/* Texels being converted in place, for the upload that follows */
	u8 *upload;
	DkGpuAddr upload_gpu;
} dk_texture;

static INLINE u32 dk_texture_descriptor(const dk_texture *t)
{
	return t->image->descriptor + t->view;
}

bool dk_textures_init(void);
void dk_textures_term(void);

dk_texture *dk_texcache_get(u32 tsp, u32 tcw, int area);
void dk_texcache_cleanup(void);
void dk_texcache_clear(void);

/* An image of the pool's, or one made where it has none of the shape; NULL
 * if there is no memory. Given back, it can be used again at once: the
 * GPU does what it is asked in order. */
dk_image *dk_image_take(u32 format, u32 width, u32 height, u32 levels);
void dk_image_give(dk_image *image);
/* RGBA8 texels copied to the whole of an image's level 0 */
bool dk_image_write(dk_image *image, const u8 *rgba);

/* The texture's spare made the texture, and the image it had given back */
void dk_texture_swap_with_spare(dk_texture *t);

/* @width by @height of @image from (@x, @y), R G B A: waits for the GPU.
 * Good until the next read. NULL if it could not be. */
const u8 *dk_read_image(const DkImage *image, u32 x, u32 y, u32 width, u32 height);

/* The renderer's side of rend/rtt_watch.h */
void dk_rtt_supersede(u32 addr, u32 x0, u32 y0, u32 width, u32 height);
void dk_rtt_watch(dk_texture *texture, u32 addr, u32 x0, u32 y0, u32 width, u32 height);

RETRO_END_DECLS

#endif
