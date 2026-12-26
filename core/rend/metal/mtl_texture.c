#define PVR_REGS_FOR_RENDERER	/* see hw/pvr/pvr_regs.h */
/* See mtl_texture.h */
/* (snprintf(), which a C89 compile of the C library's headers leaves out) */
#if !defined(_MSC_VER) && !defined(_DEFAULT_SOURCE)
#define _DEFAULT_SOURCE
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mtl_texture.h"
#include "rend/rtt_watch.h"
#include "rend/tex_map.h"
#include "rend/texdecode.h"
#include "hw/pvr/pvr_regs.h"
#include "hw/pvr/pvr_mem.h"

static const texcache_ops mtl_texture_ops;

/* ---- The pool ---- */

static const char * const pool_names[MTL_POOL_FORMATS] = { "565", "5551", "4444", "8888", "8-bit", "8888 rendered to" };
static const u32 pool_texel[MTL_POOL_FORMATS] = { 2, 2, 2, 4, 1, 4 };
static const u32 pool_format[MTL_POOL_FORMATS] = { MTLC_B5G6R5, MTLC_A1BGR5, MTLC_ABGR4, MTLC_RGBA8, MTLC_R8, MTLC_RGBA8 };

/* Images of shapes the pool does not have (replaced textures, scaled ones)
 * that nothing uses, kept to be used again: this many */
#define LOOSE_MOST 32

static struct
{
	tex_pool_book_t book;
	bool ready;
	/* the images' own words, for those made at the start and as many made
	 * later as a game may ask for */
	mtl_image *images;
	u32 image_count, images_used;
	mtl_image *all;
	mtl_image *loose;
	u32 loose_count;
} pool;
#define IMAGES_LATE 512

/* (one of the pool's words is only good for one image) */
static void image_free(mtl_image *image)
{
	mtlc_release(&image->texture);
	if (image->own)
		free(image);
}

static mtl_image *image_make(u32 format, u32 width, u32 height, u32 levels, bool odd)
{
	mtl_image *image;
	if (pool.images_used < pool.image_count)
		image = &pool.images[pool.images_used];
	else if ((image = (mtl_image *)calloc(1, sizeof(*image))) == NULL)
		return NULL;
	else
		image->own = true;
	image->width = width;
	image->height = height;
	image->levels = levels;
	image->format = format;
	image->odd = odd;
	image->texture = mtlc_texture_new(pool_format[format], width, height, levels, true);
	if (image->texture == NULL)
	{
		image_free(image);
		return NULL;
	}
	if (!image->own)
		pool.images_used++;
	image->all = pool.all;
	pool.all = image;
	return image;
}

static mtl_image *pool_make(int cls, bool late)
{
	const u32 format = tex_pool_format(cls), width = tex_pool_width(cls), height = tex_pool_height(cls);
	mtl_image *image = image_make(format, width, height, tex_pool_mips(cls) ? 1 + bitscanrev(width) : 1, false);
	if (image == NULL)
	{
		WARN_LOG(RENDERER, "Metal: texture pool: a %ux%u %s image could not be made\n", width, height, pool_names[format]);
		return NULL;
	}
	tex_pool_made(&pool.book, &image->entry, cls, tex_pool_bytes(cls, pool_texel[format]), late, pool_names[format]);
	return image;
}

bool mtl_pool_has_target(u32 width, u32 height)
{
	const int cls = tex_pool_class(MTL_POOL_TARGET, width, height, false);
	const mtl_image *image;
	if (cls >= 0)
		for (image = pool.all; image != NULL; image = image->all)
			if (image->format == MTL_POOL_TARGET && image->width == width && image->height == height)
				return true;
	return false;
}

