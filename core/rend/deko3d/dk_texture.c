#define PVR_REGS_FOR_RENDERER	/* see hw/pvr/pvr_regs.h */
/* See dk_texture.h */
/* (snprintf(), which a C89 compile of the C library's headers leaves out) */
#if !defined(_MSC_VER) && !defined(_DEFAULT_SOURCE)
#define _DEFAULT_SOURCE
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dk_texture.h"
#include "rend/rtt_watch.h"
#include "rend/tex_map.h"
#include "hw/pvr/pvr_regs.h"
#include "hw/pvr/pvr_mem.h"

static const texcache_ops dk_texture_ops;

/* ---- The pool ---- */

static const char * const pool_names[DK_POOL_FORMATS] = { "16-bit", "8888", "8-bit", "8888 rendered to" };
static const u32 pool_texel[DK_POOL_FORMATS] = { 2, 4, 1, 4 };

/* The images' memory: a block for those made at the start, one for the
 * first of those made later, and more if those are many */
#define HEAP_BLOCKS 32
#define HEAP_LATE (16u << 20)

/* Images of shapes the pool does not have (replaced textures, scaled ones)
 * that nothing uses, kept to be used again: this many */
#define LOOSE_MOST 32

static struct
{
	tex_pool_book_t book;
	bool ready;
	dk_memory heap[HEAP_BLOCKS];
	u32 heap_used[HEAP_BLOCKS];
	u32 heap_count;
	/* the images' own words, for those made at the start and as many made
	 * later as a game may ask for */
	dk_image *images;
	u32 image_count, images_used;
	dk_image *all;
	dk_image *loose;
	u32 loose_count;
} pool;
#define IMAGES_LATE 512

static DkImageFormat image_format(u32 format)
{
	return format == DK_POOL_16 ? DkImageFormat_BGR565_Unorm : format == DK_POOL_8 ? DkImageFormat_R8_Unorm : DkImageFormat_RGBA8_Unorm;
}

static u32 image_flags(u32 format)
{
	return format == DK_POOL_TARGET ? DkImageFlags_UsageRender : 0;
}

static bool heap_add(u32 size)
{
	if (pool.heap_count >= HEAP_BLOCKS
			|| !dkc_memory_make(&pool.heap[pool.heap_count], size, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image))
		return false;
	pool.heap_used[pool.heap_count++] = 0;
	return true;
}

static bool heap_take(u32 size, u32 align, DkMemBlock *block, u32 *offset)
{
	u32 i;
	for (i = 0; ; i++)
	{
		u32 at;
		if (i == pool.heap_count && !heap_add(size > HEAP_LATE ? size : HEAP_LATE))
			return false;
		at = (pool.heap_used[i] + align - 1) & ~(align - 1);
		if (at <= pool.heap[i].size && size <= pool.heap[i].size - at)
		{
			pool.heap_used[i] = at + size;
			*block = pool.heap[i].block;
			*offset = at;
			return true;
		}
	}
}

/* (DkImageFormat_A1BGR5_Unorm, which deko3d 0.5.0, the one devkitPro has
 * released, calls A5BGR5) */
#define IMAGE_FORMAT_A1BGR5 ((DkImageFormat)(DkImageFormat_BGR5A1_Unorm + 1))

/* The image's descriptors: one, or for 16 bits a texel one for each order
 * they come in (DK_VIEW_*) */
static bool descriptors_make(dk_image *image)
{
	/* (deko3d names the lowest bits first; what its RGBA4 calls red is in
	 * the lowest bits, where the cache's 4444 has its alpha and the
	 * PowerVR's its blue) */
	static const DkImageFormat formats[DK_VIEWS_16] = {
		DkImageFormat_BGR565_Unorm, IMAGE_FORMAT_A1BGR5, DkImageFormat_RGBA4_Unorm,
		DkImageFormat_BGR5A1_Unorm, DkImageFormat_RGBA4_Unorm
	};
	static const DkImageSwizzle rgba[4] = { DkImageSwizzle_Red, DkImageSwizzle_Green, DkImageSwizzle_Blue, DkImageSwizzle_Alpha };
	static const DkImageSwizzle abgr[4] = { DkImageSwizzle_Alpha, DkImageSwizzle_Blue, DkImageSwizzle_Green, DkImageSwizzle_Red };
	static const DkImageSwizzle bgra[4] = { DkImageSwizzle_Blue, DkImageSwizzle_Green, DkImageSwizzle_Red, DkImageSwizzle_Alpha };
	const u32 count = image->format == DK_POOL_16 ? DK_VIEWS_16 : 1;
	u32 i;
	if (image->descriptor == DKC_NO_TEXTURE)
		image->descriptor = dkc_descriptors_take(count);
	if (image->descriptor == DKC_NO_TEXTURE)
		return false;
	if (count == 1)
		dkc_descriptor_write(image->descriptor, &image->image, DkImageFormat_None, NULL);
	else
		for (i = 0; i < count; i++)
			dkc_descriptor_write(image->descriptor + i, &image->image, formats[i],
					i == DK_VIEW_4444 ? abgr : i == DK_VIEW_4444_PVR ? bgra : rgba);
	return true;
}

