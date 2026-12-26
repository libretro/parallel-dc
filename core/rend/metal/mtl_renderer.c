#define PVR_REGS_FOR_RENDERER	/* see hw/pvr/pvr_regs.h */
/* The Metal renderer (macOS, iOS, tvOS): translucent polygons sorted by
 * triangle, by strip or by pixel. docs/metal.md.
 *
 * It draws what the Vulkan per-triangle renderer draws, with its shaders
 * (mtl_air.inc): the TA context and its render passes, the shadows of
 * rend/shadows.h, the depth prepass of rend/sorter.h, renders to textures
 * that stay on the GPU until the game touches them in video memory
 * (rend/rtt_watch.h), the picture kept across a new context or a new size
 * (rend/last_picture.h), SSAA (rend/ssaa_rate.h). A frame is parsed where
 * the GPU reads it (rend/parse_arena.h).
 *
 * Every pipeline state is there before the first frame (mtl_context.c): a
 * polygon picks one. */
#include <math.h>
#include <string.h>
#include "mtl_context.h"
#include "mtl_texture.h"
#include "mtl_overlay.h"
#include "mtl_hdr.h"
#include "mtl_oit.h"
#include "mtl_ta.h"
#include "types.h"
#include "hw/pvr/Renderer_if.h"
#include "hw/pvr/ta_ctx.h"
#include "hw/pvr/ta.h"
#include "hw/pvr/pvr_mem.h"
#include "rend/sorter.h"
#include "rend/tileclip.h"
#include "rend/transform_matrix.h"
#include "rend/shadows.h"
#include "rend/depth_scale.h"
#include "rend/rtt_watch.h"
#include "rend/last_picture.h"
#include "rend/modvol_clip.h"
#include "rend/parse_arena.h"
#include "rend/rend_method.h"
#include "rend/ssaa_pattern.h"
#include "rend/ssaa_rate.h"
#include "rend/texconv.h"
#include "rend/tile/compute_frame.h"
#include "rend/vulkan/pso_key.h"

#define PPW(w, f) TAW_GET(w, f)

/* How a polygon is drawn: as it is; again where it is in a modifier volume
 * (rend/shadows.h); or for per-pixel sorting (draw_solid()) its depth alone,
 * and then what of it is out of the volumes and in one */
enum
{
	SHADOW_PASS_NONE, SHADOW_PASS_LATER_WINS, SHADOW_PASS_EARLIER_WINS,
	SHADOW_PASS_DEPTH, SHADOW_PASS_OUTSIDE, SHADOW_PASS_INSIDE
};

/* A rectangle: left, top, right, bottom */
typedef int mtl_rect[4];

/* (8 to 2048 pixels a side: what a pixel clip can reach) */
#define RTT_SIZES 9

static struct
{
	bool ready;
	transform_matrix_t matrices;

	/* The depth and stencil, for the screen, and for renders to textures of
	 * each size there is, by its log2 - 3: a pass's textures are of one
	 * size. A pass clears them and leaves nothing in them. */
	void *depth;
	u32 depth_width, depth_height;
	void *rtt_depth[RTT_SIZES][RTT_SIZES];
	u32 rtt_scale;					/* what those are made for */
	/* SSAA: the samples the screen is drawn into, and theirs */
	u32 samples;					/* a pixel; 1: none */
	void *sample_color, *sample_depth;
	void *sample_beside;			/* per-pixel sorting puts them together into these, in turns */
	u32 samples_width, samples_height;
	bool samples_now;				/* what is being drawn goes there */

	/* The fog table, two rows of 128, and the palette, a row of 1024 */
	void *fog_texture, *palette_texture;
	u8 fog_uploaded[256];
	bool fog_uploaded_valid;
	bool palette_uploaded;

	/* What a frame is parsed into, a slice for each there can be in flight:
	 * shared memory, which the draws read where it is */
	parse_arena_t arena;
	void *arena_buffer;
	int arena_slice;				/* this frame's, or -1: it is copied */
	u32 parsed_here, parsed_copied;
	/* A render whose geometry the GPU made (mtl_ta.c, pvrrc.gpu) */
	mtl_span constants;				/* its vertex constants */
	mtl_span gpu_indices, gpu_sorted;
	bool sorted_draws;				/* what is drawn now is by the sorted ones */

	/* The last picture drawn to the screen, or the one kept from the
	 * context before (rend/last_picture.h) */
	mtl_picture *last_picture;
	mtl_image *kept_picture;
	mtl_picture *target;				/* the screen's, being drawn */
	/* With the chip's write-out (reicast_pvr2_scaler), what the scene is
	 * drawn into: the screen's picture is made from it */
	mtl_image *scene;
	u32 write_out;					/* this frame's words for it, 0: none */

	mtl_texture *rtt_texture;
	u32 rtt_addr;

	mtl_rect base_scissor;

	/* Per-pixel sorting (mtl_oit.c), where the option asks for it and the
	 * device can */
	bool per_pixel;
	bool on_picture;				/* the pass that is open is into the picture, with SSAA too */
	bool lists_now;					/* the render being drawn has lists */
	bool keeping;					/* draw_poly()'s go in them */
	/* What the pixels are put together from and into, in turns: the
	 * picture, and one beside it */
	mtl_image *beside;				/* the screen's */
	void *turns[2];
	u32 turns_left;					/* passes with lists still to come */
	u32 lists_bands;				/* what the render is drawn in */
	mtl_target pass;				/* the one being drawn into, but for its colour */
	u32 view_width, view_height;	/* the part of it that is drawn in */
	void *sink;						/* a colour nobody reads, for the volumes' passes */

	/* Per-triangle sort results, and their depth prepasses */
	grow_buf_t sorted_passes;
	grow_buf_t prepass_passes;

	/* The framebuffer the game wrote itself, for a frame that is that */
	mtl_image *fb_image;
	bool have_modvols;
} mtlr;

/* Of a frame of the screen each, and one more: renders to textures between
 * them take what is free */
#define ARENA_SLICES 4

static bool make_depth(u32 width, u32 height)
{
	if (mtlr.depth_width == width && mtlr.depth_height == height)
		return true;
	mtlc_release(&mtlr.depth);
	mtlr.depth_width = mtlr.depth_height = 0;
	/* (a pass that puts pixels together can come between two that use it) */
	mtlr.depth = mtlr.per_pixel ? mtlc_attachment_kept_new(MTLC_DEPTH_STENCIL, width, height, 1)
			: mtlc_attachment_new(MTLC_DEPTH_STENCIL, width, height, 1);
	if (mtlr.depth == NULL)
	{
		WARN_LOG(RENDERER, "Metal: no memory for a depth buffer of %u x %u\n", width, height);
		return false;
	}
	mtlr.depth_width = width;
	mtlr.depth_height = height;
	return true;
}

/* The one of a render to a texture of 2^(@lw + 3) by 2^(@lh + 3) */
static void *rtt_depth(u32 lw, u32 lh)
{
	void **depth = &mtlr.rtt_depth[lw][lh];
	if (*depth == NULL)
		*depth = (mtlr.per_pixel ? mtlc_attachment_kept_new : mtlc_attachment_new)(MTLC_DEPTH_STENCIL,
				(8u << lw) * mtlr.rtt_scale, (8u << lh) * mtlr.rtt_scale, 1);
	return *depth;
}

/* Every one, where they are in tile memory alone and take none; elsewhere
 * those of the sizes the texture pool has pictures for (rend/tex_pool.h),
 * and another when a game first draws one */
static void make_rtt_depths(void)
{
	const u32 scale = settings.rend.RenderToTextureUpscale > 1 ? (u32)settings.rend.RenderToTextureUpscale : 1;
	u32 lw, lh;
	if (mtlr.rtt_scale == scale)
		return;
	mtlr.rtt_scale = scale;
	for (lw = 0; lw < RTT_SIZES; lw++)
		for (lh = 0; lh < RTT_SIZES; lh++)
			mtlc_release(&mtlr.rtt_depth[lw][lh]);
	for (lw = 0; lw < RTT_SIZES; lw++)
		for (lh = 0; lh < RTT_SIZES; lh++)
			if ((mtlc.tiled && !mtlr.per_pixel) || mtl_pool_has_target((8u << lw) * mtlr.rtt_scale, (8u << lh) * mtlr.rtt_scale))
				rtt_depth(lw, lh);
}

/* SSAA's samples a pixel: what the option asks, as far as the device and
 * the video memory budget go. In tile memory they take none of it. */
static u32 samples_wanted(u32 width, u32 height)
{
	const u32 asked = settings.rend.Ssaa > 1 ? (u32)settings.rend.Ssaa : 1;
	const u32 sample_kib = ssaa_per_sample_kib(width, height, mtlr.per_pixel ? 4 + 4 + 8 : 4 + 8);
	const u32 device = ssaa_device_samples(asked, mtlc.sample_counts);
	u32 samples;
	if (asked == 1)
		return 1;
	samples = ssaa_clamp_samples(device, vram_budget_available_kib(&mtlc.vram_budget), 0, mtlc.tiled && !mtlr.per_pixel ? 0 : sample_kib);
	NOTICE_LOG(RENDERER, "Metal: SSAA %u samples a pixel (asked %u, the device can draw %u; %u MB a sample%s)\n",
			samples, asked, device, sample_kib >> 10, mtlc.tiled && !mtlr.per_pixel ? ", in tile memory" : "");
	return samples;
}

/* The samples, and the pipeline states that draw into them: made with the
 * renderer, and again with the size (a change of the option is one).
 * Without them the picture is drawn as without SSAA. */
static void make_samples(u32 width, u32 height)
{
	const u32 samples = samples_wanted(width, height);
	if (samples == mtlr.samples && (samples == 1 || (mtlr.samples_width == width && mtlr.samples_height == height)))
		return;
	mtlc_release(&mtlr.sample_color);
	mtlc_release(&mtlr.sample_beside);
	mtlc_release(&mtlr.sample_depth);
	mtlr.samples = 1;
	if (samples > 1)
	{
		/* (read as they are where the pixels are put together) */
		mtlr.sample_color = mtlr.per_pixel ? mtlc_attachment_kept_new(MTLC_RGBA8, width, height, samples)
				: mtlc_attachment_new(MTLC_RGBA8, width, height, samples);
		mtlr.sample_beside = mtlr.per_pixel ? mtlc_attachment_kept_new(MTLC_RGBA8, width, height, samples) : NULL;
		mtlr.sample_depth = mtlr.per_pixel ? mtlc_attachment_kept_new(MTLC_DEPTH_STENCIL, width, height, samples)
				: mtlc_attachment_new(MTLC_DEPTH_STENCIL, width, height, samples);
	}
	if (!mtlc_samples_set(samples) || (samples > 1 && (mtlr.sample_color == NULL || mtlr.sample_depth == NULL
					|| (mtlr.per_pixel && mtlr.sample_beside == NULL))))
	{
		WARN_LOG(RENDERER, "Metal: SSAA off: it could not be set up\n");
		mtlc_release(&mtlr.sample_color);
		mtlc_release(&mtlr.sample_beside);
		mtlc_release(&mtlr.sample_depth);
		mtlc_samples_set(1);
		return;
	}
	mtlr.samples = samples;
	mtlr.samples_width = width;
	mtlr.samples_height = height;
}