static bool pool_init(void)
{
	/* how much games use them, in eighths of what they use 565 */
	static const u32 use[MTL_POOL_FORMATS] = { 8, 6, 6, 4, 2, 0 };
	static const u8 kind[MTL_POOL_FORMATS] = { 0, 0, 0, 0, 0, TEX_POOL_TARGETS };
	static u32 counts[TEX_POOL_CLASSES];
	u32 have[MTL_POOL_FORMATS];
	u64 bytes;
	u32 i;
	int c;
	tex_pool_reset(&pool.book, 1);
	/* (the 16-bit ones on a GPU that has them; what they are used goes to
	 * the 32-bit ones on another) */
	for (i = 0; i < MTL_POOL_FORMATS; i++)
		have[i] = pool_texel[i] == 2 && !mtlc.tiled ? 0 : pool_texel[i];
	bytes = tex_pool_plan(&mtlc.vram_budget, have, use, kind, MTL_POOL_FORMATS, counts, texcache_upscale_factor(),
			settings.rend.MaxFilteredTextureSize,
			settings.rend.RenderToTextureUpscale > 1 ? settings.rend.RenderToTextureUpscale : 1);
	pool.image_count = IMAGES_LATE;
	for (c = 0; c < TEX_POOL_CLASSES; c++)
		pool.image_count += counts[c];
	pool.images = (mtl_image *)calloc(pool.image_count, sizeof(mtl_image));
	if (pool.images == NULL)
		return false;
	for (c = 0; c < TEX_POOL_CLASSES; c++)
		for (i = 0; i < counts[c]; i++)
		{
			mtl_image *image = pool_make(c, false);
			if (image == NULL)
				return false;
			tex_pool_give(&pool.book, &image->entry);
		}
	pool.ready = true;
	NOTICE_LOG(RENDERER, "Metal: texture pool of %u images, %u MB\n", pool.book.made, (u32)(bytes >> 20));
	return true;
}

static void pool_term(void)
{
	if (pool.ready)
		tex_pool_summary(&pool.book, "Metal");
	while (pool.all != NULL)
	{
		mtl_image *next = pool.all->all;
		image_free(pool.all);
		pool.all = next;
	}
	free(pool.images);
	memset(&pool, 0, sizeof(pool));
}

static mtl_image *loose_take(u32 format, u32 width, u32 height, u32 levels)
{
	mtl_image **p, *image;
	for (p = &pool.loose; *p != NULL; p = &(*p)->next_loose)
		if ((*p)->format == format && (*p)->width == width && (*p)->height == height && (*p)->levels == levels)
		{
			image = *p;
			*p = image->next_loose;
			pool.loose_count--;
			return image;
		}
	if (pool.loose_count >= LOOSE_MOST)
	{
		/* (the one longest there gives its memory up) */
		for (p = &pool.loose; (*p)->next_loose != NULL; p = &(*p)->next_loose)
			;
		image = *p;
		*p = NULL;
		pool.loose_count--;
		for (p = &pool.all; *p != image; p = &(*p)->all)
			;
		*p = image->all;
		image_free(image);
	}
	return image_make(format, width, height, levels, true);
}

mtl_image *mtl_image_take(u32 format, u32 width, u32 height, u32 levels)
{
	const int cls = levels == 1 || levels == 1 + bitscanrev(width > height ? width : height)
			? tex_pool_class(format, width, height, levels > 1) : -1;
	TexPoolEntry *e;
	if (cls < 0)
		return loose_take(format, width, height, levels);
	e = tex_pool_take(&pool.book, cls);
	/* (the entry first in each) */
	return e != NULL ? (mtl_image *)e : pool_make(cls, true);
}

void mtl_image_give(mtl_image *image)
{
	if (image == NULL)
		return;
	if (!image->odd)
		tex_pool_give(&pool.book, &image->entry);
	else
	{
		image->next_loose = pool.loose;
		pool.loose = image;
		pool.loose_count++;
	}
}

bool mtl_image_write(mtl_image *image, const u8 *rgba)
{
	const size_t bytes = (size_t)image->width * image->height * 4;
	const mtl_span to = mtlc_ring_take(bytes);
	if (to.cpu == NULL)
		return false;
	memcpy(to.cpu, rgba, bytes);
	mtlc_copy_to_texture(image->texture, 0, 0, 0, image->width, image->height, &to, 0, image->width * 4, image->height);
	return true;
}

/* ---- The cache's textures ---- */

