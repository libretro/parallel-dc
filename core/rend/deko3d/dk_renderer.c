#define PVR_REGS_FOR_RENDERER	/* see hw/pvr/pvr_regs.h */
/* The deko3d renderer (Nintendo Switch): translucent polygons sorted by
 * triangle or by strip. docs/deko3d.md.
 *
 * It draws what the Vulkan per-triangle renderer draws, with its shaders
 * (dk_dksh.inc): the TA context and its render passes, the shadows of
 * rend/shadows.h, the depth prepass of rend/sorter.h, renders to textures
 * that stay on the GPU until the game touches them in video memory
 * (rend/rtt_watch.h), the picture kept across a new context or a new size
 * (rend/last_picture.h).
 *
 * deko3d has no pipelines: what a polygon wants is set, where it is not
 * what the one before it had, and nothing is compiled or made ahead but
 * the shaders, which are the GPU's own code already. */
#include <math.h>
#include <string.h>
#include "dk_context.h"
#include "dk_texture.h"
#include "dk_overlay.h"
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
#include "rend/texconv.h"
#include "rend/tile/compute_frame.h"
#include "rend/vulkan/pso_key.h"

#define PPW(w, f) TAW_GET(w, f)

enum { SHADOW_PASS_NONE, SHADOW_PASS_LATER_WINS, SHADOW_PASS_EARLIER_WINS };

/* A rectangle: left, top, right, bottom */
typedef int dk_rect[4];

static struct
{
	bool ready;
	transform_matrix_t matrices;

	/* The depth and stencil, for the screen and renders to textures: as
	 * large as the largest of them so far */
	DkImage depth_image;
	dk_memory depth_memory;
	u32 depth_width, depth_height;

	/* The fog table, two rows of 128, and the palette, a row of 1024 */
	dk_memory table_memory;
	DkImage fog_image, palette_image;
	u32 fog_descriptor, palette_descriptor;
	u8 fog_uploaded[256];
	bool fog_uploaded_valid;
	bool palette_uploaded;

	/* The last picture drawn to the screen, or the one kept from the
	 * context before (rend/last_picture.h) */
	dk_picture *last_picture;
	dk_image *kept_picture;
	dk_picture *target;				/* the screen's, being drawn */
	/* With the chip's write-out (reicast_pvr2_scaler), what the scene is
	 * drawn into: the screen's picture is made from it */
	dk_image *scene;
	u32 write_out;					/* this frame's words for it, 0: none */

	dk_texture *rtt_texture;
	u32 rtt_addr;

	dk_rect base_scissor;

	/* Per-triangle sort results, and their depth prepasses */
	grow_buf_t sorted_passes;
	grow_buf_t prepass_passes;

	/* The framebuffer the game wrote itself, for a frame that is that */
	dk_image *fb_image;
	bool have_modvols;
} dkr;

static bool make_depth(u32 width, u32 height)
{
	DkImageLayout layout;
	u32 size, align;
	if (dkr.depth_width >= width && dkr.depth_height >= height)
		return true;
	if (width < dkr.depth_width)
		width = dkr.depth_width;
	if (height < dkr.depth_height)
		height = dkr.depth_height;
	dkc_memory_retire(&dkr.depth_memory);
	dkr.depth_width = dkr.depth_height = 0;
	dkc_image_layout(&layout, DkImageFormat_ZF32_X24S8, width, height, 1, DkImageFlags_UsageRender | DkImageFlags_HwCompression,
			&size, &align);
	if (!dkc_memory_make(&dkr.depth_memory, size, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image))
	{
		WARN_LOG(RENDERER, "deko3d: no memory for a depth buffer of %u x %u\n", width, height);
		return false;
	}
	dkImageInitialize(&dkr.depth_image, &layout, dkr.depth_memory.block, 0);
	dkr.depth_width = width;
	dkr.depth_height = height;
	return true;
}

static bool make_tables(void)
{
	DkImageLayout fog, palette;
	u32 fog_size, palette_size, fog_align, palette_align, at;
	dkc_image_layout(&fog, DkImageFormat_R8_Unorm, 128, 2, 1, 0, &fog_size, &fog_align);
	dkc_image_layout(&palette, DkImageFormat_RGBA8_Unorm, 1024, 1, 1, 0, &palette_size, &palette_align);
	at = (fog_size + palette_align - 1) & ~(palette_align - 1);
	if (!dkc_memory_make(&dkr.table_memory, at + palette_size, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image))
		return false;
	dkImageInitialize(&dkr.fog_image, &fog, dkr.table_memory.block, 0);
	dkImageInitialize(&dkr.palette_image, &palette, dkr.table_memory.block, at);
	dkr.fog_descriptor = dkc_descriptors_take(1);
	dkr.palette_descriptor = dkc_descriptors_take(1);
	dkc_descriptor_write(dkr.fog_descriptor, &dkr.fog_image, DkImageFormat_None, NULL);
	dkc_descriptor_write(dkr.palette_descriptor, &dkr.palette_image, DkImageFormat_None, NULL);
	dkr.fog_uploaded_valid = dkr.palette_uploaded = false;
	return true;
}