static bool make_tables(void)
{
	mtlr.fog_texture = mtlc_texture_new(MTLC_R8, 128, 2, 1, false);
	mtlr.palette_texture = mtlc_texture_new(MTLC_RGBA8, 1024, 1, 1, false);
	mtlr.fog_uploaded_valid = mtlr.palette_uploaded = false;
	return mtlr.fog_texture != NULL && mtlr.palette_texture != NULL;
}

/* (without it, frames are parsed in the processor's own memory and copied) */
static void make_arena(void)
{
	size_t room[PARSE_ARENA_PARTS], bytes;
	u8 *cpu;
	tactx_arena_rooms(room);
	bytes = parse_arena_layout(&mtlr.arena, room, ARENA_SLICES, 256);
	if (bytes == 0)
		return;
	mtlr.arena_buffer = mtlc_buffer_new(bytes, &cpu);
	if (mtlr.arena_buffer != NULL)
		parse_arena_bind(&mtlr.arena, cpu);
}

/* The frame's lists its own again */
static void detach_parse(void)
{
	parse_arena_detach(&mtlr.arena);
	mtlr.arena_slice = -1;
}

/* What the write-out wants, while the option has it on: made with the
 * renderer, and again with the size (a change of the option is one) */
static bool make_scene(u32 width, u32 height)
{
	if (mtlr.scene != NULL && !compute_frame_scalers_off && mtlr.scene->width == width && mtlr.scene->height == height)
		return true;
	mtl_image_give(mtlr.scene);
	mtlr.scene = compute_frame_scalers_off ? NULL : mtl_image_take(MTL_POOL_TARGET, width, height, 1);
	return mtlr.scene != NULL || compute_frame_scalers_off;
}

/* Per-pixel sorting's, for the size and the samples there are. Without
 * them translucent polygons are sorted per triangle. */
static void make_lists(u32 width, u32 height)
{
	const u32 scale = settings.rend.RenderToTextureUpscale > 1 ? (u32)settings.rend.RenderToTextureUpscale : 1;
	if (!mtlr.per_pixel)
		return;
	if (mtlr.beside == NULL || mtlr.beside->width != width || mtlr.beside->height != height)
	{
		mtl_image_give(mtlr.beside);
		mtlr.beside = mtl_image_take(MTL_POOL_TARGET, width, height, 1);
		mtlc_release(&mtlr.sink);
		mtlr.sink = mtlc.tiled ? mtlc_attachment_new(MTLC_RGBA8, width, height, 1) : NULL;
	}
	if (mtlr.beside != NULL && mtl_oit_make(width, height, mtlr.samples, scale) && mtlc_lists_set(true))
		return;
	WARN_LOG(RENDERER, "Metal: per-pixel sorting could not be set up; per triangle\n");
	mtlr.per_pixel = false;
	mtl_oit_term();
	mtlc_lists_set(false);
}

static void mtl_term(void);

/* Everything a frame needs is made here: the images, the depth buffer and
 * the screen's pictures at the size it is, and room for the sorter */
static bool mtl_init(void)
{
	bool made;
	if (mtlc.device == NULL)
	{
		WARN_LOG(RENDERER, "Metal: no device\n");
		return false;
	}
	mtlc_pool_begin();
	memset(&mtlr, 0, sizeof(mtlr));
	mtlr.ready = true;
	mtlr.samples = 1;
	mtlr.arena_slice = -1;
	mtlr.per_pixel = rend_per_pixel_wanted && mtlc.stores;
	if (rend_per_pixel_wanted && !mtlc.stores)
		NOTICE_LOG(RENDERER, "Metal: this GPU or system has no writes to memory from fragment functions; sorting per triangle\n");
	SortPassesReserve(&mtlr.sorted_passes);
	SortPassesReserve(&mtlr.prepass_passes);
	transform_matrix_init(&mtlr.matrices, false);
	palette_updated = true;
	made = make_tables() && mtl_textures_init() && mtl_overlay_init();
	if (made)
	{
		make_arena();
		make_rtt_depths();
	}
	if (made && screen_width > 0 && screen_height > 0)
	{
		make_samples((u32)screen_width, (u32)screen_height);
		made = make_depth((u32)screen_width, (u32)screen_height) && make_scene((u32)screen_width, (u32)screen_height)
				&& mtlc_pictures_make((u32)screen_width, (u32)screen_height);
		make_lists((u32)screen_width, (u32)screen_height);
		mtl_ta_setup(ta_gpu_wanted() && !mtlr.per_pixel);
		mtl_hdr_prepare((u32)screen_width, (u32)screen_height);
	}
	mtlc_pool_end();
	if (!made)
	{
		WARN_LOG(RENDERER, "Metal: the renderer could not be set up\n");
		mtl_term();
	}
	return made;
}

static void mtl_term(void)
{
	int i;
	if (!mtlr.ready)
		return;
	mtlc_pool_begin();
	/* (every command that reads what goes is done) */
	mtlc_finish();
	mtl_ta_term();
	ta_set_modvol_clip(false);
	ta_set_flat_strips(false);
	detach_parse();
	if (mtlr.parsed_here + mtlr.parsed_copied != 0)
		NOTICE_LOG(RENDERER, "Metal: %u renders parsed where the GPU reads them, %u copied there\n",
				mtlr.parsed_here, mtlr.parsed_copied);
	mtl_overlay_term();
	mtl_textures_term();
	SortPassesFree(&mtlr.sorted_passes);
	SortPassesFree(&mtlr.prepass_passes);
	mtlc_release(&mtlr.arena_buffer);
	mtl_oit_term();
	mtlc_lists_set(false);
	mtlc_release(&mtlr.sink);
	mtlc_release(&mtlr.depth);
	for (i = 0; i < RTT_SIZES * RTT_SIZES; i++)
		mtlc_release(&mtlr.rtt_depth[i / RTT_SIZES][i % RTT_SIZES]);
	mtlc_release(&mtlr.sample_color);
	mtlc_release(&mtlr.sample_beside);
	mtlc_release(&mtlr.sample_depth);
	mtlc_release(&mtlr.fog_texture);
	mtlc_release(&mtlr.palette_texture);
	mtlc_pool_end();
	memset(&mtlr, 0, sizeof(mtlr));
}

/* The size rendered at has changed, and the context is the same: the
 * pictures the frontend is done with are made again now, the others when
 * they are next drawn into, and the last one goes on being what the next
 * render starts from */
static void mtl_resize(int w, int h)
{
	if (!mtlr.ready || w <= 0 || h <= 0)
		return;
	mtlc_pool_begin();
	make_samples((u32)w, (u32)h);
	make_depth((u32)w, (u32)h);
	make_scene((u32)w, (u32)h);
	mtlc_pictures_make((u32)w, (u32)h);
	make_lists((u32)w, (u32)h);
	mtl_hdr_prepare((u32)w, (u32)h);
	mtlc_pool_end();
}

static u64 mtl_get_texture(u32 tsp, u32 tcw, int area)
{
	mtl_texture *t = mtl_texcache_get(tsp, tcw, area);
	if (t->image == NULL)
		texcache_create(&t->base);
	/* update if needed */
	if (texcache_needs_update(&t->base))
		texcache_update(&t->base);
	else if (texcache_custom_available(&t->base))
		texcache_check_custom(&t->base);
	return (u64)(uintptr_t)t;
}

/* A picture kept from the context before: the first render to the screen
 * starts from it */
static void check_kept_picture(void)
{
	int width, height;
	const u8 *pixels = last_picture(&width, &height);
	if (pixels == NULL)
		return;
	mtl_image_give(mtlr.kept_picture);
	mtlr.kept_picture = mtl_image_take(MTL_POOL_32, (u32)width, (u32)height, 1);
	if (mtlr.kept_picture != NULL && !mtl_image_write(mtlr.kept_picture, pixels))
	{
		mtl_image_give(mtlr.kept_picture);
		mtlr.kept_picture = NULL;
	}
}

static bool upload_table(void *texture, u32 width, u32 height, const void *data, u32 bytes)
{
	const mtl_span to = mtlc_ring_take(bytes);
	if (to.cpu == NULL)
		return false;
	memcpy(to.cpu, data, bytes);
	mtlc_copy_to_texture(texture, 0, 0, 0, width, height, &to, 0, bytes / height, height);
	return true;
}

/* Uploaded when they differ from what the GPU has */
static void check_tables(void)
{
	u8 fog[256];
	MakeFogTexture(fog);
	if (!mtlr.fog_uploaded_valid || memcmp(mtlr.fog_uploaded, fog, sizeof(fog)))
	{
		mtlr.fog_uploaded_valid = upload_table(mtlr.fog_texture, 128, 2, fog, sizeof(fog));
		memcpy(mtlr.fog_uploaded, fog, sizeof(fog));
	}
	if (palette_updated || !mtlr.palette_uploaded)
	{
		mtlr.palette_uploaded = upload_table(mtlr.palette_texture, 1024, 1, palette32_ram, 1024 * 4);
		palette_updated = !mtlr.palette_uploaded;
	}
}

/* ---- A frame the game wrote to the framebuffer itself ---- */

/* Converted straight to where the GPU copies it from */
static bool upload_framebuffer(void)
{
	FramebufferRead fb;
	mtl_span to;
	if (FB_R_SIZE.fb_x_size == 0 || FB_R_SIZE.fb_y_size == 0)
		return false;
	ReadFramebufferGeometry(&fb);
	if (mtlr.fb_image == NULL || mtlr.fb_image->width != (u32)fb.width || mtlr.fb_image->height != (u32)fb.height)
	{
		mtl_image_give(mtlr.fb_image);
		mtlr.fb_image = mtl_image_take(MTL_POOL_32, (u32)fb.width, (u32)fb.height, 1);
		if (mtlr.fb_image == NULL)
			return false;
	}
	to = mtlc_ring_take((size_t)fb.width * fb.height * 4);
	if (to.cpu == NULL)
		return false;
	ReadFramebufferTo(&fb, to.cpu, (size_t)fb.width * 4);
	mtlc_copy_to_texture(mtlr.fb_image->texture, 0, 0, 0, (u32)fb.width, (u32)fb.height, &to, 0, (u32)fb.width * 4, (u32)fb.height);
	return true;
}