/* The texture's image one of this shape */
static bool tex_prepare(mtl_texture *t, u32 format, u32 width, u32 height, u32 levels)
{
	mtl_image *image = t->image;
	if (image != NULL && image->format == format && image->width == width && image->height == height && image->levels == levels)
		return true;
	image = mtl_image_take(format, width, height, levels);
	if (image == NULL)
		return false;
	mtlc_pass_end();
	mtl_image_give(t->image);
	t->image = image;
	return true;
}

void mtl_texture_swap_with_spare(mtl_texture *t)
{
	mtl_image_give(t->image);
	t->image = t->spare;
	t->spare = NULL;
}

static void *tex_upload_memory(texcache_data *base, u32 width, u32 height, size_t bytes, u32 pixel, bool mipmaps)
{
	mtl_texture *t = (mtl_texture *)base;
	(void)width;
	(void)height;
	(void)pixel;
	(void)mipmaps;
	t->upload = mtlc_ring_take(bytes);
	return t->upload.cpu;
}

/* Half of @from's width and height, each texel the middle of four: a
 * texture scaled up or replaced has no levels of its own */
static void half_size(const u8 *from, u32 width, u32 height, u8 *to)
{
	const u32 w = width > 1 ? width / 2 : 1, h = height > 1 ? height / 2 : 1;
	const u32 right = width > 1 ? 4 : 0, down = height > 1 ? width * 4 : 0;
	u32 x, y, c;
	for (y = 0; y < h; y++)
	{
		const u8 *row = from + (size_t)(height > 1 ? y * 2 : 0) * width * 4;
		for (x = 0; x < w; x++, row += right * 2)
			for (c = 0; c < 4; c++)
				*to++ = (u8)((row[c] + row[c + right] + row[c + down] + row[c + right + down] + 2) >> 2);
	}
}

static void tex_upload_to_gpu(texcache_data *base, int width, int height, u8 *data, bool mipmapped, bool mipmaps_included)
{
	mtl_texture *t = (mtl_texture *)base;
	const int type = (int)base->tex_type;
	const u32 pixel = type == TEX_TYPE_8888 ? 4 : type == TEX_TYPE_8 ? 1 : 2;
	const bool generate = mipmapped && !mipmaps_included && type == TEX_TYPE_8888;
	const u32 larger = (u32)(width > height ? width : height);
	const u32 levels = mipmaps_included || generate ? 1 + bitscanrev(larger) : 1;
	const bool in_place = t->upload.cpu != NULL && data == t->upload.cpu;
	mtl_span from = t->upload;
	size_t at = 0;
	u32 w = (u32)width, h = (u32)height, i;
	t->upload.cpu = NULL;
	if (!in_place)
	{
		/* converted into the cache's memory, or the loader's (a texture
		 * scaled up, or a replaced one): copied to where the GPU reads */
		size_t bytes = 0;
		u8 *to;
		for (i = 0; i < levels; i++)
			bytes += (size_t)(w >> i ? w >> i : 1) * (h >> i ? h >> i : 1) * pixel;
		from = mtlc_ring_take(bytes);
		to = from.cpu;
		if (to == NULL)
			return;
		if (!generate)
			memcpy(to, data, bytes);
		else
		{
			memcpy(to, data, (size_t)w * h * 4);
			for (i = 1; i < levels; i++)
			{
				const u32 fw = w >> (i - 1) ? w >> (i - 1) : 1, fh = h >> (i - 1) ? h >> (i - 1) : 1;
				u8 *next = to + (size_t)fw * fh * 4;
				half_size(to, fw, fh, next);
				to = next;
			}
		}
	}
	if (!tex_prepare(t, (u32)type, w, h, levels))
	{
		WARN_LOG(RENDERER, "Metal: no memory for a texture of %u x %u\n", w, h);
		return;
	}
	for (i = 0; i < levels; i++)
	{
		/* (the levels a texture comes with are from the smallest on) */
		const u32 level = mipmaps_included ? levels - 1 - i : i;
		const u32 lw = w >> level ? w >> level : 1, lh = h >> level ? h >> level : 1;
		mtlc_copy_to_texture(t->image->texture, level, 0, 0, lw, lh, &from, at, lw * pixel, lh);
		at += (size_t)lw * lh * pixel;
	}
}