/* What the write-out wants, while the option has it on: made with the
 * renderer, and again with the size (a change of the option is one) */
static bool make_scene(u32 width, u32 height)
{
	if (dkr.scene != NULL && !compute_frame_scalers_off && dkr.scene->width == width && dkr.scene->height == height)
		return true;
	dk_image_give(dkr.scene);
	dkr.scene = compute_frame_scalers_off ? NULL : dk_image_take(DK_POOL_TARGET, width, height, 1);
	return dkr.scene != NULL || compute_frame_scalers_off;
}

static void dk_term(void);

/* Everything a frame needs is made here: the images, the depth buffer and
 * the screen's pictures at the size it is, and room for the sorter */
static bool dk_init(void)
{
	if (dkc.device == NULL)
	{
		WARN_LOG(RENDERER, "deko3d: no device\n");
		return false;
	}
	memset(&dkr, 0, sizeof(dkr));
	dkr.ready = true;
	dkr.fog_descriptor = dkr.palette_descriptor = DKC_NO_TEXTURE;
	SortPassesReserve(&dkr.sorted_passes);
	SortPassesReserve(&dkr.prepass_passes);
	transform_matrix_init(&dkr.matrices, false);
	palette_updated = true;
	if (!make_tables() || !dk_textures_init() || !dk_overlay_init()
			|| (screen_width > 0 && screen_height > 0
				&& (!make_depth(screen_width, screen_height) || !make_scene(screen_width, screen_height)
					|| !dkc_pictures_make(screen_width, screen_height))))
	{
		WARN_LOG(RENDERER, "deko3d: the renderer could not be set up\n");
		dk_term();
		return false;
	}
	return true;
}

static void dk_term(void)
{
	if (!dkr.ready)
		return;
	/* (every command that reads what goes is done) */
	dkc_finish();
	ta_set_modvol_clip(false);
	dk_overlay_term();
	dk_textures_term();
	SortPassesFree(&dkr.sorted_passes);
	SortPassesFree(&dkr.prepass_passes);
	dkc_memory_free(&dkr.depth_memory);
	dkc_memory_free(&dkr.table_memory);
	dkc_descriptors_give(dkr.fog_descriptor, 1);
	dkc_descriptors_give(dkr.palette_descriptor, 1);
	memset(&dkr, 0, sizeof(dkr));
}

/* The size rendered at has changed, and the context is the same: the
 * pictures the frontend is done with are made again now, the others when
 * they are next drawn into, and the last one goes on being what the next
 * render starts from */
static void dk_resize(int w, int h)
{
	if (!dkr.ready || w <= 0 || h <= 0)
		return;
	make_depth((u32)w, (u32)h);
	make_scene((u32)w, (u32)h);
	dkc_pictures_make((u32)w, (u32)h);
}

static u64 dk_get_texture(u32 tsp, u32 tcw, int area)
{
	dk_texture *t = dk_texcache_get(tsp, tcw, area);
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
	dk_image_give(dkr.kept_picture);
	dkr.kept_picture = dk_image_take(DK_POOL_32, (u32)width, (u32)height, 1);
	if (dkr.kept_picture != NULL && !dk_image_write(dkr.kept_picture, pixels))
	{
		dk_image_give(dkr.kept_picture);
		dkr.kept_picture = NULL;
	}
}

static bool upload_table(const DkImage *image, u32 width, u32 height, const void *data, u32 bytes)
{
	DkGpuAddr gpu;
	u8 *to = dkc_ring_take(bytes, 16, &gpu);
	if (to == NULL)
		return false;
	memcpy(to, data, bytes);
	dkc_copy_to_image(image, 0, 0, 0, width, height, gpu);
	return true;
}

/* Uploaded when they differ from what the GPU has */
static void check_tables(void)
{
	u8 fog[256];
	MakeFogTexture(fog);
	if (!dkr.fog_uploaded_valid || memcmp(dkr.fog_uploaded, fog, sizeof(fog)))
	{
		dkr.fog_uploaded_valid = upload_table(&dkr.fog_image, 128, 2, fog, sizeof(fog));
		memcpy(dkr.fog_uploaded, fog, sizeof(fog));
	}
	if (palette_updated || !dkr.palette_uploaded)
	{
		dkr.palette_uploaded = upload_table(&dkr.palette_image, 1024, 1, palette32_ram, 1024 * 4);
		palette_updated = !dkr.palette_uploaded;
	}
}