static bool process(TA_context *ctx)
{
	bool result;
	if (!mtlr.ready)
		return false;
	/* A frame of the screen the GPU has no room for is left out: nothing is
	 * waited for. A render to a texture is not, as the game may read it. */
	if (ctx->rend.isRTT)
		mtlc_render_room();
	else if (!mtlc_frame_room())
		return false;
	if (!mtlc_begin())
		return false;
	if (!ctx->rend.isRTT)
		mtl_overlay_prepare();
	if (ctx->rend.isRenderFramebuffer)
		return upload_framebuffer();
	if (!ctx->rend.isRTT)
		check_kept_picture();

	if (KillTex)
	{
		/* what was rendered to a texture and is not in video memory yet goes there before its picture does */
		rtt_watch_flush();
		mtl_texcache_clear();
	}

	/* the modifier volumes' triangles far off the screen cut before the GPU clips them (rend/modvol_clip.h) */
	ta_set_modvol_clip(true);
	/* (SSAA draws flat strips at a single rate: the parse looks for them) */
	ta_set_flat_strips(mtlr.samples > 1);
	/* into a slice of what the GPU reads, where there is one: the draws read
	 * it there (with the background polygon's four vertices FillBGP() wrote,
	 * at the head of the list the parse empties and takes them back in) */
	detach_parse();
	if (mtl_ta_decode(ctx, &result))
	{
		/* (made and drawn on the GPU) */
		mtl_texcache_cleanup();
		if (result)
			check_tables();
		return result;
	}
	if (mtlr.arena_buffer != NULL)
	{
		const int slice = mtlc_slice_free(ARENA_SLICES);
		ta_list_t *lists[PARSE_ARENA_PARTS];
		tactx_arena_lists(ctx, lists);
		if (slice >= 0 && parse_arena_attach(&mtlr.arena, (unsigned)slice, lists, 4 * sizeof(Vertex)))
			mtlr.arena_slice = slice;
	}
	result = ta_parse_vdrc(ctx);
	mtl_texcache_cleanup();
	if (result)
		check_tables();
	else
		detach_parse();
	return result;
}

static bool mtl_process(TA_context *ctx)
{
	bool result;
	mtlc_pool_begin();
	result = process(ctx);
	mtlc_pool_end();
	return result;
}

/* ---- Clipping ---- */

static int set_tile_clip(u32 val, int *rect)
{
	int clip[4] = { 0, 0, 0, 0 };
	const int clipmode = tile_clip(val, &mtlr.matrices.viewport, clip);
	if (clipmode == TILECLIP_OUTSIDE)
		intersect_clip_rect(clip, mtlr.base_scissor[0], mtlr.base_scissor[1],
				mtlr.base_scissor[2] - mtlr.base_scissor[0], mtlr.base_scissor[3] - mtlr.base_scissor[1]);
	rect[0] = clip[0];
	rect[1] = clip[1];
	rect[2] = clip[0] + clip[2];
	rect[3] = clip[1] + clip[3];
	return clipmode;
}

static void set_rect(int *r, int left, int top, int right, int bottom)
{
	r[0] = left;
	r[1] = top;
	r[2] = right;
	r[3] = bottom;
}

/* (lroundf()'s: half away from zero, and no less than 0) */
static int round_at_least_0(float v)
{
	const long r = tileclip_round(v);
	return (int)(r > 0 ? r : 0);
}

static void set_base_scissor(void)
{
	const xform *scissor = &mtlr.matrices.scissor;
	float min_x, width, min_y, height;
	int x, y;
	if (settings.rend.WideScreen && !transform_matrix_clipped(&mtlr.matrices))
	{
		set_rect(mtlr.base_scissor, 0, 0, screen_width, screen_height);
		return;
	}
	transform_matrix_clip_x(&mtlr.matrices, &min_x, &width);
	min_y = xform_y(scissor, pvrrc.fb_Y_CLIP.min);
	height = xform_h(scissor, pvrrc.fb_Y_CLIP.max - pvrrc.fb_Y_CLIP.min + 1);
	if (width < 0)
	{
		min_x += width;
		width = -width;
	}
	if (height < 0)
	{
		min_y += height;
		height = -height;
	}
	x = round_at_least_0(min_x);
	y = round_at_least_0(min_y);
	set_rect(mtlr.base_scissor, x, y, x + round_at_least_0(width), y + round_at_least_0(height));
}

/* ---- The geometry ---- */

/* Metal takes a flat triangle's colours from its first vertex, and the
 * PowerVR from its last: the last's are copied onto the first, as in the
 * Vulkan and Direct3D renderers. (After the sort, which reads none.) */
static void set_provoking_vertices(const PolyParam *list, int used, Vertex *vertices, const u32 *indices)
{
	int i;
	for (i = 0; i < used; i++)
	{
		const PolyParam *pp = &list[i];
		u32 n;
		if (PPW(pp->pcw, PCW_Gouraud) || pp->count <= 2)
			continue;
		for (n = 0; n < pp->count - 2; n++)
		{
			Vertex *vertex = &vertices[indices[pp->first + n]];
			const Vertex *last = &vertices[indices[pp->first + n + 2]];
			memcpy(vertex->col, last->col, 4);
			memcpy(vertex->vtx_spc, last->vtx_spc, 4);
			/* (the second volume's, which per-pixel sorting draws) */
			memcpy(vertex->col1, last->col1, 4);
			memcpy(vertex->spc1, last->spc1, 4);
		}
	}
}

/* The frame's lists where the GPU reads them - where they were parsed, or
 * copied there - and the sorted passes' indices written after the frame's */
static bool gpu_geometry(void)
{
	mtl_span vertices, modvols;
	const bool clipped = TA_LIST_USED(pvrrc.mv_clip, ModTriangle) != 0;
	mtl_ta_geometry(&vertices, &mtlr.gpu_indices, &modvols, &mtlr.gpu_sorted);
	if (clipped)
	{
		/* (the volumes' triangles cut far off the screen are the processor's) */
		modvols = mtlc_ring_take(TA_LIST_BYTES(pvrrc.mv_clip));
		if (modvols.cpu == NULL)
			return false;
		memcpy(modvols.cpu, TA_LIST_HEAD(pvrrc.mv_clip, ModTriangle), TA_LIST_BYTES(pvrrc.mv_clip));
	}
	mtlr.have_modvols = clipped || pvrrc.gpu_modtrig != 0;
	mtlc_set_geometry(&vertices, &modvols, &mtlr.gpu_indices);
	return true;
}

static bool upload_geometry(void)
{
	const u32 vertex_bytes = TA_LIST_BYTES(pvrrc.verts);
	const u32 index_bytes = TA_LIST_BYTES(pvrrc.idx);
	const u32 sorted_bytes = SortPassesRoom() * sizeof(u32);
	/* (the volumes' triangles with those far off the screen cut, when the frame has them: rend/modvol_clip.h) */
	const bool clipped = TA_LIST_USED(pvrrc.mv_clip, ModTriangle) != 0;
	const u32 modvol_bytes = clipped ? TA_LIST_BYTES(pvrrc.mv_clip) : TA_LIST_BYTES(pvrrc.modtrig);
	Vertex *verts = TA_LIST_HEAD(pvrrc.verts, Vertex);
	const u32 *idx = TA_LIST_HEAD(pvrrc.idx, u32);
	mtl_span vertices, modvols, indices;
	/* (a slice's room for them is what a frame can have) */
	const bool here = mtlr.arena_slice >= 0
			&& (size_t)index_bytes + sorted_bytes <= mtlr.arena.space[PARSE_ARENA_IDX];
	u32 *sorted;
	if (pvrrc.gpu)
		return mtlr.constants.cpu != NULL && gpu_geometry();
	if (here)
	{
		const parse_arena_t *a = &mtlr.arena;
		const unsigned slice = (unsigned)mtlr.arena_slice;
		vertices.buffer = modvols.buffer = indices.buffer = mtlr.arena_buffer;
		vertices.cpu = modvols.cpu = NULL;
		vertices.offset = parse_arena_offset(a, slice, PARSE_ARENA_VERTS);
		modvols.offset = parse_arena_offset(a, slice, clipped ? PARSE_ARENA_MV_CLIP : PARSE_ARENA_MODTRIG);
		indices.offset = parse_arena_offset(a, slice, PARSE_ARENA_IDX);
		indices.cpu = (u8 *)TA_LIST_HEAD(pvrrc.idx, u32);
		mtlc_slice_use(mtlr.arena_slice);
		mtlr.parsed_here++;
	}
	else
	{
		vertices = mtlc_ring_take(vertex_bytes);
		indices = mtlc_ring_take((size_t)index_bytes + sorted_bytes);
		modvols = modvol_bytes != 0 ? mtlc_ring_take(modvol_bytes) : vertices;
		if (vertices.cpu == NULL || indices.cpu == NULL || modvols.cpu == NULL)
			return false;
		mtlr.parsed_copied++;
	}
	sorted = (u32 *)(void *)(indices.cpu + index_bytes);
	if (!mtlr.lists_now)
		SortPassesTo(&mtlr.sorted_passes, &mtlr.prepass_passes, sorted, true, true);
	set_provoking_vertices(TA_LIST_HEAD(pvrrc.global_param_op, PolyParam), TA_LIST_USED(pvrrc.global_param_op, PolyParam), verts, idx);
	set_provoking_vertices(TA_LIST_HEAD(pvrrc.global_param_pt, PolyParam), TA_LIST_USED(pvrrc.global_param_pt, PolyParam), verts, idx);
	set_provoking_vertices(TA_LIST_HEAD(pvrrc.global_param_tr, PolyParam), TA_LIST_USED(pvrrc.global_param_tr, PolyParam), verts, idx);
	if (!here)
	{
		memcpy(vertices.cpu, verts, vertex_bytes);
		memcpy(indices.cpu, idx, index_bytes);
		if (modvol_bytes != 0)
			memcpy(modvols.cpu, clipped ? (const u8 *)TA_LIST_HEAD(pvrrc.mv_clip, ModTriangle)
					: (const u8 *)TA_LIST_HEAD(pvrrc.modtrig, ModTriangle), modvol_bytes);
	}
	mtlr.have_modvols = modvol_bytes != 0;
	mtlc_set_geometry(&vertices, &modvols, &indices);
	return true;
}