/* (one of the pool's words is only good for one image) */
static void image_free(dk_image *image)
{
	dkc_descriptors_give(image->descriptor, image->format == DK_POOL_16 ? DK_VIEWS_16 : 1);
	image->descriptor = DKC_NO_TEXTURE;
	dkc_memory_free(&image->memory);
	if (image->own)
		free(image);
}

/* An image in the pool's memory, or in its own */
static dk_image *image_make(u32 format, u32 width, u32 height, u32 levels, bool own)
{
	dk_image *image;
	DkImageLayout layout;
	DkMemBlock block;
	u32 size, align, offset = 0;
	if (pool.images_used < pool.image_count)
		image = &pool.images[pool.images_used];
	else if ((image = (dk_image *)calloc(1, sizeof(*image))) == NULL)
		return NULL;
	else
		image->own = true;
	image->width = width;
	image->height = height;
	image->levels = levels;
	image->format = format;
	image->descriptor = DKC_NO_TEXTURE;
	dkc_image_layout(&layout, image_format(format), width, height, levels, image_flags(format), &size, &align);
	if (own)
	{
		if (!dkc_memory_make(&image->memory, size, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image))
		{
			image_free(image);
			return NULL;
		}
		block = image->memory.block;
	}
	else if (!heap_take(size, align, &block, &offset))
	{
		image_free(image);
		return NULL;
	}
	dkImageInitialize(&image->image, &layout, block, offset);
	if (!descriptors_make(image))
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

static dk_image *pool_make(int cls, bool late)
{
	const u32 format = tex_pool_format(cls), width = tex_pool_width(cls), height = tex_pool_height(cls);
	dk_image *image = image_make(format, width, height, tex_pool_mips(cls) ? 1 + bitscanrev(width) : 1, false);
	if (image == NULL)
	{
		WARN_LOG(RENDERER, "deko3d: texture pool: a %ux%u %s image could not be made\n", width, height, pool_names[format]);
		return NULL;
	}
	tex_pool_made(&pool.book, &image->entry, cls, tex_pool_bytes(cls, pool_texel[format]), late, pool_names[format]);
	return image;
}

static bool pool_init(void)
{
	/* how much games use them, in eighths of what they use 565 (the first
	 * is all three 16-bit ones) */
	static const u32 use[DK_POOL_FORMATS] = { 20, 4, 2, 0 };
	static const u8 kind[DK_POOL_FORMATS] = { 0, 0, 0, TEX_POOL_TARGETS };
	static u32 counts[TEX_POOL_CLASSES];
	u64 bytes = 0;
	u32 i;
	int c;
	tex_pool_reset(&pool.book, 1);
	tex_pool_plan(&dkc.vram_budget, pool_texel, use, kind, DK_POOL_FORMATS, counts, texcache_upscale_factor(),
			settings.rend.MaxFilteredTextureSize,
			settings.rend.RenderToTextureUpscale > 1 ? settings.rend.RenderToTextureUpscale : 1);
	pool.image_count = IMAGES_LATE;
	for (c = 0; c < TEX_POOL_CLASSES; c++)
		if (counts[c] != 0)
		{
			DkImageLayout layout;
			u32 size, align;
			dkc_image_layout(&layout, image_format(tex_pool_format(c)), tex_pool_width(c), tex_pool_height(c),
					tex_pool_mips(c) ? 1 + bitscanrev(tex_pool_width(c)) : 1, image_flags(tex_pool_format(c)), &size, &align);
			pool.image_count += counts[c];
			bytes += (u64)((size + align - 1) & ~(align - 1)) * counts[c] + align;
		}
	pool.images = (dk_image *)calloc(pool.image_count, sizeof(dk_image));
	if (pool.images == NULL || bytes > 0x40000000u || !heap_add((u32)bytes) || !heap_add(HEAP_LATE))
	{
		WARN_LOG(RENDERER, "deko3d: no memory for the textures (%u MB)\n", (u32)(bytes >> 20));
		return false;
	}
	for (c = 0; c < TEX_POOL_CLASSES; c++)
		for (i = 0; i < counts[c]; i++)
		{
			dk_image *image = pool_make(c, false);
			if (image == NULL)
				return false;
			tex_pool_give(&pool.book, &image->entry);
		}
	pool.ready = true;
	NOTICE_LOG(RENDERER, "deko3d: texture pool of %u images, %u MB\n", pool.book.made, (u32)(bytes >> 20));
	return true;
}

static void pool_term(void)
{
	u32 i;
	if (pool.ready)
		tex_pool_summary(&pool.book, "deko3d");
	while (pool.all != NULL)
	{
		dk_image *next = pool.all->all;
		image_free(pool.all);
		pool.all = next;
	}
	for (i = 0; i < pool.heap_count; i++)
		dkc_memory_free(&pool.heap[i]);
	free(pool.images);
	memset(&pool, 0, sizeof(pool));
}

static dk_image *loose_take(u32 format, u32 width, u32 height, u32 levels)
{
	dk_image **p, *image;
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
		dkc_finish();
		for (p = &pool.all; *p != image; p = &(*p)->all)
			;
		*p = image->all;
		image_free(image);
	}
	return image_make(format, width, height, levels, true);
}