/* A planar 565 texture is what the GPU has in the PowerVR's order: its
 * rows go from video memory to where the GPU copies them from with no
 * conversion. (The other two have their alpha at the other end.) */
static bool native(const texcache_data *base, const struct texd_plan *plan)
{
	return plan->native && base->tex_type == TEX_TYPE_565 && mtlc.tiled;
}

static void native_rows(u8 *to, const struct texd_plan *plan, u32 x, u32 y, u32 width, u32 height)
{
	const u32 stride = (plan->level[0].sr & 0xFFFF) * 2;
	const u8 *from = &vram.data[plan->src + plan->level[0].data] + (size_t)y * stride + x * 2;
	u32 i;
	if (stride == width * 2)
		memcpy(to, from, (size_t)stride * height);
	else
		for (i = 0; i < height; i++, to += width * 2, from += stride)
			memcpy(to, from, width * 2);
}

/* ---- Made on the GPU from the bytes in video memory (rend/texdecode.h) ----
 *
 * The bytes go into the ring as they are, and a fragment function drawn over
 * a level of the texture makes each texel of it: drawn, and not written by
 * a kernel, as that is what every GPU can do to the 16-bit formats. A state
 * for each format is made with the textures. */
#define TEXDEC_BUFFER 2			/* (tools/rend/gen_air.py) */
static void *texdec[MTL_POOL_FORMATS];

static bool decode_make(void)
{
	u32 i;
	for (i = 0; i < MTL_POOL_TARGET; i++)
		if ((pool_texel[i] != 2 || mtlc.tiled) && (texdec[i] = mtlc_screen_pipeline(MTL_FS_TEXDEC, pool_format[i], false)) == NULL)
			return false;
	return true;
}

static void decode_term(void)
{
	u32 i;
	for (i = 0; i < MTL_POOL_FORMATS; i++)
		mtlc_release(&texdec[i]);
}

/* @data: where the level's texels start in @bytes, and @pal its palette;
 * all of the level, or the part of it that @r is */
static bool decode_level(const mtl_image *image, const struct texd_plan *plan, const struct texd_level *lv, const mtl_span *bytes,
		u32 data, u32 pal, const TexRegion *r)
{
	const u32 f = image->format == MTL_POOL_5551 ? TEXD_D3D_5551 : image->format == MTL_POOL_4444 ? TEXD_D3D_4444 : TEXD_D3D_565;
	mtl_target target;
	u32 words[8];
	memset(&target, 0, sizeof(target));
	target.color = image->texture;
	target.level = lv->mip;
	target.width = lv->wh & 0xFFFF;
	target.height = lv->wh >> 16;
	target.load = r != NULL ? MTLC_LOAD_KEEP : MTLC_LOAD_NOTHING;
	if (!mtlc_pass_begin(&target))
		return false;
	if (r != NULL)
	{
		int part[4];
		part[0] = (int)r->x;
		part[1] = (int)r->y;
		part[2] = (int)(r->x + r->w);
		part[3] = (int)(r->y + r->h);
		if (!mtlc_set_scissor(part))
			return true;
	}
	words[0] = 0;
	words[1] = data;
	words[2] = pal;
	words[3] = lv->wh;
	words[4] = lv->sr;
	words[5] = lv->mode | (plan->out == TEXD_OUT16 ? TEXD_D3D16(f) : 0);
	words[6] = words[7] = 0;
	mtlc_set_push(words, sizeof(words));
	mtlc_set_fragment_buffer(TEXDEC_BUFFER, bytes);
	mtlc_draw_screen(texdec[image->format]);
	return true;
}

static void decode_palette(u8 *to, const struct texd_plan *plan)
{
	if (plan->pal_entries != 0)
		memcpy(to, (plan->out == TEXD_OUT16 ? palette16_ram : palette32_ram) + plan->pal_index, plan->pal_entries * 4);
}