/* What the shaders read of the frame */
static void setup_frame(void)
{
	/* (its clip space has y going down, as Vulkan's: the vertex functions
	 * turn it over) */
	const xform *normal = &mtlr.matrices.normal;
	const u8 *fog_colvert_bgra = (const u8 *)&FOG_COL_VERT;
	const u8 *fog_colram_bgra = (const u8 *)&FOG_COL_RAM;
	const u8 *fog_density = (const u8 *)&FOG_DENSITY;
	mtl_vertex_constants vertex;
	mtl_fragment_constants fragment;
	int i;

	memset(&vertex, 0, sizeof(vertex));
	vertex.normal_matrix[0] = normal->sx;
	vertex.normal_matrix[5] = normal->sy;
	vertex.normal_matrix[10] = normal->sz;
	vertex.normal_matrix[12] = normal->tx;
	vertex.normal_matrix[13] = normal->ty;
	vertex.normal_matrix[14] = normal->tz;
	vertex.normal_matrix[15] = 1.f;
	vertex.depth_scale = pvr_depth_scale(pvrrc.fZ_max);
	vertex.depth_mul = 1.f / normal->sz;

	memset(&fragment, 0, sizeof(fragment));
	for (i = 0; i < 4; i++)
	{
		/* (A R G B from the top) */
		const u32 shift = i == 3 ? 24 : 16 - 8 * (u32)i;
		fragment.color_clamp_min[i] = ((pvrrc.fog_clamp_min >> shift) & 0xFF) / 255.0f;
		fragment.color_clamp_max[i] = ((pvrrc.fog_clamp_max >> shift) & 0xFF) / 255.0f;
	}
	for (i = 0; i < 3; i++)
	{
		fragment.fog_col_vert[i] = fog_colvert_bgra[2 - i] / 255.0f;
		fragment.fog_col_ram[i] = fog_colram_bgra[2 - i] / 255.0f;
	}
	/* half a step under the reference: see the same in gles/gles.c */
	fragment.alpha_test_value = ((PT_ALPHA_REF & 0xFF) - 0.5f) / 255.0f;
	/* (bit 7 of the mantissa is the ones, the rest its fraction) */
	fragment.fog_density = fog_density[1] / 128.0f * (float)pow(2.0f, (float)(s8)fog_density[0]);
	fragment.shade_scale_factor = FPU_SHAD_SCALE.scale_factor / 256.f;
	mtlc_set_frame(&vertex, &fragment, mtlr.fog_texture, mtlr.palette_texture);
	if (pvrrc.gpu)
	{
		/* (all but the scale, which the GPU writes: the frame's farthest depth is its to know) */
		const size_t scale = offsetof(mtl_vertex_constants, depth_scale), after = scale + sizeof(float);
		memcpy(mtlr.constants.cpu, &vertex, scale);
		memcpy(mtlr.constants.cpu + after, (const u8 *)&vertex + after, sizeof(vertex) - after);
		mtlc_set_vertex_constants(&mtlr.constants);
	}
}

/* ---- The polygons, as the Vulkan renderer's vk_drawer.c draws them ---- */

static float palette_index_of(const PolyParam *poly)
{
	if (PPW(poly->tcw, TCW_PixelFmt) == TA_PIXEL_4BPP)
		return ((float)(PPW(poly->tcw, TCW_PalSelect) << 4) + 0.5f) / 1024.f;
	return ((float)((PPW(poly->tcw, TCW_PalSelect) >> 4) << 8) + 0.5f) / 1024.f;
}

/* Only the part of the polygon inside @within, if there is one, and of
 * its own clip: false if that is nothing */
static bool scissor_poly(int clipmode, const int *own, const int *within)
{
	const int *clip = clipmode == TILECLIP_OUTSIDE ? own : mtlr.base_scissor;
	mtl_rect r;
	if (within == NULL)
		return mtlc_set_scissor(clip);
	set_rect(r, within[0] > clip[0] ? within[0] : clip[0], within[1] > clip[1] ? within[1] : clip[1],
			within[2] < clip[2] ? within[2] : clip[2], within[3] < clip[3] ? within[3] : clip[3]);
	return mtlc_set_scissor(r);
}

/* The polygon's texture, or NULL where it has none (or none could be made) */
static const mtl_texture *poly_texture(const PolyParam *poly)
{
	const mtl_texture *t = PPW(poly->pcw, PCW_Texture) ? (const mtl_texture *)(uintptr_t)poly->texid : NULL;
	return t != NULL && t->image != NULL ? t : NULL;
}

/* ...bound, where a function that samples none has it bound all the same:
 * one that serves every polygon names it. */
static void set_texture(const mtl_texture *texture, u32 tsp, mtl_poly_constants *constants)
{
	if (texture == NULL)
	{
		if (mtlc.bound.texture == NULL)
			mtlc_set_texture(mtlr.palette_texture, MTLC_SAMPLER_POINT);
		return;
	}
	mtlc_set_texture(texture->image->texture, mtlc_poly_sampler(tsp));
	if (texture->image->levels > 1)
	{
		constants->lod_bias = mtlc_poly_bias(tsp);
		constants->texture_size[0] = (float)texture->image->width;
		constants->texture_size[1] = (float)texture->image->height;
	}
}

/* @second: shaded with its second volume's words, which are @poly's here */
static void draw_poly(u32 listType, bool sortTriangles, const PolyParam *poly, u32 first, u32 count,
		int shadowPass, bool second, const int *within)
{
	const mtl_texture *texture;
	const u32 pixelFmt = PPW(poly->tcw, TCW_PixelFmt);
	mtl_poly_constants constants;
	mtl_rect clip;
	const bool gouraud = PPW(poly->pcw, PCW_Gouraud) != 0;
	const bool again = shadowPass == SHADOW_PASS_LATER_WINS || shadowPass == SHADOW_PASS_EARLIER_WINS;
	int clipmode, rate, stencil = MTL_STENCIL_NONE, blend = MTL_BLEND_NONE;
	bool palette, trilinear, discards, depthWrite;
	u32 key, depthFunc, reference = 0;
	clipmode = set_tile_clip(poly->tileclip, clip);
	if (!scissor_poly(clipmode, clip, within))
		return;

	texture = poly_texture(poly);
	palette = tex_gpu_paletted(poly->tsp, poly->tcw, second);
	trilinear = PPW(poly->tsp, TSP_FilterMode) > 1 && PPW(poly->pcw, PCW_Texture) && listType != ListType_Punch_Through
			&& PPW(poly->tcw, TCW_MipMapped) == 1;
	/* What the Vulkan renderer has a pipeline for, as its key */
	key = ((u32)(listType == ListType_Punch_Through) << TRI_SC_ALPHA_TEST)
			| ((u32)(clipmode == TILECLIP_INSIDE) << TRI_SC_CLIP_INSIDE)
			| (PPW(poly->tsp, TSP_UseAlpha) << TRI_SC_USE_ALPHA)
			| ((u32)(texture != NULL) << TRI_SC_TEXTURE)
			| ((u32)(PPW(poly->tsp, TSP_IgnoreTexA) || pixelFmt == TA_PIXEL_565) << TRI_SC_IGNORE_TEX_A)
			| ((PPW(poly->tsp, TSP_ShadInstr) & 3) << TRI_SC_SHAD_INSTR)
			| (PPW(poly->pcw, PCW_Offset) << TRI_SC_OFFSET)
			| ((PPW(poly->tsp, TSP_FogCtrl) & 3) << TRI_SC_FOG_CTRL)
			| ((u32)(pixelFmt == TA_PIXEL_BUMPMAP) << TRI_SC_BUMP_MAP)
			| (PPW(poly->tsp, TSP_ColorClamp) << TRI_SC_CLAMPING)
			| ((u32)trilinear << TRI_SC_TRILINEAR)
			| ((u32)palette << TRI_SC_PALETTE)
			| ((u32)(again || (shadowPass == SHADOW_PASS_INSIDE && !second)) << TRI_SC_SHADOWED);
	if (gouraud)
		key |= MTL_KEY_GOURAUD;
	discards = (key & ((1u << TRI_SC_ALPHA_TEST) | (1u << TRI_SC_CLIP_INSIDE))) != 0;

	/* (nothing of a polygon's constants that it does not read, so that
	 * the next one alike has none to set) */
	memset(&constants, 0, sizeof(constants));
	if (clipmode == TILECLIP_INSIDE)
	{
		constants.clip_test[0] = (float)clip[0];
		constants.clip_test[1] = (float)clip[1];
		constants.clip_test[2] = (float)clip[2];
		constants.clip_test[3] = (float)clip[3];
	}
	if (trilinear)
	{
		constants.trilinear_alpha = 0.25f * (float)(PPW(poly->tsp, TSP_MipMapD) & 0x3);
		if (PPW(poly->tsp, TSP_FilterMode) == 2)
			/* Trilinear pass A */
			constants.trilinear_alpha = 1.f - constants.trilinear_alpha;
	}
	if (palette)
		constants.palette_index = palette_index_of(poly);
	constants.key = (s32)key;
	set_texture(texture, poly->tsp, &constants);
	if (!mtlr.keeping)
		mtlc_set_poly(&constants);
	mtlc_set_vertices(MTL_VERTICES_MAIN);
	mtlc_set_second(second);

	/* Depth and stencil */
	if (listType == ListType_Punch_Through || sortTriangles)
		depthFunc = 6;	/* greater or equal */
	else
		depthFunc = PPW(poly->isp, ISP_TSP_DepthMode);
	/* Sorted translucent polygons, per triangle or per strip, do not write
	 * depth: a strip drawn in sorted order would hide parts of the ones after it.
	 * Their depth prepass does. */
	if (sortTriangles)
		depthWrite = false;
	/* Z Write Disable seems to be ignored for punch-through.
	 * Fixes Worms World Party, Bust-a-Move 4 and Re-Volt */
	else if (listType == ListType_Punch_Through)
		depthWrite = true;
	else
		depthWrite = !PPW(poly->isp, ISP_TSP_ZWriteDis);
	if (shadowPass == SHADOW_PASS_OUTSIDE || shadowPass == SHADOW_PASS_INSIDE)
	{
		/* Its depth is there already, where it left one */
		if (depthWrite)
			depthFunc = 2;
		depthWrite = false;
		stencil = shadowPass == SHADOW_PASS_OUTSIDE ? MTL_STENCIL_OUTSIDE : MTL_STENCIL_INSIDE;
		reference = 0x81;
	}
	else if (again)
	{
		/* Drawn again for its shadow: where this polygon is the one showing
		 * (same depth), takes shadows (stencil bit 7) and is in a volume
		 * (bit 0). Bit 6 marks the pixels drawn this way; whether one already
		 * marked may be drawn over is what tells the two kinds apart. */
		depthWrite = false;
		depthFunc = 2;
		stencil = shadowPass == SHADOW_PASS_LATER_WINS ? MTL_STENCIL_LATER_WINS : MTL_STENCIL_EARLIER_WINS;
		reference = shadowPass == SHADOW_PASS_LATER_WINS ? 0xC1 : 0x81;
	}
	else if (mtlr.keeping)
	{
		/* Kept in the pixels' lists, in the order they are drawn. A fragment
		 * whose blend would leave the pixel as it is can be dropped at once;
		 * not where the source is the second accumulation buffer, or a second
		 * volume has a blend of its own: 8, that is no instruction. */
		const bool whole = PPW(poly->tsp, TSP_SrcSelect) || poly->tsp1 != (u32)-1 || poly->tcw1 != (u32)-1;
		constants.number = (s32)(poly - TA_LIST_HEAD(pvrrc.global_param_tr, PolyParam));
		constants.blend = whole ? 8 | (8 << 4) : (s32)(PPW(poly->tsp, TSP_SrcInstr) | (PPW(poly->tsp, TSP_DstInstr) << 4));
		mtlc_set_poly(&constants);
	}
	else if (listType == ListType_Opaque || listType == ListType_Punch_Through)
	{
		stencil = MTL_STENCIL_SHADOW;
		reference = PPW(poly->pcw, PCW_Shadow) != 0 ? 0x80 : 0;
	}
	mtlc_set_depth_stencil(depthWrite, depthFunc, stencil, reference);

	/* Apparently punch-through polys support blending, or at least some combinations
	 * An opaque polygon is blended by its instructions too when it is in a
	 * list continuation; the ones of the first render pass have had theirs
	 * set to source x 1 and destination x 0 when the list was read. */
	if (!again
			&& (listType == ListType_Translucent || listType == ListType_Punch_Through
				|| PPW(poly->tsp, TSP_SrcInstr) != 1 || PPW(poly->tsp, TSP_DstInstr) != 0))
		blend = (int)(PPW(poly->tsp, TSP_SrcInstr) * 8 + PPW(poly->tsp, TSP_DstInstr));
	rate = !mtlr.samples_now ? MTL_RATE_SINGLE : ssaa_single_rate(poly) ? MTL_RATE_ONCE : MTL_RATE_EACH;
	if (mtlr.keeping)
		mtlc_set_pipeline(mtlc.lists[mtlr.samples_now ? MTL_LISTS_KEEP_EACH : MTL_LISTS_KEEP]);
	else if (shadowPass == SHADOW_PASS_DEPTH)
		mtlc_set_pipeline(mtlc.depth_only[rate][discards]);
	else if (mtlr.samples_now)
		mtlc_set_pipeline(mtlc.polys[rate][discards][blend]);
	else if (blend != MTL_BLEND_NONE)
		mtlc_set_pipeline(mtlc.polys[MTL_RATE_SINGLE][discards][blend]);
	else
		mtlc_set_pipeline(mtlc.opaque[(texture == NULL ? 0 : palette ? 2 : 1) + (gouraud ? 3 : 0) + (discards ? 6 : 0)]);

	mtlc_set_cull((int)PPW(poly->isp, ISP_TSP_CullMode));
	if (pvrrc.gpu && !mtlr.sorted_draws)
	{
		if (listType == ListType_Translucent)
			mtl_ta_draw_translucent((u32)(poly - TA_LIST_HEAD(pvrrc.global_param_tr, PolyParam)));
		else
			mtl_ta_draw(first, again);
		return;
	}
	mtlc_draw_indexed(mtlr.keeping || !(sortTriangles && !settings.pvr.Emulation.AlphaSortMode), first, count);
}