dk_image *dk_image_take(u32 format, u32 width, u32 height, u32 levels)
{
	const int cls = levels == 1 || levels == 1 + bitscanrev(width > height ? width : height)
			? tex_pool_class(format, width, height, levels > 1) : -1;
	TexPoolEntry *e;
	if (cls < 0)
		return loose_take(format, width, height, levels);
	e = tex_pool_take(&pool.book, cls);
	/* (the entry first in each) */
	return e != NULL ? (dk_image *)e : pool_make(cls, true);
}

void dk_image_give(dk_image *image)
{
	if (image == NULL)
		return;
	if (image->memory.block == NULL)
		tex_pool_give(&pool.book, &image->entry);
	else
	{
		image->next_loose = pool.loose;
		pool.loose = image;
		pool.loose_count++;
	}
}

bool dk_image_write(dk_image *image, const u8 *rgba)
{
	DkGpuAddr gpu;
	const u32 bytes = image->width * image->height * 4;
	u8 *to = dkc_ring_take(bytes, 16, &gpu);
	if (to == NULL)
		return false;
	memcpy(to, rgba, bytes);
	dkc_copy_to_image(&image->image, 0, 0, 0, image->width, image->height, gpu);
	return true;
}

/* ---- The cache's textures ---- */

static u32 type_format(int type)
{
	return type == TEX_TYPE_8888 ? DK_POOL_32 : type == TEX_TYPE_8 ? DK_POOL_8 : DK_POOL_16;
}

static u32 type_view(int type)
{
	return type == TEX_TYPE_5551 ? DK_VIEW_5551 : type == TEX_TYPE_4444 ? DK_VIEW_4444 : 0;
}

/* The texture's image one of this shape */
static bool tex_prepare(dk_texture *t, u32 format, u32 width, u32 height, u32 levels)
{
	dk_image *image = t->image;
	if (image != NULL && image->format == format && image->width == width && image->height == height && image->levels == levels)
		return true;
	image = dk_image_take(format, width, height, levels);
	if (image == NULL)
		return false;
	dk_image_give(t->image);
	t->image = image;
	return true;
}

void dk_texture_swap_with_spare(dk_texture *t)
{
	dk_image_give(t->image);
	t->image = t->spare;
	t->spare = NULL;
	t->view = 0;
}