static bool decode(mtl_texture *t, const struct texd_plan *plan)
{
	const u32 type = (u32)t->base.tex_type;
	mtl_span to;
	u32 i;
	if (type >= MTL_POOL_FORMATS || texdec[type] == NULL)
		return false;
	to = mtlc_ring_take(plan->pal + plan->pal_entries * 4);
	if (to.cpu == NULL || !tex_prepare(t, type, plan->width, plan->height, plan->levels))
		return false;
	memcpy(to.cpu, &vram.data[plan->src], plan->bytes);
	decode_palette(to.cpu + plan->pal, plan);
	for (i = 0; i < plan->levels; i++)
		if (!decode_level(t->image, plan, &plan->level[i], &to, plan->level[i].data, plan->pal, NULL))
			return false;
	return true;
}

/* The bytes of the regions alone, and what they are made with */
static int decode_part(mtl_texture *t, const struct texd_plan *plan, const TexRegion *regions, u32 count)
{
	const u32 type = (u32)t->base.tex_type;
	TexPartPlan part;
	mtl_span to;
	u32 i;
	if (type >= MTL_POOL_FORMATS || texdec[type] == NULL)
		return TEXP_CPU;
	if (t->image == NULL || t->image->format != type || t->image->width != plan->width || t->image->height != plan->height
			|| t->image->levels < plan->levels || !tex_plan_part(plan, regions, count, &part))
		return TEXP_WHOLE;
	to = mtlc_ring_take(part.total);
	if (to.cpu == NULL)
		return TEXP_WHOLE;
	memcpy(to.cpu, &vram.data[plan->src], part.codebook);
	for (i = 0; i < count; i++)
		memcpy(to.cpu + part.at[i], &vram.data[plan->src + part.from[i]], part.bytes[i]);
	decode_palette(to.cpu + part.pal, plan);
	for (i = 0; i < count; i++)
		if (!decode_level(t->image, plan, &plan->level[part.level[i]], &to, part.data[i], part.pal, &regions[i]))
			return TEXP_WHOLE;
	return TEXP_DONE;
}

static bool tex_gpu_decode(texcache_data *base, const struct texd_plan *plan)
{
	mtl_texture *t = (mtl_texture *)base;
	mtl_span to;
	if (!native(base, plan))
		return decode(t, plan);
	to = mtlc_ring_take((size_t)plan->width * plan->height * 2);
	if (to.cpu == NULL || !tex_prepare(t, MTL_POOL_565, plan->width, plan->height, 1))
		return false;
	native_rows(to.cpu, plan, 0, 0, plan->width, plan->height);
	mtlc_copy_to_texture(t->image->texture, 0, 0, 0, plan->width, plan->height, &to, 0, plan->width * 2, plan->height);
	return true;
}

static int tex_gpu_decode_part(texcache_data *base, const struct texd_plan *plan, const TexRegion *regions, u32 count)
{
	mtl_texture *t = (mtl_texture *)base;
	u32 i;
	if (!native(base, plan))
		return decode_part(t, plan, regions, count);
	if (t->image == NULL || t->image->format != MTL_POOL_565 || t->image->width != plan->width || t->image->height != plan->height)
		return TEXP_WHOLE;
	for (i = 0; i < count; i++)
	{
		const TexRegion *r = &regions[i];
		const mtl_span to = mtlc_ring_take((size_t)r->w * r->h * 2);
		if (to.cpu == NULL)
			return TEXP_WHOLE;
		native_rows(to.cpu, plan, r->x, r->y, r->w, r->h);
		mtlc_copy_to_texture(t->image->texture, 0, r->x, r->y, r->w, r->h, &to, 0, r->w * 2, r->h);
	}
	return TEXP_DONE;
}

static bool tex_part_memory(texcache_data *base, size_t bytes, void **memory)
{
	mtl_texture *t = (mtl_texture *)base;
	if (t->image == NULL || t->image->format != (u32)base->tex_type)
		return false;
	t->upload = mtlc_ring_take(bytes);
	*memory = t->upload.cpu;
	return t->upload.cpu != NULL;
}

static void tex_upload_part(texcache_data *base, const TexRegion *regions, u32 count, u8 *data, const size_t *offset)
{
	mtl_texture *t = (mtl_texture *)base;
	const u32 pixel = pool_texel[t->image->format];
	u32 i;
	(void)data;
	for (i = 0; i < count; i++)
		mtlc_copy_to_texture(t->image->texture, regions[i].level, regions[i].x, regions[i].y, regions[i].w, regions[i].h,
				&t->upload, offset[i], regions[i].w * pixel, regions[i].h);
	t->upload.cpu = NULL;
}