/* The polygons of a list that take shadows, drawn again where they are in a
 * modifier volume: see rend/shadows.h. */
static void draw_shadowed(u32 listType, const PolyParam *polys, u32 first, u32 last, const ScreenBounds *area, const int *scissor)
{
	const PolyParam *pp_end = polys + last;
	const PolyParam *pp;
	for (pp = polys + first; pp != pp_end; pp++)
		if (CanDrawShadowed(listType, pp) && (pvrrc.gpu || poly_overlaps(pp, area)))	/* (or the GPU says) */
			draw_poly(listType, false, pp, pp->first, pp->count,
					shadow_later_wins(listType, pp) ? SHADOW_PASS_LATER_WINS : SHADOW_PASS_EARLIER_WINS, false, scissor);
}

/* The state the volumes, and what is drawn for its depth or stencil alone,
 * have in common */
static void set_shape(int vertices, int fixed, float shade)
{
	mtl_poly_constants constants;
	memset(&constants, 0, sizeof(constants));
	constants.clip_test[0] = shade;
	mtlc_set_poly(&constants);
	mtlc_set_pipeline(mtlc.fixed[mtlr.samples_now][fixed]);
	mtlc_set_vertices(vertices);
}

/* The indices drawn by from here on: the sorted translucent triangles', where
 * the GPU has the others apart, or those again. Where the first sorted one
 * is. */
static u32 sorted_indices(bool on)
{
	if (!pvrrc.gpu)
		return (u32)TA_LIST_USED(pvrrc.idx, u32);
	mtlr.sorted_draws = on;
	mtlc.indices = on ? mtlr.gpu_sorted : mtlr.gpu_indices;
	return 0;
}

static void draw_sorted(const SortTrigDrawParam *polys, u32 count, bool multipass)
{
	const u32 base = sorted_indices(true);
	u32 i;
	for (i = 0; i < count; i++)
		draw_poly(ListType_Translucent, true, polys[i].ppid, base + polys[i].first, polys[i].count, SHADOW_PASS_NONE, false, NULL);

	if (!multipass || !settings.rend.TranslucentPolygonDepthMask)
		return;
	/* Sorted translucent polygons are drawn without writing depth. Where
	 * a later render pass needs their depth (Cosmic Smash), it is written
	 * now, for those that do not have Z write disabled. */
	for (i = 0; i < count; i++)
	{
		const SortTrigDrawParam *param = &polys[i];
		mtl_rect clip;
		if (param->count <= 2 || PPW(param->ppid->isp, ISP_TSP_ZWriteDis))
			continue;
		if (!scissor_poly(set_tile_clip(param->ppid->tileclip, clip), clip, NULL))
			continue;
		set_shape(MTL_VERTICES_MAIN, MTL_FIXED_SHAPE, 0.f);
		mtlc_set_depth_stencil(true, 6, MTL_STENCIL_NONE, 0);
		mtlc_set_cull((int)PPW(param->ppid->isp, ISP_TSP_CullMode));
		mtlc_draw_indexed(false, base + param->first, param->count);
	}
}

/* The depth prepass of a sorted list: rend/sorter.h */
static void draw_prepass(const SortTrigDrawParam *polys, u32 count)
{
	const u32 base = sorted_indices(true);
	u32 i;
	for (i = 0; i < count; i++)
	{
		const PolyParam *poly = polys[i].ppid;
		const mtl_texture *texture = poly_texture(poly);
		const bool palette = tex_gpu_paletted(poly->tsp, poly->tcw, 0);
		const u32 pixelFmt = PPW(poly->tcw, TCW_PixelFmt);
		mtl_poly_constants constants;
		mtl_rect clip;
		int clipmode;
		clipmode = set_tile_clip(poly->tileclip, clip);
		if (!scissor_poly(clipmode, clip, NULL))
			continue;
		memset(&constants, 0, sizeof(constants));
		if (clipmode == TILECLIP_INSIDE)
		{
			constants.clip_test[0] = (float)clip[0];
			constants.clip_test[1] = (float)clip[1];
			constants.clip_test[2] = (float)clip[2];
			constants.clip_test[3] = (float)clip[3];
		}
		constants.trilinear_alpha = (float)((clipmode == TILECLIP_INSIDE ? PREPASS_CLIP_INSIDE : 0)
				| (PPW(poly->tsp, TSP_UseAlpha) ? PREPASS_USE_ALPHA : 0)
				| (palette ? PREPASS_PALETTE : 0)
				| (pixelFmt == TA_PIXEL_BUMPMAP ? PREPASS_BUMP_MAP : 0)
				| (PPW(poly->tsp, TSP_IgnoreTexA) || pixelFmt == TA_PIXEL_565 ? PREPASS_IGNORE_TEX_A : 0)
				| (PPW(poly->tsp, TSP_ShadInstr) * PREPASS_SHAD_INSTR)
				| (PPW(poly->tsp, TSP_ColorClamp) ? PREPASS_CLAMP : 0)
				| (PPW(poly->tsp, TSP_FogCtrl) == 3 ? PREPASS_FOG_ALPHA : 0)
				| (PrepassAlwaysHides(poly) ? PREPASS_ALWAYS : 0));
		if (palette)
			constants.palette_index = palette_index_of(poly);
		if (PPW(poly->pcw, PCW_Gouraud))
			constants.key = MTL_KEY_GOURAUD;
		if (texture != NULL)
			set_texture(texture, poly->tsp, &constants);
		mtlc_set_poly(&constants);
		mtlc_set_pipeline(mtlc.prepass[!mtlr.samples_now ? MTL_RATE_SINGLE : ssaa_single_rate(poly) ? MTL_RATE_ONCE
				: MTL_RATE_EACH][texture != NULL]);
		mtlc_set_vertices(MTL_VERTICES_MAIN);
		mtlc_set_depth_stencil(true, 6, MTL_STENCIL_NONE, 0);
		mtlc_set_cull((int)PPW(poly->isp, ISP_TSP_CullMode));
		mtlc_draw_indexed(false, base + polys[i].first, polys[i].count);
	}
}

static void draw_list(u32 listType, bool sortTriangles, const PolyParam *polys, u32 first, u32 last)
{
	const PolyParam *pp_end = polys + last;
	const PolyParam *pp;
	for (pp = polys + first; pp != pp_end; pp++)
	{
		if (pp->count <= 2)
			continue;
		/* Depth mode "never" with nothing to force it to another: nothing of
		 * it is drawn, and no stencil is written where its depth test fails. */
		if (PPW(pp->isp, ISP_TSP_DepthMode) == 0 && listType != ListType_Punch_Through && !sortTriangles)
			continue;
		draw_poly(listType, sortTriangles, pp, pp->first, pp->count, SHADOW_PASS_NONE, false, NULL);
	}
}

/* The volumes' marks in the stencil buffer: 0x81 where a polygon that takes
 * shadows is in one. False if there are none. */
static bool stencil_modvols(int first, int count)
{
	const ModifierVolumeParam *mvo = TA_LIST_HEAD(pvrrc.global_param_mvo, ModifierVolumeParam);
	const ModifierVolumeParam *params = &mvo[first];
	int mod_base = -1;
	int cmv;
	if (count == 0 || !mtlr.have_modvols)
		return false;

	for (cmv = 0; cmv < count; cmv++)
	{
		const ModifierVolumeParam *param = &params[cmv];
		const u32 mv_mode = PPW(param->isp, ISP_Modvol_DepthMode);
		u32 mvFirst, mvCount;
		mtl_rect clip;
		bool visible;
		mv_clip_range_get(&pvrrc, mvo, param, &mvFirst, &mvCount);
		if (mvCount == 0)
			continue;
		if (mod_base == -1)
			mod_base = (int)mvFirst;
		/* clipped like a polygon, to the rectangle it was sent under if it asked to be
		 * (and with nothing of it left, nothing of it drawn) */
		visible = scissor_poly(set_tile_clip(param->tileclip, clip), clip, NULL);
		set_shape(MTL_VERTICES_MODVOL, MTL_FIXED_VOLUME, 0.f);
		mtlc_set_cull((int)PPW(param->isp, ISP_Modvol_CullMode));
		/* OR'ing (open volume or quad), or XOR'ing (closed volume) */
		mtlc_set_depth_stencil(false, 4, !PPW(param->isp, ISP_Modvol_VolumeLast) && mv_mode > 0
				? MTL_STENCIL_OR : MTL_STENCIL_XOR, 2);
		if (visible)
			mtlc_draw(mvFirst * 3, mvCount * 3);

		if (mv_mode == 1 || mv_mode == 2)
		{
			/* Sum the area */
			mtlc_set_depth_stencil(false, MTL_DEPTH_ALWAYS, mv_mode == 1 ? MTL_STENCIL_INCLUSION : MTL_STENCIL_EXCLUSION, 1);
			if (visible)
				mtlc_draw((u32)mod_base * 3, (mvFirst + mvCount - (u32)mod_base) * 3);
			mod_base = -1;
		}
	}

	return true;
}