/* ---- A frame the game wrote to the framebuffer itself ---- */

/* Converted straight to where the GPU copies it from */
static bool upload_framebuffer(void)
{
	FramebufferRead fb;
	DkGpuAddr gpu;
	u8 *to;
	if (FB_R_SIZE.fb_x_size == 0 || FB_R_SIZE.fb_y_size == 0)
		return false;
	ReadFramebufferGeometry(&fb);
	if (dkr.fb_image == NULL || dkr.fb_image->width != (u32)fb.width || dkr.fb_image->height != (u32)fb.height)
	{
		dk_image_give(dkr.fb_image);
		dkr.fb_image = dk_image_take(DK_POOL_32, (u32)fb.width, (u32)fb.height, 1);
		if (dkr.fb_image == NULL)
			return false;
	}
	to = dkc_ring_take((u32)(fb.width * fb.height * 4), 16, &gpu);
	if (to == NULL)
		return false;
	ReadFramebufferTo(&fb, to, (size_t)fb.width * 4);
	dkc_copy_to_image(&dkr.fb_image->image, 0, 0, 0, (u32)fb.width, (u32)fb.height, gpu);
	return true;
}

static bool dk_process(TA_context *ctx)
{
	bool result;
	if (!dkr.ready || !dkc_begin())
		return false;
	if (!ctx->rend.isRTT)
		dk_overlay_prepare();
	if (ctx->rend.isRenderFramebuffer)
		return upload_framebuffer();
	if (!ctx->rend.isRTT)
		check_kept_picture();

	if (KillTex)
	{
		/* what was rendered to a texture and is not in video memory yet goes there before its picture does */
		rtt_watch_flush();
		dk_texcache_clear();
	}

	/* the modifier volumes' triangles far off the screen cut before the GPU clips them (rend/modvol_clip.h) */
	ta_set_modvol_clip(true);
	result = ta_parse_vdrc(ctx);
	dk_texcache_cleanup();
	if (result)
		check_tables();
	return result;
}

/* ---- Clipping ---- */

static int set_tile_clip(u32 val, int *rect)
{
	int clip[4] = { 0, 0, 0, 0 };
	const int clipmode = tile_clip(val, &dkr.matrices.viewport, clip);
	if (clipmode == TILECLIP_OUTSIDE)
		intersect_clip_rect(clip, dkr.base_scissor[0], dkr.base_scissor[1],
				dkr.base_scissor[2] - dkr.base_scissor[0], dkr.base_scissor[3] - dkr.base_scissor[1]);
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
	const xform *scissor = &dkr.matrices.scissor;
	float min_x, width, min_y, height;
	int x, y;
	if (settings.rend.WideScreen && !transform_matrix_clipped(&dkr.matrices))
	{
		set_rect(dkr.base_scissor, 0, 0, screen_width, screen_height);
		return;
	}
	transform_matrix_clip_x(&dkr.matrices, &min_x, &width);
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
	set_rect(dkr.base_scissor, x, y, x + round_at_least_0(width), y + round_at_least_0(height));
}

/* ---- The geometry ---- */

/* The frame's lists where the GPU reads them, and the sorted passes'
 * indices written there after the frame's */
static bool upload_geometry(void)
{
	const u32 vertex_bytes = TA_LIST_BYTES(pvrrc.verts);
	const u32 index_bytes = TA_LIST_BYTES(pvrrc.idx);
	const u32 sorted_bytes = SortPassesRoom() * sizeof(u32);
	/* (the volumes' triangles with those far off the screen cut, when the frame has them: rend/modvol_clip.h) */
	const bool clipped = TA_LIST_USED(pvrrc.mv_clip, ModTriangle) != 0;
	const u8 *modvols = clipped ? (const u8 *)TA_LIST_HEAD(pvrrc.mv_clip, ModTriangle) : (const u8 *)TA_LIST_HEAD(pvrrc.modtrig, ModTriangle);
	const u32 modvol_bytes = clipped ? TA_LIST_BYTES(pvrrc.mv_clip) : TA_LIST_BYTES(pvrrc.modtrig);
	const u32 modvol_at = (vertex_bytes + 15) & ~15u;
	const u32 index_at = (modvol_at + modvol_bytes + 15) & ~15u;
	DkGpuAddr gpu;
	u8 *to = dkc_ring_take(index_at + index_bytes + sorted_bytes, 16, &gpu);
	if (to == NULL)
		return false;
	memcpy(to, TA_LIST_HEAD(pvrrc.verts, Vertex), vertex_bytes);
	if (modvol_bytes != 0)
		memcpy(to + modvol_at, modvols, modvol_bytes);
	memcpy(to + index_at, TA_LIST_HEAD(pvrrc.idx, u32), index_bytes);
	/* (a flat triangle's colours are its last vertex's, as the console has them) */
	SortPassesTo(&dkr.sorted_passes, &dkr.prepass_passes, (u32 *)(void *)(to + index_at + index_bytes), true, false);
	dkr.have_modvols = modvol_bytes != 0;
	dkc_set_geometry(gpu, vertex_bytes, gpu + modvol_at, modvol_bytes, gpu + index_at);
	return true;
}