/* From the texture rendered to: its part drawn onto an image of this one's
 * size, filtered where the render is finer. In order with the render and
 * what draws with this. */
static bool tex_copy_render(texcache_data *base, texcache_data *from, u32 x, u32 y, u32 scale, u32 columns)
{
	mtl_texture *t = (mtl_texture *)base;
	const mtl_texture *source = (const mtl_texture *)from;
	mtl_image *image;
	mtl_target target;
	float w, h;
	if (scale < 1)
		scale = 1;
	if (source == t || source->image == NULL || source->image->format != MTL_POOL_TARGET || columns == 0 || columns > base->w
			|| (x + columns) * scale > source->image->width || (y + base->h) * scale > source->image->height)
		return false;
	image = mtl_image_take(MTL_POOL_TARGET, base->w, base->h, 1);
	if (image == NULL)
		return false;
	base->tex_type = TEX_TYPE_8888;
	w = (float)source->image->width;
	h = (float)source->image->height;
	memset(&target, 0, sizeof(target));
	target.color = image->texture;
	target.width = base->w;
	target.height = base->h;
	/* (the rest of each row a narrower stride leaves) */
	target.load = columns < base->w ? MTLC_LOAD_CLEAR : MTLC_LOAD_NOTHING;
	target.clear[3] = texcache_clear_opaque(base) ? 1.f : 0.f;
	if (!mtlc_pass_begin(&target))
	{
		mtl_image_give(image);
		return false;
	}
	mtlc_draw_quad(source->image->texture, scale > 1 ? MTLC_SAMPLER_LINEAR : MTLC_SAMPLER_POINT, MTL_QUAD_COPY, 1.f,
			0.f, 0.f, (float)columns, (float)base->h,
			(float)(x * scale) / w, (float)(y * scale) / h, (float)((x + columns) * scale) / w, (float)((y + base->h) * scale) / h);
	mtl_image_give(t->image);
	t->image = image;
	return true;
}

static bool tex_force_32bit(const texcache_data *base, int type)
{
	(void)base;
	return type < MTL_POOL_32 && !mtlc.tiled;
}

static void tex_give_back(mtl_texture *t)
{
	mtl_image_give(t->image);
	mtl_image_give(t->spare);
	t->image = t->spare = NULL;
	t->upload.cpu = NULL;
}

static bool tex_delete(texcache_data *base)
{
	if (!texcache_delete(base))
		return false;
	tex_give_back((mtl_texture *)base);
	return true;
}

static void tex_get_id(texcache_data *base, char *s, size_t n)
{
	snprintf(s, n, "%p", (void *)base);
}

static const texcache_ops mtl_texture_ops = {
	tex_get_id,
	tex_upload_to_gpu,
	tex_upload_memory,
	tex_gpu_decode,
	tex_part_memory,
	tex_upload_part,
	tex_gpu_decode_part,
	tex_copy_render,
	tex_force_32bit,
	tex_delete
};

/* ---- Reading back ---- */

/* Memory the GPU copies a picture to and the processor reads: some for the
 * copies begun ahead (rtt_watch's prefetch), and one for what is wanted at
 * once. As large as a render the PowerVR's textures can hold. */
#define READS_AHEAD 4
#define READ_BYTES (1024u * 1024u * 4u)

typedef struct mtl_read
{
	void *buffer;
	u8 *cpu;
	size_t bytes;
	void *commands;	/* that copy it there */
	u32 serial;		/* the render's that is in it, 0: none */
} mtl_read;
static mtl_read reads[READS_AHEAD + 1];
static u32 read_next;
/* What a render finer than the console's is brought down to its size in */
static mtl_image *small_image;

static bool read_room(mtl_read *r, size_t bytes)
{
	if (r->bytes >= bytes)
		return true;
	/* (not the console's: a larger picture kept across a context) */
	mtlc_release(&r->buffer);
	r->buffer = mtlc_buffer_new(bytes, &r->cpu);
	r->bytes = r->buffer != NULL ? bytes : 0;
	return r->buffer != NULL;
}