static void draw_modvols(int first, int count, const RenderPass *previous_pass, const RenderPass *current_pass, int pass)
{
	ScreenBounds area;
	if (!stencil_modvols(first, count))
		return;
	/* The polygons that take shadows, again, where they are in a volume */
	if (pvrrc.gpu)
	{
		const f32 *a = pvrrc.gpu_shadow_area[pass < 10 ? pass : 0];
		area.min_x = a[0];
		area.min_y = a[1];
		area.max_x = a[2];
		area.max_y = a[3];
	}
	else
		area = shadow_modvol_bounds(first, count);
	if (!screen_bounds_empty(&area))
	{
		int rect[4];
		mtl_rect scissor;
		bounds_to_scissor(&area, &mtlr.matrices.viewport, rect);
		set_rect(scissor, rect[0], rect[1], rect[0] + rect[2], rect[1] + rect[3]);
		draw_shadowed(ListType_Opaque, TA_LIST_HEAD(pvrrc.global_param_op, PolyParam),
				previous_pass->op_count, current_pass->op_count, &area, scissor);
		draw_shadowed(ListType_Punch_Through, TA_LIST_HEAD(pvrrc.global_param_pt, PolyParam),
				previous_pass->pt_count, current_pass->pt_count, &area, scissor);
	}

	/* What is left: darkened as it is. The background polygon is the
	 * rectangle drawn: the first four vertices' positions. */
	if (!mtlc_set_scissor(mtlr.base_scissor))
		return;
	set_shape(MTL_VERTICES_MAIN, MTL_FIXED_SHADE, 1.f - FPU_SHAD_SCALE.scale_factor / 256.f);
	mtlc_set_depth_stencil(false, MTL_DEPTH_ALWAYS, MTL_STENCIL_FINAL, 0x81);
	mtlc_set_cull(0);
	mtlc_draw_indexed(true, 0, 4);
}

/* ---- Per-pixel sorting ---- */

/* A list of opaque or punch-through polygons whose depth and the volumes'
 * marks are there: a polygon that takes shadows in two parts, where it can be
 * in a volume. One of two volumes has other colours, another texture and
 * other instructions in there; of any other what it is shaded with is
 * darkened, and it may be blended, which no second drawing could put right. */
static void draw_split(u32 listType, const PolyParam *polys, u32 first, u32 last, const ScreenBounds *area)
{
	const PolyParam *pp_end = polys + last;
	const PolyParam *pp;
	for (pp = polys + first; pp != pp_end; pp++)
	{
		PolyParam inside;
		bool second;
		if (pp->count <= 2 || (PPW(pp->isp, ISP_TSP_DepthMode) == 0 && listType != ListType_Punch_Through))
			continue;
		draw_poly(listType, false, pp, pp->first, pp->count, SHADOW_PASS_OUTSIDE, false, NULL);
		if (!PPW(pp->pcw, PCW_Shadow) || !poly_overlaps(pp, area))
			continue;
		inside = *pp;
		second = pp->tsp1 != (u32)-1 || pp->tcw1 != (u32)-1;
		if (second)
		{
			inside.tsp = pp->tsp1;
			inside.tcw = pp->tcw1;
			inside.texid = pp->texid1;
		}
		draw_poly(listType, false, &inside, pp->first, pp->count, SHADOW_PASS_INSIDE, second, NULL);
	}
}

/* A pass's opaque and punch-through polygons with their shadows. With
 * volumes their depth comes first: it says which of them each is around. */
static void draw_solid(const RenderPass *previous, const RenderPass *current)
{
	static const u32 types[2] = { ListType_Opaque, ListType_Punch_Through };
	const PolyParam *lists[2];
	u32 first[2], last[2];
	const int volumes = (int)(current->mvo_count - previous->mvo_count);
	ScreenBounds area;
	int i;
	lists[0] = TA_LIST_HEAD(pvrrc.global_param_op, PolyParam);
	lists[1] = TA_LIST_HEAD(pvrrc.global_param_pt, PolyParam);
	first[0] = previous->op_count;
	first[1] = previous->pt_count;
	last[0] = current->op_count;
	last[1] = current->pt_count;
	for (i = 0; i < 2; i++)
	{
		const PolyParam *pp;
		if (volumes == 0 || !mtlr.have_modvols)
		{
			draw_list(types[i], false, lists[i], first[i], last[i]);
			continue;
		}
		for (pp = lists[i] + first[i]; pp != lists[i] + last[i]; pp++)
			if (pp->count > 2 && (PPW(pp->isp, ISP_TSP_DepthMode) != 0 || i == 1))
				draw_poly(types[i], false, pp, pp->first, pp->count, SHADOW_PASS_DEPTH, false, NULL);
	}
	if (!stencil_modvols((int)previous->mvo_count, volumes))
		return;
	area = shadow_modvol_bounds((int)previous->mvo_count, volumes);
	for (i = 0; i < 2; i++)
		draw_split(types[i], lists[i], first[i], last[i], &area);
}

/* Pass @i of the render has polygons to be sorted */
static bool pass_sorts(int i)
{
	const RenderPass *passes = TA_LIST_HEAD(pvrrc.render_passes, RenderPass);
	return passes[i].autosort && passes[i].tr_count > (i > 0 ? passes[i - 1].tr_count : 0);
}

/* The passes of the render that are drawn with lists; none where it is
 * sorted per triangle after all */
static u32 passes_with_lists(u32 width, u32 height)
{
	const int count = TA_LIST_USED(pvrrc.render_passes, RenderPass);
	u32 lists = 0;
	int i;
	if (!mtlr.per_pixel || !mtl_oit_has_room(width, height))
		return 0;
	for (i = 0; i < count; i++)
		lists += pass_sorts(i);
	return lists;
}

/* What the passes of the render have in common, set again */
static void pass_bind(void)
{
	mtlc_set_view(mtlr.view_width, mtlr.view_height);
	setup_frame();
}

/* A pass of polygons, into what is to be put together by the next with
 * lists, or into the picture itself after the last of them - with SSAA,
 * into the samples it is brought together from, in the @last band */
static bool pass_polygons(int load, bool depth_kept, bool depth_leave, bool last)
{
	mtl_target t = mtlr.pass;
	if (mtlr.turns_left != 0)
		mtl_oit_reset();
	if (!mtlr.samples_now)
		t.color = mtlr.turns[mtlr.turns_left % 2];
	else
	{
		t.color = mtlr.turns_left % 2 ? mtlr.sample_beside : mtlr.sample_color;
		t.samples_leave = mtlr.turns_left != 0 || !last;
		t.resolve = t.samples_leave ? NULL : mtlr.turns[0];
		mtlr.on_picture = false;
	}
	t.load = load;
	t.depth_kept = depth_kept;
	t.depth_leave = depth_leave;
	if (!mtlc_pass_begin(&t))
		return false;
	pass_bind();
	return true;
}

/* A pass whose functions read what is kept: the @volumes', or the one that
 * puts the pixels together into where they go, which with SSAA is the
 * picture only after the @last pass of the render */
static bool pass_lists(int load, bool volumes, bool last)
{
	const bool samples = mtlr.samples_now && !volumes && !last;
	mtl_target t = mtlr.pass;
	t.depth = NULL;
	t.color = samples ? (mtlr.turns_left % 2 ? mtlr.sample_color : mtlr.sample_beside)
			: mtlr.turns[mtlr.samples_now ? 0 : (mtlr.turns_left - 1) % 2];
	t.samples_leave = samples;
	t.load = load;
	if (volumes && mtlr.sink != NULL && !pvrrc.isRTT)
	{
		/* (nothing is drawn: tile memory alone, neither read nor written) */
		t.color = mtlr.sink;
		t.load = MTLC_LOAD_NOTHING;
	}
	if (!mtlc_pass_begin(&t))
		return false;
	mtlr.on_picture = !samples;
	pass_bind();
	mtl_oit_bind();
	return true;
}

/* The translucent modifier volumes: what they toggle and sum is a bit of
 * the fragments behind them. Draws of one pass run at once, and a sum goes by
 * all that came before it, so each has a pass of its own. False if one could
 * not be begun. */
static bool draw_list_volumes(const RenderPass *previous, const RenderPass *current, int load)
{
	const bool shared = current->mv_op_tr_shared;
	const ModifierVolumeParam *mvo = shared ? TA_LIST_HEAD(pvrrc.global_param_mvo, ModifierVolumeParam)
			: TA_LIST_HEAD(pvrrc.global_param_mvo_tr, ModifierVolumeParam);
	const int first = (int)(shared ? previous->mvo_count : previous->mvo_tr_count);
	const int end = (int)(shared ? current->mvo_count : current->mvo_tr_count);
	int cmv, mod_base = -1;
	bool open = false;
	if (first >= end || !mtlr.have_modvols)
		return true;
	for (cmv = first; cmv < end; cmv++)
	{
		const ModifierVolumeParam *param = &mvo[cmv];
		const u32 mv_mode = PPW(param->isp, ISP_Modvol_DepthMode);
		const bool sum = mv_mode == 1 || mv_mode == 2;
		u32 at, count;
		mtl_rect clip;
		int k;
		mv_clip_range_get(&pvrrc, mvo, param, &at, &count);
		if (count == 0)
			continue;
		if (mod_base == -1)
			mod_base = (int)at;
		for (k = 0; k < (sum ? 2 : 1); k++)
		{
			if (!open || k == 1)
			{
				if (!pass_lists(load, true, false))
					return false;
				load = MTLC_LOAD_KEEP;
				open = true;
			}
			if (scissor_poly(set_tile_clip(param->tileclip, clip), clip, NULL))
			{
				mtlc_set_vertices(MTL_VERTICES_MODVOL);
				mtlc_set_cull((int)PPW(param->isp, ISP_Modvol_CullMode));
				mtlc_set_pipeline(mtlc.lists[k == 1 ? (mv_mode == 1 ? MTL_LISTS_INCLUSION : MTL_LISTS_EXCLUSION)
						: !PPW(param->isp, ISP_Modvol_VolumeLast) && mv_mode > 0 ? MTL_LISTS_OR : MTL_LISTS_XOR]);
				if (k == 1)
					mtlc_draw((u32)mod_base * 3, (at + count - (u32)mod_base) * 3);
				else
					mtlc_draw(at * 3, count * 3);
			}
			if (k == 1)
			{
				mod_base = -1;
				open = false;
			}
		}
	}
	return true;
}

/* The pixels put together, every one of @rows: what is outside of the part
 * the game draws in is to be there too. The pass stays open: it is where
 * what comes next goes. */