/* What the shaders read of the frame */
static void setup_frame(void)
{
	/* The normal matrix's clip space has y going down, as Vulkan's:
	 * deko3d's goes up, and nothing else differs */
	const xform *normal = &dkr.matrices.normal;
	const u8 *fog_colvert_bgra = (const u8 *)&FOG_COL_VERT;
	const u8 *fog_colram_bgra = (const u8 *)&FOG_COL_RAM;
	const u8 *fog_density = (const u8 *)&FOG_DENSITY;
	dk_vertex_constants vertex;
	dk_fragment_constants fragment;
	int i;

	if (!dkc_draw_room())
		return;
	memset(&vertex, 0, sizeof(vertex));
	vertex.normal_matrix[0] = normal->sx;
	vertex.normal_matrix[5] = -normal->sy;
	vertex.normal_matrix[10] = normal->sz;
	vertex.normal_matrix[12] = normal->tx;
	vertex.normal_matrix[13] = -normal->ty;
	vertex.normal_matrix[14] = normal->tz;
	vertex.normal_matrix[15] = 1.f;
	vertex.depth_scale = pvr_depth_scale(pvrrc.fZ_max);
	vertex.depth_mul = 1.f / normal->sz;
	dkc_set_vertex_constants(&vertex);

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
	dkc_set_fragment_constants(&fragment);

	dkc_set_texture(2, dkr.fog_descriptor, DKC_SAMPLER_POINT);
	dkc_set_texture(3, dkr.palette_descriptor, DKC_SAMPLER_POINT);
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
	const int *clip = clipmode == TILECLIP_OUTSIDE ? own : dkr.base_scissor;
	dk_rect r;
	if (within == NULL)
		return dkc_set_scissor(clip);
	set_rect(r, within[0] > clip[0] ? within[0] : clip[0], within[1] > clip[1] ? within[1] : clip[1],
			within[2] < clip[2] ? within[2] : clip[2], within[3] < clip[3] ? within[3] : clip[3]);
	return dkc_set_scissor(r);
}

/* The polygon's texture, or NULL where it has none (or none could be made) */
static const dk_texture *poly_texture(const PolyParam *poly)
{
	const dk_texture *t = PPW(poly->pcw, PCW_Texture) ? (const dk_texture *)(uintptr_t)poly->texid : NULL;
	return t != NULL && t->image != NULL ? t : NULL;
}

static void draw_poly(u32 listType, bool sortTriangles, const PolyParam *poly, u32 first, u32 count,
		int shadowPass, const int *within)
{
	const dk_texture *texture;
	const u32 pixelFmt = PPW(poly->tcw, TCW_PixelFmt);
	dk_poly_constants constants;
	dk_rect clip;
	int clipmode, stencil = DK_STENCIL_NONE;
	bool palette, trilinear, discards, depthWrite;
	u32 key, depthFunc, reference = 0;
	if (!dkc_draw_room())
		return;
	clipmode = set_tile_clip(poly->tileclip, clip);
	if (!scissor_poly(clipmode, clip, within))
		return;

	texture = poly_texture(poly);
	palette = tex_gpu_paletted(poly->tsp, poly->tcw, 0);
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
			| ((u32)(shadowPass != SHADOW_PASS_NONE) << TRI_SC_SHADOWED);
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
	dkc_set_poly(&constants);

	if (texture != NULL)
		dkc_set_texture(0, dk_texture_descriptor(texture), dkc_poly_sampler(poly->tsp));
	dkc_set_shaders(DK_VS_TRI, DK_FS_PLAIN + (texture == NULL ? 0 : palette ? 2 : 1)
			+ (PPW(poly->pcw, PCW_Gouraud) ? 3 : 0) + (discards ? 6 : 0));
	dkc_set_vertices(DK_VERTICES_MAIN);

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
	if (shadowPass != SHADOW_PASS_NONE)
	{
		/* Drawn again for its shadow: where this polygon is the one showing
		 * (same depth), takes shadows (stencil bit 7) and is in a volume
		 * (bit 0). Bit 6 marks the pixels drawn this way; whether one already
		 * marked may be drawn over is what tells the two kinds apart. */
		depthWrite = false;
		depthFunc = 2;
		stencil = shadowPass == SHADOW_PASS_LATER_WINS ? DK_STENCIL_LATER_WINS : DK_STENCIL_EARLIER_WINS;
		reference = shadowPass == SHADOW_PASS_LATER_WINS ? 0xC1 : 0x81;
	}
	else if (listType == ListType_Opaque || listType == ListType_Punch_Through)
	{
		stencil = DK_STENCIL_SHADOW;
		reference = PPW(poly->pcw, PCW_Shadow) != 0 ? 0x80 : 0;
	}
	dkc_set_depth_stencil(true, depthWrite, depthFunc, stencil, reference);

	/* Apparently punch-through polys support blending, or at least some combinations
	 * An opaque polygon is blended by its instructions too when it is in a
	 * list continuation; the ones of the first render pass have had theirs
	 * set to source x 1 and destination x 0 when the list was read. */
	if (shadowPass == SHADOW_PASS_NONE
			&& (listType == ListType_Translucent || listType == ListType_Punch_Through
				|| PPW(poly->tsp, TSP_SrcInstr) != 1 || PPW(poly->tsp, TSP_DstInstr) != 0))
		dkc_set_blend(DK_BLEND_PVR + (int)(PPW(poly->tsp, TSP_SrcInstr) * 8 + PPW(poly->tsp, TSP_DstInstr)));
	else
		dkc_set_blend(DK_BLEND_OFF);

	dkc_set_cull((int)PPW(poly->isp, ISP_TSP_CullMode));
	dkc_draw_indexed(!(sortTriangles && !settings.pvr.Emulation.AlphaSortMode), first, count);
}