/* The copy given to the GPU */
static bool read_begin(mtl_read *r, void *texture, u32 x, u32 y, u32 width, u32 height)
{
	if (!mtlc_begin())
		return false;
	mtlc_release(&r->commands);
	mtlc_copy_to_buffer(texture, x, y, width, height, r->buffer);
	mtlc_submit(false);
	r->commands = mtlc_commands_keep();
	return r->commands != NULL;
}

static const u8 *read_end(mtl_read *r)
{
	return mtlc_commands_wait(&r->commands) ? r->cpu : NULL;
}

const u8 *mtl_read_image(void *texture, u32 x, u32 y, u32 width, u32 height)
{
	mtl_read *r = &reads[READS_AHEAD];
	return read_room(r, (size_t)width * height * 4) && read_begin(r, texture, x, y, width, height) ? read_end(r) : NULL;
}

/* The picture as the console would have it, w by h, being read into @r */
static bool rtt_read_begin(mtl_read *r, const RttWatch *watch)
{
	const mtl_texture *t = (const mtl_texture *)watch->tex;
	const u32 w = watch->w, h = watch->h, scale = watch->scale > 1 ? watch->scale : 1;
	const u32 x0 = watch->x0 * scale, y0 = watch->y0 * scale;
	void *texture;
	u32 x = x0, y = y0;
	if (t->image == NULL || x0 + w * scale > t->image->width || y0 + h * scale > t->image->height || !read_room(r, w * h * 4))
		return false;
	texture = t->image->texture;
	if (scale > 1)
	{
		/* Made the console's size on the GPU, filtered, and read at that */
		const float iw = (float)t->image->width, ih = (float)t->image->height;
		mtl_target target;
		if (small_image != NULL && (small_image->width < w || small_image->height < h))
		{
			mtl_image_give(small_image);
			small_image = NULL;
		}
		if (small_image == NULL)
			small_image = mtl_image_take(MTL_POOL_TARGET, 1024, w > 1024 || h > 512 ? 1024 : 512, 1);
		if (small_image == NULL || small_image->width < w || small_image->height < h)
			return false;
		memset(&target, 0, sizeof(target));
		target.color = small_image->texture;
		target.width = small_image->width;
		target.height = small_image->height;
		target.load = MTLC_LOAD_NOTHING;
		if (!mtlc_pass_begin(&target))
			return false;
		mtlc_draw_quad(t->image->texture, MTLC_SAMPLER_LINEAR, MTL_QUAD_COPY, 1.f, 0.f, 0.f, (float)w, (float)h,
				(float)x0 / iw, (float)y0 / ih, (float)(x0 + w * scale) / iw, (float)(y0 + h * scale) / ih);
		mtlc_pass_end();
		texture = small_image->texture;
		x = y = 0;
	}
	return read_begin(r, texture, x, y, w, h);
}

static void mtl_rtt_read(const RttWatch *watch, u8 *scratch, RttWatchTake take)
{
	const u8 *rgba = NULL;
	mtl_read *r = NULL;
	u32 i;
	(void)scratch;
	mtlc_pool_begin();
	for (i = 0; i < READS_AHEAD; i++)
		if (reads[i].serial == watch->serial)
			r = &reads[i];
	if (r == NULL)
	{
		r = &reads[READS_AHEAD];
		if (!rtt_read_begin(r, watch))
			r = NULL;
	}
	if (r != NULL)
	{
		rgba = read_end(r);
		r->serial = 0;
	}
	mtlc_pool_end();
	if (rgba == NULL)
		WARN_LOG(RENDERER, "Metal: a render to a texture could not be read back\n");
	take(watch, rgba, (size_t)watch->w * 4);
}

/* (the texture cache's, never this module's to delete) */
static void mtl_rtt_release(uintptr_t tex)
{
	(void)tex;
}

static void mtl_rtt_prefetch(const RttWatch *const *watches, unsigned count)
{
	unsigned i;
	mtlc_pool_begin();
	for (i = 0; i < count && i < READS_AHEAD; i++)
	{
		mtl_read *r = &reads[read_next++ % READS_AHEAD];
		r->serial = rtt_read_begin(r, watches[i]) ? watches[i]->serial : 0;
	}
	mtlc_pool_end();
}