static bool put_together(const int *rows, int load, bool last)
{
	void *const from = !mtlr.samples_now ? mtlr.turns[mtlr.turns_left % 2]
			: mtlr.turns_left % 2 ? mtlr.sample_beside : mtlr.sample_color;
	if (!pass_lists(load, false, last))
		return false;
	mtlc_set_view(mtlr.pass.width, mtlr.pass.height);
	mtlc_set_scissor(rows);
	mtlc_set_texture_at(0, from, MTLC_SAMPLER_POINT);
	if (mtlr.samples_now)
	{
		u32 samples[4] = { 0, 0, 0, 0 };	/* (their number, and its log2: kernels_air.sh) */
		samples[0] = mtlr.samples;
		while ((1u << samples[1]) < mtlr.samples)
			samples[1]++;
		mtlc_set_push(samples, sizeof(samples));
	}
	mtlc_draw_screen(mtlc.lists[!mtlr.samples_now ? MTL_LISTS_BLEND : last ? MTL_LISTS_BLEND_SAMPLES : MTL_LISTS_BLEND_EACH]);
	if (mtlr.samples_now && !last)
		mtl_oit_empty();
	mtlr.turns_left--;
	return true;
}

/* A render with lists. The first pass of its first band is open, with what
 * the render starts from in it. */
static void draw_frame_lists(u32 lists, u32 bands)
{
	const RenderPass *passes = TA_LIST_HEAD(pvrrc.render_passes, RenderPass);
	const int npasses = TA_LIST_USED(pvrrc.render_passes, RenderPass);
	const PolyParam *tr = TA_LIST_HEAD(pvrrc.global_param_tr, PolyParam);
	mtl_rect base;
	u32 band;
	memcpy(base, mtlr.base_scissor, sizeof(base));
	for (band = 0; band < bands; band++)
	{
		RenderPass previous;
		mtl_rect rows;
		int i, first_load = band == 0 ? MTLC_LOAD_NOTHING : MTLC_LOAD_KEEP;
		set_rect(rows, 0, (int)mtl_oit_band_top(band), (int)mtlr.pass.width, (int)mtl_oit_band_top(band + 1));
		if (bands == 1)
			rows[3] = (int)mtlr.pass.height;
		/* (what is drawn of the band, which can be nothing) */
		set_rect(mtlr.base_scissor, base[0], base[1] > rows[1] ? base[1] : rows[1], base[2], base[3] < rows[3] ? base[3] : rows[3]);
		if (band != 0)
		{
			mtlr.turns_left = lists;
			if (!pass_polygons(MTLC_LOAD_KEEP, false, npasses > 1, band == bands - 1))
				break;
		}
		memset(&previous, 0, sizeof(previous));
		for (i = 0; i < npasses; i++)
		{
			const RenderPass *current = &passes[i];
			const bool last = i == npasses - 1;
			draw_solid(&previous, current);
			if (!pass_sorts(i))
				draw_list(ListType_Translucent, false, tr, previous.tr_count, current->tr_count);
			else
			{
				u32 n;
				mtl_oit_bind();
				mtlr.keeping = true;
				draw_list(ListType_Translucent, true, tr, previous.tr_count, current->tr_count);
				mtlr.keeping = false;
				mtlc_pass_end();
				mtl_oit_count();
				if (!draw_list_volumes(&previous, current, first_load) || !put_together(rows, first_load, last))
					return;
				/* (with SSAA the picture is drawn into for the first time after the last) */
				if (!mtlr.samples_now)
					first_load = MTLC_LOAD_KEEP;
				if (!last)
				{
					/* The passes after go on, over what was put together, and
					 * with the depth there is and these polygons' */
					if (!pass_polygons(MTLC_LOAD_KEEP, true, true, band == bands - 1))
						return;
					for (n = previous.tr_count; n < current->tr_count; n++)
					{
						mtl_rect clip;
						if (tr[n].count <= 2 || PPW(tr[n].isp, ISP_TSP_ZWriteDis)
								|| !scissor_poly(set_tile_clip(tr[n].tileclip, clip), clip, NULL))
							continue;
						set_shape(MTL_VERTICES_MAIN, MTL_FIXED_SHAPE, 0.f);
						mtlc_set_depth_stencil(true, 6, MTL_STENCIL_NONE, 0);
						mtlc_set_cull((int)PPW(tr[n].isp, ISP_TSP_CullMode));
						mtlc_draw_indexed(true, tr[n].first, tr[n].count);
					}
				}
			}
			previous = *current;
		}
	}
	memcpy(mtlr.base_scissor, base, sizeof(base));
}

static void draw_frame(void)
{
	const RenderPass *passes = TA_LIST_HEAD(pvrrc.render_passes, RenderPass);
	const int npasses = TA_LIST_USED(pvrrc.render_passes, RenderPass);
	RenderPass previous;
	int pass;
	memset(&previous, 0, sizeof(previous));
	for (pass = 0; pass < npasses; pass++)
	{
		const RenderPass *current = &passes[pass];
		if (mtlr.per_pixel)
			draw_solid(&previous, current);
		else
		{
			draw_list(ListType_Opaque, false, TA_LIST_HEAD(pvrrc.global_param_op, PolyParam), previous.op_count, current->op_count);
			draw_list(ListType_Punch_Through, false, TA_LIST_HEAD(pvrrc.global_param_pt, PolyParam), previous.pt_count, current->pt_count);
			draw_modvols(previous.mvo_count, current->mvo_count - previous.mvo_count, &previous, current, pass);
		}
		if (current->autosort)
		{
			u32 n;
			const SortTrigDrawParam *draws = pvrrc.gpu ? ta_gpu_prepass((u32)pass, &n) : SortPassDraws(&mtlr.prepass_passes, (u32)pass, &n);
			draw_prepass(draws, n);
			draws = pvrrc.gpu ? ta_gpu_sorted((u32)pass, &n) : SortPassDraws(&mtlr.sorted_passes, (u32)pass, &n);
			sorted_indices(false);
			if (pvrrc.gpu || !settings.pvr.Emulation.AlphaSortMode)
			{
				draw_sorted(draws, n, pass < npasses - 1);
				sorted_indices(false);
			}
			else
			{
				SortPParams(previous.tr_count, current->tr_count - previous.tr_count);
				draw_list(ListType_Translucent, true, TA_LIST_HEAD(pvrrc.global_param_tr, PolyParam),
						previous.tr_count, current->tr_count);
			}
		}
		else
			draw_list(ListType_Translucent, false, TA_LIST_HEAD(pvrrc.global_param_tr, PolyParam),
					previous.tr_count, current->tr_count);
		previous = *current;
	}
}

/* What there is for the lists of the render about to begin: the passes that
 * have them, or 0 */
static u32 begin_lists(u32 width, u32 height, u32 rows)
{
	const u32 lists = passes_with_lists(width, height);
	mtlr.lists_bands = lists != 0 ? mtl_oit_begin(pvrrc.isRTT != 0, width, rows, lists) : 0;
	mtlr.lists_now = mtlr.lists_bands != 0;
	mtlr.turns_left = mtlr.lists_now ? lists : 0;
	return mtlr.turns_left;
}

/* ---- The screen ---- */

static bool begin_screen(void)
{
	mtl_target target;
	const u32 width = (u32)screen_width, height = (u32)screen_height;
	bool keep;
	u32 lists;
	if (!make_depth(width, height))
		return false;
	transform_matrix_calc(&mtlr.matrices, &pvrrc);
	/* The render starts from the last picture: it covers only part of the
	 * screen, and the game has drawn to this framebuffer lately. (Only for
	 * such a render: one that covers the screen pays nothing.) */
	keep = !pvrrc.clearFramebuffer && transform_matrix_clipped(&mtlr.matrices)
			&& (mtlr.last_picture != NULL || mtlr.kept_picture != NULL);
	mtlr.target = mtlc_next_picture(width, height, keep ? mtlr.last_picture : NULL);
	if (mtlr.target == NULL)
		return false;
	mtlr.write_out = mtlr.scene != NULL ? compute_frame_write_out(height) : 0;
	mtlr.samples_now = mtlr.samples > 1;
	lists = begin_lists(width, height, height);
	memset(&target, 0, sizeof(target));
	target.color = mtlr.write_out != 0 ? mtlr.scene->texture : mtlr.target->texture;
	target.depth = mtlr.depth;
	if (mtlr.samples_now)
	{
		target.resolve = target.color;
		target.color = mtlr.sample_color;
		target.depth = mtlr.sample_depth;
	}
	target.width = width;
	target.height = height;
	if (lists != 0)
	{
		/* Into the one beside it, or into it, as many turns as there are to
		 * come after; with SSAA into the samples, which stay */
		mtlr.turns[0] = mtlr.samples_now ? target.resolve : target.color;
		mtlr.turns[1] = mtlr.beside->texture;
		if (mtlr.samples_now)
		{
			target.color = lists % 2 ? mtlr.sample_beside : mtlr.sample_color;
			target.resolve = NULL;
			target.samples_leave = true;
		}
		else
			target.color = mtlr.turns[lists % 2];
		target.depth_leave = TA_LIST_USED(pvrrc.render_passes, RenderPass) > 1;
		mtlr.pass = target;
		mtlr.pass.depth_leave = false;
		mtlr.view_width = width;
		mtlr.view_height = height;
		mtl_oit_reset();
	}
	/* A framebuffer the game has not drawn to lately starts as the border
	 * colour; any other starts black */
	target.load = MTLC_LOAD_CLEAR;
	target.clear[3] = 1.f;
	if (pvrrc.clearFramebuffer)
	{
		target.clear[0] = VO_BORDER_COL.Red / 255.f;
		target.clear[1] = VO_BORDER_COL.Green / 255.f;
		target.clear[2] = VO_BORDER_COL.Blue / 255.f;
	}
	/* (it may be there already, where every other one is the frontend's: a
	 * frame drawn again before it was shown) */
	if (keep && mtlr.target == mtlr.last_picture)
	{
		if (target.color == mtlr.target->texture)
			target.load = MTLC_LOAD_KEEP;
		keep = false;
	}
	if (!mtlc_pass_begin(&target))
		return false;
	if (keep)
	{
		/* (the picture kept from another context can be of another size) */
		const mtl_picture *last = mtlr.last_picture;
		mtlc_draw_quad(last != NULL ? last->texture : mtlr.kept_picture->texture,
				last != NULL && last->width == width && last->height == height ? MTLC_SAMPLER_POINT : MTLC_SAMPLER_LINEAR,
				MTL_QUAD_COPY, 1.f, 0.f, 0.f, (float)width, (float)height, 0.f, 0.f, 1.f, 1.f);
	}
	set_base_scissor();
	return true;
}

/* The picture done with but for what goes over it: a pass over it, of its
 * own where the samples were brought together, or the write-out made it,
 * after the scene */