static void *tex_upload_memory(texcache_data *base, u32 width, u32 height, size_t bytes, u32 pixel, bool mipmaps)
{
	dk_texture *t = (dk_texture *)base;
	(void)width;
	(void)height;
	(void)pixel;
	(void)mipmaps;
	t->upload = dkc_ring_take((u32)bytes, 16, &t->upload_gpu);
	return t->upload;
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
	dk_texture *t = (dk_texture *)base;
	const int type = (int)base->tex_type;
	const u32 pixel = type == TEX_TYPE_8888 ? 4 : type == TEX_TYPE_8 ? 1 : 2;
	const bool generate = mipmapped && !mipmaps_included && type == TEX_TYPE_8888;
	const u32 larger = (u32)(width > height ? width : height);
	const u32 levels = mipmaps_included || generate ? 1 + bitscanrev(larger) : 1;
	const bool in_place = t->upload != NULL && data == t->upload;
	DkGpuAddr gpu = t->upload_gpu;
	u32 w = (u32)width, h = (u32)height, i;
	t->upload = NULL;
	if (!in_place)
	{
		/* converted into the cache's memory, or the loader's (a texture
		 * scaled up, or a replaced one): copied to where the GPU reads */
		u32 bytes = 0;
		u8 *to;
		for (i = 0; i < levels; i++)
			bytes += (w >> i ? w >> i : 1) * (h >> i ? h >> i : 1) * pixel;
		to = dkc_ring_take(bytes, 16, &gpu);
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
	if (!tex_prepare(t, type_format(type), w, h, levels))
	{
		WARN_LOG(RENDERER, "deko3d: no memory for a texture of %u x %u\n", w, h);
		return;
	}
	t->view = type_view(type);
	for (i = 0; i < levels; i++)
	{
		/* (the levels a texture comes with are from the smallest on) */
		const u32 level = mipmaps_included ? levels - 1 - i : i;
		const u32 lw = w >> level ? w >> level : 1, lh = h >> level ? h >> level : 1;
		dkc_copy_to_image(&t->image->image, level, 0, 0, lw, lh, gpu);
		gpu += lw * lh * pixel;
	}
}

/* A planar 16-bit texture as it is: the GPU has formats with the PowerVR's
 * bits in its order, and its rows go from video memory to where the GPU
 * copies them from with no conversion */
static bool native_view(int type, u32 *view)
{
	if ((unsigned)type > TEX_TYPE_4444)
		return false;
	*view = type == TEX_TYPE_5551 ? DK_VIEW_1555_PVR : type == TEX_TYPE_4444 ? DK_VIEW_4444_PVR : DK_VIEW_565;
	return true;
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

static bool tex_gpu_decode(texcache_data *base, const struct texd_plan *plan)
{
	dk_texture *t = (dk_texture *)base;
	DkGpuAddr gpu;
	u32 view;
	u8 *to;
	if (!plan->native || !native_view((int)base->tex_type, &view)
			|| (to = dkc_ring_take(plan->width * plan->height * 2, 16, &gpu)) == NULL
			|| !tex_prepare(t, DK_POOL_16, plan->width, plan->height, 1))
		return false;
	native_rows(to, plan, 0, 0, plan->width, plan->height);
	t->view = view;
	dkc_copy_to_image(&t->image->image, 0, 0, 0, plan->width, plan->height, gpu);
	return true;
}

static int tex_gpu_decode_part(texcache_data *base, const struct texd_plan *plan, const TexRegion *regions, u32 count)
{
	dk_texture *t = (dk_texture *)base;
	u32 view, i;
	if (!plan->native)
		return TEXP_CPU;
	if (t->image == NULL || !native_view((int)base->tex_type, &view) || t->view != view || t->image->format != DK_POOL_16
			|| t->image->width != plan->width || t->image->height != plan->height)
		return TEXP_WHOLE;
	for (i = 0; i < count; i++)
	{
		const TexRegion *r = &regions[i];
		DkGpuAddr gpu;
		u8 *to = dkc_ring_take(r->w * r->h * 2, 16, &gpu);
		if (to == NULL)
			return TEXP_WHOLE;
		native_rows(to, plan, r->x, r->y, r->w, r->h);
		dkc_copy_to_image(&t->image->image, 0, r->x, r->y, r->w, r->h, gpu);
	}
	return TEXP_DONE;
}

static bool tex_part_memory(texcache_data *base, size_t bytes, void **memory)
{
	dk_texture *t = (dk_texture *)base;
	const int type = (int)base->tex_type;
	if (t->image == NULL || t->image->format != type_format(type) || t->view != type_view(type))
		return false;
	t->upload = dkc_ring_take((u32)bytes, 16, &t->upload_gpu);
	*memory = t->upload;
	return t->upload != NULL;
}

static void tex_upload_part(texcache_data *base, const TexRegion *regions, u32 count, u8 *data, const size_t *offset)
{
	dk_texture *t = (dk_texture *)base;
	u32 i;
	(void)data;
	t->upload = NULL;
	for (i = 0; i < count; i++)
		dkc_copy_to_image(&t->image->image, regions[i].level, regions[i].x, regions[i].y, regions[i].w, regions[i].h,
				t->upload_gpu + offset[i]);
}

/* From the texture rendered to: its part drawn onto an image of this one's
 * size, filtered where the render is finer. In order with the render and
 * what draws with this. */
static bool tex_copy_render(texcache_data *base, texcache_data *from, u32 x, u32 y, u32 scale, u32 columns)
{
	dk_texture *t = (dk_texture *)base;
	const dk_texture *source = (const dk_texture *)from;
	dk_image *image;
	float w, h;
	if (scale < 1)
		scale = 1;
	if (source == t || source->image == NULL || source->image->format != DK_POOL_TARGET || columns == 0 || columns > base->w
			|| (x + columns) * scale > source->image->width || (y + base->h) * scale > source->image->height)
		return false;
	image = dk_image_take(DK_POOL_TARGET, base->w, base->h, 1);
	if (image == NULL)
		return false;
	base->tex_type = TEX_TYPE_8888;
	w = (float)source->image->width;
	h = (float)source->image->height;
	dkc_set_target(&image->image, 0, NULL, base->w, base->h);
	/* (the rest of each row a narrower stride leaves) */
	if (columns < base->w)
		dkc_clear_color(0.f, 0.f, 0.f, texcache_clear_opaque(base) ? 1.f : 0.f);
	dkc_draw_quad(source->image->descriptor, scale > 1 ? DKC_SAMPLER_LINEAR : DKC_SAMPLER_POINT, DK_BLEND_OFF, 1.f,
			0.f, 0.f, (float)columns, (float)base->h,
			(float)(x * scale) / w, (float)(y * scale) / h, (float)((x + columns) * scale) / w, (float)((y + base->h) * scale) / h);
	dk_image_give(t->image);
	t->image = image;
	t->view = 0;
	return true;
}

static bool tex_force_32bit(const texcache_data *base, int type)
{
	(void)base;
	(void)type;
	return false;
}

static void tex_give_back(dk_texture *t)
{
	dk_image_give(t->image);
	dk_image_give(t->spare);
	t->image = t->spare = NULL;
	t->upload = NULL;
}

static bool tex_delete(texcache_data *base)
{
	if (!texcache_delete(base))
		return false;
	tex_give_back((dk_texture *)base);
	return true;
}

static void tex_get_id(texcache_data *base, char *s, size_t n)
{
	snprintf(s, n, "%p", (void *)base);
}

static const texcache_ops dk_texture_ops = {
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

typedef struct dk_read
{
	dk_memory memory;
	DkFence fence;
	u32 serial;		/* the render's that is in it, 0: none */
} dk_read;
static dk_read reads[READS_AHEAD + 1];
static u32 read_next;
/* What a render finer than the console's is brought down to its size in */
static dk_image *small_image;

static bool read_room(dk_read *r, u32 bytes)
{
	if (r->memory.size >= bytes)
		return true;
	/* (not the console's: a larger picture kept across a context) */
	dkc_memory_retire(&r->memory);
	return dkc_memory_make(&r->memory, bytes, DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuCached);
}

/* The copy given to the GPU */
static bool read_begin(dk_read *r, const DkImage *image, u32 x, u32 y, u32 width, u32 height)
{
	if (!dkc_begin())
		return false;
	/* (what the processor's cache has of it would be read, or written over
	 * what the GPU puts there) */
	dkMemBlockFlushCpuCache(r->memory.block, 0, r->memory.size);
	dkc_copy_from_image(image, x, y, width, height, r->memory.gpu);
	dkc_submit(true);
	r->fence = dkc.slots[dkc.slot].fence;
	return true;
}

static const u8 *read_end(dk_read *r)
{
	if (dkFenceWait(&r->fence, -1) != DkResult_Success)
		return NULL;
	dkMemBlockFlushCpuCache(r->memory.block, 0, r->memory.size);
	return r->memory.cpu;
}

const u8 *dk_read_image(const DkImage *image, u32 x, u32 y, u32 width, u32 height)
{
	dk_read *r = &reads[READS_AHEAD];
	return read_room(r, width * height * 4) && read_begin(r, image, x, y, width, height) ? read_end(r) : NULL;
}

/* The picture as the console would have it, w by h, being read into @r */
static bool rtt_read_begin(dk_read *r, const RttWatch *watch)
{
	const dk_texture *t = (const dk_texture *)watch->tex;
	const u32 w = watch->w, h = watch->h, scale = watch->scale > 1 ? watch->scale : 1;
	const u32 x0 = watch->x0 * scale, y0 = watch->y0 * scale;
	const DkImage *image;
	u32 x = x0, y = y0;
	if (t->image == NULL || x0 + w * scale > t->image->width || y0 + h * scale > t->image->height || !read_room(r, w * h * 4))
		return false;
	image = &t->image->image;
	if (scale > 1)
	{
		/* Made the console's size on the GPU, filtered, and read at that */
		const float iw = (float)t->image->width, ih = (float)t->image->height;
		if (small_image != NULL && (small_image->width < w || small_image->height < h))
		{
			dk_image_give(small_image);
			small_image = NULL;
		}
		if (small_image == NULL)
			small_image = dk_image_take(DK_POOL_TARGET, 1024, w > 1024 || h > 512 ? 1024 : 512, 1);
		if (small_image == NULL || small_image->width < w || small_image->height < h)
			return false;
		dkc_set_target(&small_image->image, 0, NULL, small_image->width, small_image->height);
		dkc_draw_quad(t->image->descriptor, DKC_SAMPLER_LINEAR, DK_BLEND_OFF, 1.f, 0.f, 0.f, (float)w, (float)h,
				(float)x0 / iw, (float)y0 / ih, (float)(x0 + w * scale) / iw, (float)(y0 + h * scale) / ih);
		image = &small_image->image;
		x = y = 0;
	}
	return read_begin(r, image, x, y, w, h);
}

static void dk_rtt_read(const RttWatch *watch, u8 *scratch, RttWatchTake take)
{
	const u8 *rgba = NULL;
	dk_read *r = NULL;
	u32 i;
	(void)scratch;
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
	if (rgba == NULL)
		WARN_LOG(RENDERER, "deko3d: a render to a texture could not be read back\n");
	take(watch, rgba, (size_t)watch->w * 4);
}

/* (the texture cache's, never this module's to delete) */
static void dk_rtt_release(uintptr_t tex)
{
	(void)tex;
}

static void dk_rtt_prefetch(const RttWatch *const *watches, unsigned count)
{
	unsigned i;
	for (i = 0; i < count && i < READS_AHEAD; i++)
	{
		dk_read *r = &reads[read_next++ % READS_AHEAD];
		r->serial = rtt_read_begin(r, watches[i]) ? watches[i]->serial : 0;
	}
}

static const RttWatchBackend dk_rtt_backend = { dk_rtt_read, dk_rtt_release, dk_rtt_prefetch };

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

void dk_rtt_supersede(u32 addr, u32 x0, u32 y0, u32 width, u32 height)
{
	u32 stride, bytes;
	covered(&addr, x0, y0, &width, height, &stride, &bytes);
	if (bytes != 0)
		rtt_watch_supersede(addr, bytes);
}

void dk_rtt_watch(dk_texture *texture, u32 addr, u32 x0, u32 y0, u32 width, u32 height)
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
		rtt_watch_add(&watch, &dk_rtt_backend);
}

/* ---- The cache ---- */

static tex_map_t tex_cache;

static void tex_unmake(void *e)
{
	tex_give_back((dk_texture *)e);
}

dk_texture *dk_texcache_get(u32 tsp, u32 tcw, int area)
{
	return (dk_texture *)texcache_map_get(&tex_cache, &dk_texture_ops, tsp, tcw, area);
}

void dk_texcache_cleanup(void)
{
	texcache_map_collect(&tex_cache);
}

void dk_texcache_clear(void)
{
	texcache_map_clear(&tex_cache);
}

bool dk_textures_init(void)
{
	u32 i;
	if (!pool_init())
		return false;
	for (i = 0; i <= READS_AHEAD; i++)
		if (!dkc_memory_make(&reads[i].memory, READ_BYTES, DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuCached))
			return false;
	tex_map_init(&tex_cache, sizeof(dk_texture), NULL, tex_unmake);
	texcache_map_reserve_for(&tex_cache, pool.book.made);
	return true;
}

void dk_textures_term(void)
{
	u32 i;
	rtt_watch_term();
	if (tex_cache.elem != 0)
	{
		dk_texcache_clear();
		tex_map_free(&tex_cache);
	}
	memset(&tex_cache, 0, sizeof(tex_cache));
	small_image = NULL;
	/* (nothing of theirs is still to be read) */
	dkc_finish();
	for (i = 0; i <= READS_AHEAD; i++)
		dkc_memory_free(&reads[i].memory);
	memset(reads, 0, sizeof(reads));
	pool_term();
}