static const RttWatchBackend mtl_rtt_backend = { mtl_rtt_read, mtl_rtt_release, mtl_rtt_prefetch };

/* What the render covers of video memory: the clip's pixels, from (x0, y0)
 * of the frame at addr, which moves to the first of them. (As the Vulkan
 * renderers' vk_rtt_read.c has it.) */
static void covered(u32 *addr, u32 x0, u32 y0, u32 *width, u32 height, u32 *stride, u32 *bytes)
{
	*stride = FB_W_LINESTRIDE.stride * 8;
	if (*stride == 0)
		*stride = (x0 + *width) * 2;
	else if ((x0 + *width) * 2 > *stride)
		/* Happens for Virtua Tennis */
		*width = x0 * 2 >= *stride ? 0 : *stride / 2 - x0;
	*addr += y0 * *stride + x0 * 2;
	*bytes = *width == 0 || height == 0 ? 0 : *stride * (height - 1) + *width * 2;
}

void mtl_rtt_supersede(u32 addr, u32 x0, u32 y0, u32 width, u32 height)
{
	u32 stride, bytes;
	covered(&addr, x0, y0, &width, height, &stride, &bytes);
	if (bytes != 0)
		rtt_watch_supersede(addr, bytes);
}

void mtl_rtt_watch(mtl_texture *texture, u32 addr, u32 x0, u32 y0, u32 width, u32 height)
{
	RttWatch watch;
	memset(&watch, 0, sizeof(watch));
	covered(&addr, x0, y0, &width, height, &watch.stride, &watch.bytes);
	watch.addr = addr;
	watch.w = width;
	watch.h = height;
	watch.x0 = x0;
	watch.y0 = y0;
	watch.packmode = FB_W_CTRL.fb_packmode;
	watch.kval_bit = (FB_W_CTRL.fb_kval & 0x80) << 8;
	watch.alpha_threshold = FB_W_CTRL.fb_alpha_threshold;
	watch.dither = FB_W_CTRL.fb_dither;
	watch.tex = (uintptr_t)texture;
	watch.target = &texture->base;
	watch.scale = settings.rend.RenderToTextureUpscale > 1 ? settings.rend.RenderToTextureUpscale : 1;
	if (watch.bytes != 0)
		rtt_watch_add(&watch, &mtl_rtt_backend);
}

/* ---- The cache ---- */

static tex_map_t tex_cache;

static void tex_unmake(void *e)
{
	tex_give_back((mtl_texture *)e);
}

mtl_texture *mtl_texcache_get(u32 tsp, u32 tcw, int area)
{
	return (mtl_texture *)texcache_map_get(&tex_cache, &mtl_texture_ops, tsp, tcw, area);
}

void mtl_texcache_cleanup(void)
{
	texcache_map_collect(&tex_cache);
}

void mtl_texcache_clear(void)
{
	texcache_map_clear(&tex_cache);
}

bool mtl_textures_init(void)
{
	u32 i;
	if (!pool_init())
		return false;
	for (i = 0; i <= READS_AHEAD; i++)
		if (!read_room(&reads[i], READ_BYTES))
			return false;
	if (!decode_make())
	{
		WARN_LOG(RENDERER, "Metal: textures are converted on the CPU: their pipeline states could not be made\n");
		decode_term();
	}
	tex_map_init(&tex_cache, sizeof(mtl_texture), NULL, tex_unmake);
	texcache_map_reserve_for(&tex_cache, pool.book.made);
	return true;
}

void mtl_textures_term(void)
{
	u32 i;
	rtt_watch_term();
	decode_term();
	if (tex_cache.elem != 0)
	{
		mtl_texcache_clear();
		tex_map_free(&tex_cache);
	}
	memset(&tex_cache, 0, sizeof(tex_cache));
	small_image = NULL;
	for (i = 0; i <= READS_AHEAD; i++)
	{
		mtlc_release(&reads[i].commands);
		mtlc_release(&reads[i].buffer);
	}
	memset(reads, 0, sizeof(reads));
	pool_term();
}