static void end_screen(void)
{
	const bool over = mtl_overlay_shown();
	/* (with lists the last pass is into the picture as it is) */
	const bool apart = mtlr.write_out != 0 || (mtlr.samples_now && !(mtlr.lists_now && mtlr.on_picture));
	if (apart && (over || mtlr.write_out != 0))
	{
		mtl_target target;
		memset(&target, 0, sizeof(target));
		target.color = mtlr.target->texture;
		target.width = (u32)screen_width;
		target.height = (u32)screen_height;
		target.load = mtlr.write_out != 0 ? MTLC_LOAD_NOTHING : MTLC_LOAD_KEEP;
		if (mtlc_pass_begin(&target) && mtlr.write_out != 0)
			mtlc_draw_writeout(mtlr.scene->texture, mtlr.write_out);
	}
	/* what goes over the picture, onto it */
	if (over)
		mtl_overlay_draw();
	mtlr.samples_now = false;
	mtlr.last_picture = mtlr.target;
	if (mtlr.kept_picture != NULL)
	{
		mtl_image_give(mtlr.kept_picture);
		mtlr.kept_picture = NULL;
	}
	mtl_hdr_encode(mtlr.target);
	mtlc_submit(true);
	mtlc_set_drawn(mtlr.target);
}

static void mtl_keep_picture(void)
{
	const u8 *pixels;
	u8 *to;
	if (!mtlr.ready || mtlr.last_picture == NULL)
		return;
	mtlc_pool_begin();
	pixels = mtl_read_image(mtlr.last_picture->texture, 0, 0, mtlr.last_picture->width, mtlr.last_picture->height);
	mtlc_pool_end();
	if (pixels == NULL)
		return;
	to = last_picture_keep((int)mtlr.last_picture->width, (int)mtlr.last_picture->height);
	if (to != NULL)
		memcpy(to, pixels, (size_t)mtlr.last_picture->width * mtlr.last_picture->height * 4);
}

/* Into the screen's picture, where the game's 640x480 is, as the other
 * renderers draw it */
static bool draw_framebuffer(void)
{
	const xform *viewport = &mtlr.matrices.viewport;
	mtl_target target;
	float x, y;
	mtlr.target = mtlc_next_picture((u32)screen_width, (u32)screen_height, NULL);
	if (mtlr.target == NULL)
		return false;
	mtlr.lists_now = false;
	mtlr.write_out = 0;
	mtlr.samples_now = false;
	memset(&target, 0, sizeof(target));
	target.color = mtlr.target->texture;
	target.width = (u32)screen_width;
	target.height = (u32)screen_height;
	target.load = MTLC_LOAD_CLEAR;
	target.clear[3] = 1.f;
	if (!mtlc_pass_begin(&target))
		return false;
	transform_matrix_calc(&mtlr.matrices, &pvrrc);
	x = xform_x(viewport, 0.f);
	y = xform_y(viewport, 0.f);
	mtlc_draw_quad(mtlr.fb_image->texture, MTLC_SAMPLER_LINEAR, MTL_QUAD_COPY, 1.f,
			x, y, xform_x(viewport, 640.f) - x, xform_y(viewport, 480.f) - y, 0.f, 0.f, 1.f, 1.f);
	end_screen();
	return true;
}

/* ---- Renders to textures ---- */

static bool begin_rtt(void)
{
	/* the frame from its first pixel, as far as the pixel clip goes (see transform_matrix.h) */
	const u32 origWidth = pvrrc.fb_X_CLIP.max + 1;
	const u32 origHeight = pvrrc.fb_Y_CLIP.max + 1;
	const u32 clipX = pvrrc.fb_X_CLIP.min, clipY = pvrrc.fb_Y_CLIP.min;
	const u32 clipWidth = origWidth - clipX, clipHeight = origHeight - clipY;
	const u32 scale = settings.rend.RenderToTextureUpscale > 1 ? (u32)settings.rend.RenderToTextureUpscale : 1;
	static const u8 formats[4] = { TA_PIXEL_1555, TA_PIXEL_565, TA_PIXEL_4444, TA_PIXEL_1555 };
	u32 widthPow2 = 8, heightPow2 = 8, lw = 0, lh = 0;
	void *depth;
	u32 tcw, tsp = 0, u, v;
	mtl_texture *rtt;
	mtl_image *beside;
	mtl_target target;
	u32 lists;

	transform_matrix_calc(&mtlr.matrices, &pvrrc);
	mtlr.rtt_addr = FB_W_SOF1 & VRAM_MASK;
	for (; heightPow2 < origHeight; heightPow2 *= 2)
		lh++;
	for (; widthPow2 < origWidth; widthPow2 *= 2)
		lw++;
	make_rtt_depths();	/* (they are: options_changed()) */
	depth = lw < RTT_SIZES && lh < RTT_SIZES ? rtt_depth(lw, lh) : NULL;
	if (depth == NULL)
		return false;

	/* what an earlier render left waiting in this memory, while its picture is still what it was: see rtt_watch.h */
	mtl_rtt_supersede(mtlr.rtt_addr, clipX, clipY, clipWidth, clipHeight);
	/* (modes past these pack no 16-bit texture: as the other renderers, 0's) */
	tcw = TAW_SET(TAW_SET(0, TCW_TexAddr, mtlr.rtt_addr >> 3), TCW_ScanOrder, 1);
	if (FB_W_CTRL.fb_packmode < 4)
		tcw = TAW_SET(tcw, TCW_PixelFmt, formats[FB_W_CTRL.fb_packmode]);
	for (u = 0; u <= 7 && (8u << u) < origWidth; u++)
		;
	for (v = 0; v <= 7 && (8u << v) < origHeight; v++)
		;
	tsp = TAW_SET(TAW_SET(tsp, TSP_TexU, u), TSP_TexV, v);

	rtt = mtlr.rtt_texture = mtl_texcache_get(tsp, tcw, 0);
	if (rtt->image == NULL)
		texcache_create(&rtt->base);
	rtt->spare = mtl_image_take(MTL_POOL_TARGET, widthPow2 * scale, heightPow2 * scale, 1);
	if (rtt->spare == NULL)
		return false;
	mtlr.samples_now = false;
	lists = begin_lists(widthPow2 * scale, heightPow2 * scale, heightPow2 * scale);
	beside = lists != 0 ? mtl_image_take(MTL_POOL_TARGET, widthPow2 * scale, heightPow2 * scale, 1) : NULL;
	if (lists != 0 && beside == NULL)
	{
		lists = mtlr.turns_left = 0;
		mtlr.lists_now = false;
	}
	memset(&target, 0, sizeof(target));
	target.color = rtt->spare->texture;
	target.depth = depth;
	target.width = widthPow2 * scale;
	target.height = heightPow2 * scale;
	target.load = MTLC_LOAD_CLEAR;
	target.clear[3] = 1.f;
	if (lists != 0)
	{
		mtlr.turns[0] = target.color;
		mtlr.turns[1] = beside->texture;
		target.color = mtlr.turns[lists % 2];
		/* (what draws from it comes after these commands: it can go now) */
		mtl_image_give(beside);
		target.depth_leave = TA_LIST_USED(pvrrc.render_passes, RenderPass) > 1;
		mtlr.pass = target;
		mtlr.pass.depth_leave = false;
		mtlr.view_width = origWidth * scale;
		mtlr.view_height = origHeight * scale;
		mtl_oit_reset();
	}
	if (!mtlc_pass_begin(&target))
		return false;
	mtlc_set_view(origWidth * scale, origHeight * scale);
	/* only the pixel clip is written */
	set_rect(mtlr.base_scissor, (int)(clipX * scale), (int)(clipY * scale),
			(int)((clipX + clipWidth) * scale), (int)((clipY + clipHeight) * scale));
	return true;
}

static void end_rtt(void)
{
	mtl_texture *rtt = mtlr.rtt_texture;
	mtlc_pass_end();
	mtl_texture_swap_with_spare(rtt);
	rtt->base.dirty = 0;
	rtt->base.stride_read = 0;	/* (rendered, not read) */
	rtt->base.made_type = 0;
	libCore_vramlock_Lock(rtt->base.sa_tex, rtt->base.sa + rtt->base.size - 1, &rtt->base);
	/* video memory gets it when something first touches it there */
	mtl_rtt_watch(rtt, mtlr.rtt_addr, pvrrc.fb_X_CLIP.min, pvrrc.fb_Y_CLIP.min,
			pvrrc.fb_X_CLIP.max - pvrrc.fb_X_CLIP.min + 1, pvrrc.fb_Y_CLIP.max - pvrrc.fb_Y_CLIP.min + 1);
	mtlr.rtt_texture = NULL;
	/* the GPU begins it now, and not with the frame's end */
	mtlc_submit(false);
}

/* ---- The frame ---- */

static bool render(void)
{
	if (!mtlr.ready || !mtlc_begin())
		return false;
	if (pvrrc.isRenderFramebuffer)
		return draw_framebuffer();
	if (pvrrc.isRTT && (pvrrc.fb_X_CLIP.max < pvrrc.fb_X_CLIP.min || pvrrc.fb_Y_CLIP.max < pvrrc.fb_Y_CLIP.min))
	{
		/* A pixel clip that ends before it starts holds no pixel: the
		 * chip writes nothing. (Its size would be negative here.) */
		WARN_LOG(RENDERER, "Render to texture with an empty pixel clip: %d-%d, %d-%d\n",
				pvrrc.fb_X_CLIP.min, pvrrc.fb_X_CLIP.max, pvrrc.fb_Y_CLIP.min, pvrrc.fb_Y_CLIP.max);
		return false;
	}
	if (pvrrc.gpu)
		mtl_ta_begin_render(&mtlr.constants);
	if (!(pvrrc.isRTT ? begin_rtt() : begin_screen()))
	{
		mtlr.rtt_texture = NULL;
		return false;
	}
	/* (after what may read textures back) */
	if (upload_geometry())
	{
		setup_frame();
		if (mtlr.lists_now)
			draw_frame_lists(mtlr.turns_left, mtlr.lists_bands);
		else
			draw_frame();
	}
	if (pvrrc.isRTT)
		end_rtt();
	else
		end_screen();
	return !pvrrc.isRTT;
}

static bool mtl_render(void)
{
	bool drawn;
	mtlc_pool_begin();
	drawn = render();
	detach_parse();
	mtlc_pool_end();
	return drawn;
}

/* Between frames: what an option asks for that does not have the renderer
 * made again */
static void mtl_options_changed(void)
{
	if (!mtlr.ready)
		return;
	mtlc_pool_begin();
	make_rtt_depths();
	mtl_ta_setup(ta_gpu_wanted() && !mtlr.per_pixel);
	mtl_hdr_prepare((u32)screen_width, (u32)screen_height);
	mtlc_pool_end();
}

static const renderer_ops mtl_renderer_ops =
{
	mtl_init,
	mtl_resize,
	mtl_term,
	mtl_process,
	mtl_render,
	mtl_keep_picture,
	mtl_get_texture,
	mtl_options_changed,
	NULL,
	NULL,
	NULL,
	NULL,
	NULL
};

const renderer_ops *rend_Metal(void)
{
	return &mtl_renderer_ops;
}
