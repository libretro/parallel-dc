#ifndef MTL_TEXTURE_H
#define MTL_TEXTURE_H
/* The Metal renderer's textures: images of a pool made when it starts
 * (rend/tex_pool.h), handed out to the texture cache's textures. */
#include "mtl_context.h"
#include "rend/TexCache.h"
#include "rend/texdecode.h"
#include "rend/tex_pool.h"

RETRO_BEGIN_DECLS

/* The pool's formats: the cache's types of texel (TEX_TYPE_*), and
 * pictures rendered to. The 16-bit ones are an Apple GPU's: another makes
 * those textures 32-bit (tex_force_32bit()). */
enum { MTL_POOL_565, MTL_POOL_5551, MTL_POOL_4444, MTL_POOL_32, MTL_POOL_8, MTL_POOL_TARGET, MTL_POOL_FORMATS };

typedef struct mtl_image mtl_image;
struct mtl_image
{
	TexPoolEntry entry;
	void *texture;
	u32 width, height, levels;
	u32 format;			/* MTL_POOL_* */
	bool odd;			/* of a shape the pool does not have */
	bool own;			/* this is memory of its own, not one of the pool's */
	mtl_image *all;
	mtl_image *next_loose;
};

typedef struct mtl_texture
{
	texcache_data base;
	mtl_image *image;
	/* A render to this texture is drawn into this other image, and the two
	 * change places when it is done: it may be drawn with itself */
	mtl_image *spare;
	/* Texels being converted in place, for the upload that follows */
	mtl_span upload;
} mtl_texture;

bool mtl_textures_init(void);
void mtl_textures_term(void);

mtl_texture *mtl_texcache_get(u32 tsp, u32 tcw, int area);
void mtl_texcache_cleanup(void);
void mtl_texcache_clear(void);

/* An image of the pool's, or one made where it has none of the shape; NULL
 * if there is no memory. Given back, it can be used again at once: the
 * GPU does what it is asked in order. */
mtl_image *mtl_image_take(u32 format, u32 width, u32 height, u32 levels);
void mtl_image_give(mtl_image *image);
/* Whether the pool has pictures of this size to be rendered to */
bool mtl_pool_has_target(u32 width, u32 height);
/* RGBA8 texels copied to the whole of an image's level 0 */
bool mtl_image_write(mtl_image *image, const u8 *rgba);

/* The texture's spare made the texture, and the image it had given back */
void mtl_texture_swap_with_spare(mtl_texture *t);

/* @width by @height of @texture from (@x, @y), R G B A: waits for the GPU.
 * Good until the next read. NULL if it could not be. */
const u8 *mtl_read_image(void *texture, u32 x, u32 y, u32 width, u32 height);

/* The renderer's side of rend/rtt_watch.h */
void mtl_rtt_supersede(u32 addr, u32 x0, u32 y0, u32 width, u32 height);
void mtl_rtt_watch(mtl_texture *texture, u32 addr, u32 x0, u32 y0, u32 width, u32 height);

RETRO_END_DECLS

#endif