/* The polygons of a list that take shadows, drawn again where they are in a
 * modifier volume: see rend/shadows.h. */
static void draw_shadowed(u32 listType, const PolyParam *polys, u32 first, u32 last, const ScreenBounds *area, const int *scissor)
{
	const PolyParam *pp_end = polys + last;
	const PolyParam *pp;
	for (pp = polys + first; pp != pp_end; pp++)
		if (CanDrawShadowed(listType, pp) && poly_overlaps(pp, area))
			draw_poly(listType, false, pp, pp->first, pp->count,
					shadow_later_wins(listType, pp) ? SHADOW_PASS_LATER_WINS : SHADOW_PASS_EARLIER_WINS, scissor);
}

/* The state the volumes, and what is drawn for its depth or stencil alone,
 * have in common */
static void set_shape(int vertices, int blend, float shade)
{
	dk_poly_constants constants;
	memset(&constants, 0, sizeof(constants));
	constants.clip_test[0] = shade;
	dkc_set_poly(&constants);
	dkc_set_shaders(DK_VS_MODVOL, DK_FS_MODVOL);
	dkc_set_vertices(vertices);
	dkc_set_blend(blend);
}

static void draw_sorted(const SortTrigDrawParam *polys, u32 count, bool multipass)
{
	const u32 base = (u32)TA_LIST_USED(pvrrc.idx, u32);
	u32 i;
	for (i = 0; i < count; i++)
		draw_poly(ListType_Translucent, true, polys[i].ppid, base + polys[i].first, polys[i].count, SHADOW_PASS_NONE, NULL);

	if (!multipass || !settings.rend.TranslucentPolygonDepthMask)
		return;
	/* Sorted translucent polygons are drawn without writing depth. Where
	 * a later render pass needs their depth (Cosmic Smash), it is written
	 * now, for those that do not have Z write disabled. */
	for (i = 0; i < count; i++)
	{
		const SortTrigDrawParam *param = &polys[i];
		dk_rect clip;
		if (param->count <= 2 || PPW(param->ppid->isp, ISP_TSP_ZWriteDis) || !dkc_draw_room())
			continue;
		if (!scissor_poly(set_tile_clip(param->ppid->tileclip, clip), clip, NULL))
			continue;
		set_shape(DK_VERTICES_POSITION, DK_BLEND_DEPTH_ONLY, 0.f);
		dkc_set_depth_stencil(true, true, 6, DK_STENCIL_NONE, 0);
		dkc_set_cull((int)PPW(param->ppid->isp, ISP_TSP_CullMode));
		dkc_draw_indexed(false, base + param->first, param->count);
	}
}

/* The depth prepass of a sorted list: rend/sorter.h */
static void draw_prepass(const SortTrigDrawParam *polys, u32 count)
{
	const u32 base = (u32)TA_LIST_USED(pvrrc.idx, u32);
	u32 i;
	for (i = 0; i < count; i++)
	{
		const PolyParam *poly = polys[i].ppid;
		const dk_texture *texture = poly_texture(poly);
		const bool palette = tex_gpu_paletted(poly->tsp, poly->tcw, 0);
		const u32 pixelFmt = PPW(poly->tcw, TCW_PixelFmt);
		dk_poly_constants constants;
		dk_rect clip;
		int clipmode;
		if (!dkc_draw_room())
			return;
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
		dkc_set_poly(&constants);
		if (texture != NULL)
			dkc_set_texture(0, dk_texture_descriptor(texture), dkc_poly_sampler(poly->tsp));
		dkc_set_shaders(DK_VS_TRI, DK_FS_PREPASS + (texture != NULL ? 1 : 0) + (PPW(poly->pcw, PCW_Gouraud) ? 2 : 0));
		dkc_set_vertices(DK_VERTICES_MAIN);
		dkc_set_blend(DK_BLEND_DEPTH_ONLY);
		dkc_set_depth_stencil(true, true, 6, DK_STENCIL_NONE, 0);
		dkc_set_cull((int)PPW(poly->isp, ISP_TSP_CullMode));
		dkc_draw_indexed(false, base + polys[i].first, polys[i].count);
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
		draw_poly(listType, sortTriangles, pp, pp->first, pp->count, SHADOW_PASS_NONE, NULL);
	}
}

static void draw_modvols(int first, int count, const RenderPass *previous_pass, const RenderPass *current_pass)
{
	const ModifierVolumeParam *mvo = TA_LIST_HEAD(pvrrc.global_param_mvo, ModifierVolumeParam);
	const ModifierVolumeParam *params = &mvo[first];
	ScreenBounds area;
	int mod_base = -1;
	int cmv;
	if (count == 0 || !dkr.have_modvols)
		return;

	for (cmv = 0; cmv < count; cmv++)
	{
		const ModifierVolumeParam *param = &params[cmv];
		const u32 mv_mode = PPW(param->isp, ISP_Modvol_DepthMode);
		u32 mvFirst, mvCount;
		dk_rect clip;
		bool visible;
		mv_clip_range_get(&pvrrc, mvo, param, &mvFirst, &mvCount);
		if (mvCount == 0)
			continue;
		if (mod_base == -1)
			mod_base = (int)mvFirst;
		if (!dkc_draw_room())
			return;
		/* clipped like a polygon, to the rectangle it was sent under if it asked to be
		 * (and with nothing of it left, nothing of it drawn) */
		visible = scissor_poly(set_tile_clip(param->tileclip, clip), clip, NULL);
		set_shape(DK_VERTICES_MODVOL, DK_BLEND_DEPTH_ONLY, 0.f);
		dkc_set_cull((int)PPW(param->isp, ISP_Modvol_CullMode));
		/* OR'ing (open volume or quad), or XOR'ing (closed volume) */
		dkc_set_depth_stencil(true, false, 4, !PPW(param->isp, ISP_Modvol_VolumeLast) && mv_mode > 0
				? DK_STENCIL_OR : DK_STENCIL_XOR, 2);
		if (visible)
			dkc_draw(false, mvFirst * 3, mvCount * 3);

		if (mv_mode == 1 || mv_mode == 2)
		{
			/* Sum the area */
			if (!dkc_draw_room())
				return;
			dkc_set_depth_stencil(false, false, 7, mv_mode == 1 ? DK_STENCIL_INCLUSION : DK_STENCIL_EXCLUSION, 1);
			if (visible)
				dkc_draw(false, (u32)mod_base * 3, (mvFirst + mvCount - (u32)mod_base) * 3);
			mod_base = -1;
		}
	}

	/* The polygons that take shadows, again, where they are in a volume */
	area = shadow_modvol_bounds(first, count);
	if (!screen_bounds_empty(&area))
	{
		int rect[4];
		dk_rect scissor;
		bounds_to_scissor(&area, &dkr.matrices.viewport, rect);
		set_rect(scissor, rect[0], rect[1], rect[0] + rect[2], rect[1] + rect[3]);
		draw_shadowed(ListType_Opaque, TA_LIST_HEAD(pvrrc.global_param_op, PolyParam),
				previous_pass->op_count, current_pass->op_count, &area, scissor);
		draw_shadowed(ListType_Punch_Through, TA_LIST_HEAD(pvrrc.global_param_pt, PolyParam),
				previous_pass->pt_count, current_pass->pt_count, &area, scissor);
	}

	/* What is left: darkened as it is. The background polygon is the
	 * rectangle drawn: the first four vertices' positions. */
	if (!dkc_draw_room() || !dkc_set_scissor(dkr.base_scissor))
		return;
	set_shape(DK_VERTICES_POSITION, DK_BLEND_ALPHA, 1.f - FPU_SHAD_SCALE.scale_factor / 256.f);
	dkc_set_depth_stencil(false, false, 7, DK_STENCIL_FINAL, 0x81);
	dkc_set_cull(0);
	dkc_draw_indexed(true, 0, 4);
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
		draw_list(ListType_Opaque, false, TA_LIST_HEAD(pvrrc.global_param_op, PolyParam), previous.op_count, current->op_count);
		draw_list(ListType_Punch_Through, false, TA_LIST_HEAD(pvrrc.global_param_pt, PolyParam), previous.pt_count, current->pt_count);
		draw_modvols(previous.mvo_count, current->mvo_count - previous.mvo_count, &previous, current);
		if (current->autosort)
		{
			u32 n;
			const SortTrigDrawParam *draws = SortPassDraws(&dkr.prepass_passes, (u32)pass, &n);
			draw_prepass(draws, n);
			draws = SortPassDraws(&dkr.sorted_passes, (u32)pass, &n);
			if (!settings.pvr.Emulation.AlphaSortMode)
				draw_sorted(draws, n, pass < npasses - 1);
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

/* ---- The screen ---- */

static bool begin_picture(const DkImage *depth)
{
	dkr.target = dkc_next_picture((u32)screen_width, (u32)screen_height, dkr.last_picture);
	if (dkr.target == NULL)
		return false;
	dkr.write_out = depth != NULL && dkr.scene != NULL ? compute_frame_write_out((u32)screen_height) : 0;
	dkc_set_target(dkr.write_out != 0 ? &dkr.scene->image : &dkr.target->image, 0, depth, (u32)screen_width, (u32)screen_height);
	return true;
}

static bool begin_screen(void)
{
	float r = 0.f, g = 0.f, b = 0.f;
	bool keep, there;
	if (!make_depth((u32)screen_width, (u32)screen_height))
		return false;
	transform_matrix_calc(&dkr.matrices, &pvrrc);
	/* The render starts from the last picture: it covers only part of the
	 * screen, and the game has drawn to this framebuffer lately. (Only for
	 * such a render: one that covers the screen pays nothing.) */
	keep = !pvrrc.clearFramebuffer && transform_matrix_clipped(&dkr.matrices)
			&& (dkr.last_picture != NULL || dkr.kept_picture != NULL);
	if (!begin_picture(&dkr.depth_image))
		return false;
	/* A framebuffer the game has not drawn to lately starts as the border
	 * colour; any other starts black */
	if (pvrrc.clearFramebuffer)
	{
		r = VO_BORDER_COL.Red / 255.f;
		g = VO_BORDER_COL.Green / 255.f;
		b = VO_BORDER_COL.Blue / 255.f;
	}
	/* (it may be there already: a frame drawn again before it was shown) */
	there = keep && dkr.target == dkr.last_picture && dkr.write_out == 0;
	if (!there)
		dkc_clear_color(r, g, b, 1.f);
	dkc_clear_depth();
	if (keep && !there)
		/* (the picture kept from another context can be of another size) */
		dkc_draw_quad(dkr.last_picture != NULL ? dkr.last_picture->descriptor : dkr.kept_picture->descriptor,
				dkr.last_picture != NULL && dkr.last_picture->width == (u32)screen_width
					&& dkr.last_picture->height == (u32)screen_height ? DKC_SAMPLER_POINT : DKC_SAMPLER_LINEAR,
				DK_BLEND_OFF, 1.f, 0.f, 0.f, (float)screen_width, (float)screen_height, 0.f, 0.f, 1.f, 1.f);
	set_base_scissor();
	return true;
}

static void end_screen(void)
{
	if (dkr.write_out != 0)
	{
		dkc_set_target(&dkr.target->image, 0, NULL, (u32)screen_width, (u32)screen_height);
		dkc_draw_writeout(dkr.scene->descriptor, dkr.write_out);
	}
	/* what goes over the picture, onto it */
	dk_overlay_draw();
	dkr.last_picture = dkr.target;
	if (dkr.kept_picture != NULL)
	{
		dk_image_give(dkr.kept_picture);
		dkr.kept_picture = NULL;
	}
	dkc_submit(false);
	dkc_set_frame(dkr.target);
}

static void dk_keep_picture(void)
{
	const u8 *pixels;
	u8 *to;
	if (!dkr.ready || dkr.last_picture == NULL)
		return;
	pixels = dk_read_image(&dkr.last_picture->image, 0, 0, dkr.last_picture->width, dkr.last_picture->height);
	if (pixels == NULL)
		return;
	to = last_picture_keep((int)dkr.last_picture->width, (int)dkr.last_picture->height);
	if (to != NULL)
		memcpy(to, pixels, (size_t)dkr.last_picture->width * dkr.last_picture->height * 4);
}

/* Into the screen's picture, where the game's 640x480 is, as the other
 * renderers draw it */
static bool draw_framebuffer(void)
{
	const xform *viewport = &dkr.matrices.viewport;
	float x, y;
	if (!begin_picture(NULL))
		return false;
	transform_matrix_calc(&dkr.matrices, &pvrrc);
	dkc_clear_color(0.f, 0.f, 0.f, 1.f);
	x = xform_x(viewport, 0.f);
	y = xform_y(viewport, 0.f);
	dkc_draw_quad(dkr.fb_image->descriptor, DKC_SAMPLER_LINEAR, DK_BLEND_OFF, 1.f,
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
	u32 widthPow2 = 8, heightPow2 = 8;
	u32 tcw, tsp = 0, u, v;
	dk_texture *rtt;

	transform_matrix_calc(&dkr.matrices, &pvrrc);
	dkr.rtt_addr = FB_W_SOF1 & VRAM_MASK;
	while (heightPow2 < origHeight)
		heightPow2 *= 2;
	while (widthPow2 < origWidth)
		widthPow2 *= 2;
	if (!make_depth(widthPow2 * scale, heightPow2 * scale))
		return false;

	/* what an earlier render left waiting in this memory, while its picture is still what it was: see rtt_watch.h */
	dk_rtt_supersede(dkr.rtt_addr, clipX, clipY, clipWidth, clipHeight);
	/* (modes past these pack no 16-bit texture: as the other renderers, 0's) */
	tcw = TAW_SET(TAW_SET(0, TCW_TexAddr, dkr.rtt_addr >> 3), TCW_ScanOrder, 1);
	if (FB_W_CTRL.fb_packmode < 4)
		tcw = TAW_SET(tcw, TCW_PixelFmt, formats[FB_W_CTRL.fb_packmode]);
	for (u = 0; u <= 7 && (8u << u) < origWidth; u++)
		;
	for (v = 0; v <= 7 && (8u << v) < origHeight; v++)
		;
	tsp = TAW_SET(TAW_SET(tsp, TSP_TexU, u), TSP_TexV, v);

	rtt = dkr.rtt_texture = dk_texcache_get(tsp, tcw, 0);
	if (rtt->image == NULL)
		texcache_create(&rtt->base);
	rtt->spare = dk_image_take(DK_POOL_TARGET, widthPow2 * scale, heightPow2 * scale, 1);
	if (rtt->spare == NULL)
		return false;
	dkc_set_target(&rtt->spare->image, 0, &dkr.depth_image, widthPow2 * scale, heightPow2 * scale);
	dkc_clear_color(0.f, 0.f, 0.f, 1.f);
	dkc_clear_depth();
	dkc_set_view(origWidth * scale, origHeight * scale);
	/* only the pixel clip is written */
	set_rect(dkr.base_scissor, (int)(clipX * scale), (int)(clipY * scale),
			(int)((clipX + clipWidth) * scale), (int)((clipY + clipHeight) * scale));
	return true;
}

static void end_rtt(void)
{
	dk_texture *rtt = dkr.rtt_texture;
	dk_texture_swap_with_spare(rtt);
	rtt->base.dirty = 0;
	rtt->base.stride_read = 0;	/* (rendered, not read) */
	rtt->base.made_type = 0;
	libCore_vramlock_Lock(rtt->base.sa_tex, rtt->base.sa + rtt->base.size - 1, &rtt->base);
	/* video memory gets it when something first touches it there */
	dk_rtt_watch(rtt, dkr.rtt_addr, pvrrc.fb_X_CLIP.min, pvrrc.fb_Y_CLIP.min,
			pvrrc.fb_X_CLIP.max - pvrrc.fb_X_CLIP.min + 1, pvrrc.fb_Y_CLIP.max - pvrrc.fb_Y_CLIP.min + 1);
	dkr.rtt_texture = NULL;
	/* the GPU begins it now, and not with the frame's end */
	dkc_submit(true);
}

/* ---- The frame ---- */

static bool dk_render(void)
{
	if (!dkr.ready || !dkc_begin())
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
	if (!(pvrrc.isRTT ? begin_rtt() : begin_screen()))
	{
		dkr.rtt_texture = NULL;
		return false;
	}
	/* (after what may read textures back or let memory go) */
	if (upload_geometry())
	{
		setup_frame();
		draw_frame();
	}
	if (pvrrc.isRTT)
		end_rtt();
	else
		end_screen();
	return !pvrrc.isRTT;
}

static const renderer_ops dk_renderer_ops =
{
	dk_init,
	dk_resize,
	dk_term,
	dk_process,
	dk_render,
	dk_keep_picture,
	dk_get_texture,
	NULL,
	NULL,
	NULL,
	NULL,
	NULL,
	NULL
};

const renderer_ops *rend_Deko3D(void)
{
	return &dk_renderer_ops;
}
