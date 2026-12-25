/* See mtl_hdr.h */
#include <string.h>
#include "mtl_hdr.h"
#include "rend/hdr/hdr_output.h"
#include "rend/hdr/hdr_transform.h"

/* The shaders' textures (hdr_transform.glsl, hdr_post.frag) */
enum { BIND_PICTURE = 0, BIND_TABLES = 9, BIND_BAND_T = 13, BIND_BAND_W = 14 };
/* in the order of their bindings */
enum { TABLE_ACES2, TABLE_FILM, TABLE_DESAT, TABLE_CUBE, TABLES };

static struct
{
	bool ready;
	/* What encodes the picture, and with the post effects makes light of it
	 * and puts it together again: the ones that draw into half floats for
	 * both formats of theirs */
	void *encode, *composite;
	void *linear[2], *bloom[2][HDR_BLOOM_STAGES];
	void *tables[TABLES];
	unsigned generation;	/* of the tables there */
	bool cube;				/* there is one in its texture */
	/* The post effects' pictures: the scene's light and the bloom's */
	void *scene, *images[HDR_POST_IMAGES];
	u32 scene_width, scene_height, images_width[HDR_POST_IMAGES], images_height[HDR_POST_IMAGES];
	bool compact;
} hdr;

static bool pipelines_make(void)
{
	u32 i, f;
	hdr.encode = mtlc_screen_pipeline(MTL_FS_HDR_ENCODE, mtlc.hdr_format, false);
	hdr.composite = mtlc_screen_pipeline(MTL_FS_HDR_POST, mtlc.hdr_format, false);
	if (hdr.encode == NULL || hdr.composite == NULL)
		return false;
	for (f = 0; f < 2; f++)
	{
		const u32 format = f != 0 ? MTLC_RG11B10F : MTLC_RGBA16F;
		hdr.linear[f] = mtlc_screen_pipeline(MTL_FS_HDR_LINEAR, format, false);
		if (hdr.linear[f] == NULL)
			return false;
		for (i = 0; i < HDR_BLOOM_STAGES; i++)
		{
			hdr.bloom[f][i] = mtlc_screen_pipeline(MTL_FS_BLOOM + (int)i, format, i == HDR_BLOOM_UP);
			if (hdr.bloom[f][i] == NULL)
				return false;
		}
	}
	return true;
}

bool mtl_hdr_init(void)
{
	memset(&hdr, 0, sizeof(hdr));
	hdr.generation = hdr_dt_generation() - 1;
	hdr.tables[TABLE_ACES2] = mtlc_texture_new(MTLC_RGBA16F, HDR_DT_ACES2_LUT_WIDTH, 1, 1, false);
	hdr.tables[TABLE_FILM] = mtlc_texture_new(MTLC_RGBA16F, HDR_DT_FILM_LUT_WIDTH, 1, 1, false);
	hdr.tables[TABLE_DESAT] = mtlc_texture_new(MTLC_RGBA16F, HDR_DT_DESAT_WIDTH, HDR_DT_DESAT_HEIGHT, 1, false);
	hdr.tables[TABLE_CUBE] = mtlc_texture_cube_new(MTLC_RGBA16F, HDR_DT_ACES2_CUBE);
	hdr.ready = hdr.tables[TABLE_ACES2] != NULL && hdr.tables[TABLE_FILM] != NULL && hdr.tables[TABLE_DESAT] != NULL
			&& hdr.tables[TABLE_CUBE] != NULL && pipelines_make();
	if (!hdr.ready)
		mtl_hdr_term();
	return hdr.ready;
}

static void images_drop(void)
{
	u32 i;
	mtlc_release(&hdr.scene);
	for (i = 0; i < HDR_POST_IMAGES; i++)
		mtlc_release(&hdr.images[i]);
	hdr.scene_width = hdr.scene_height = 0;
	memset(hdr.images_width, 0, sizeof(hdr.images_width));
	memset(hdr.images_height, 0, sizeof(hdr.images_height));
}

void mtl_hdr_term(void)
{
	u32 i, f;
	images_drop();
	mtlc_release(&hdr.encode);
	mtlc_release(&hdr.composite);
	for (f = 0; f < 2; f++)
	{
		mtlc_release(&hdr.linear[f]);
		for (i = 0; i < HDR_BLOOM_STAGES; i++)
			mtlc_release(&hdr.bloom[f][i]);
	}
	for (i = 0; i < TABLES; i++)
		mtlc_release(&hdr.tables[i]);
	memset(&hdr, 0, sizeof(hdr));
}

static bool image_make(void **image, u32 *w, u32 *h, u32 width, u32 height)
{
	if (*image != NULL && *w == width && *h == height)
		return true;
	mtlc_release(image);
	*image = mtlc_texture_new(hdr.compact ? MTLC_RG11B10F : MTLC_RGBA16F, width, height, 1, true);
	*w = *image != NULL ? width : 0;
	*h = *image != NULL ? height : 0;
	return *image != NULL;
}

/* False where one of them could not be made */
static bool images_make(const struct hdr_post_plan *plan, u32 width, u32 height)
{
	const bool compact = hdr_post_compact();
	u32 i;
	if (compact != hdr.compact)
		images_drop();
	hdr.compact = compact;
	if (!image_make(&hdr.scene, &hdr.scene_width, &hdr.scene_height, width, height))
		return false;
	for (i = 0; i < HDR_POST_IMAGES; i++)
		if (plan->w[i] != 0 && !image_make(&hdr.images[i], &hdr.images_width[i], &hdr.images_height[i], plan->w[i], plan->h[i]))
			return false;
	return true;
}

void mtl_hdr_prepare(u32 width, u32 height)
{
	struct hdr_post_plan plan;
	if (!hdr.ready || !hdr_post_enabled() || width == 0 || height == 0)
		return;
	hdr_post_plan_make(&plan, width, height);
	images_make(&plan, width, height);
}

/* ---- The tables ---- */

/* A table of unorm16s, @channels a texel, as half floats: the 16-bit
 * format every GPU filters. NULL: zeros, which nothing reads. */
static bool table_upload(int table, const uint16_t *data, u32 width, u32 height, u32 channels)
{
	const mtl_span to = mtlc_ring_take((size_t)width * height * 8);
	uint16_t *texel = (uint16_t *)(void *)to.cpu;
	u32 i, c;
	if (to.cpu == NULL)
		return false;
	if (data == NULL)
		memset(to.cpu, 0, (size_t)width * height * 8);
	else
		for (i = 0; i < width * height; i++)
			for (c = 0; c < 4; c++)
				*texel++ = hdr_dt_unorm16_to_half(data[i * channels + (c < channels ? c : 0)]);
	mtlc_copy_to_texture(hdr.tables[table], 0, 0, 0, width, height, &to, 0, width * 8, height);
	return true;
}

/* What hdr_transform.c has made anew, copied */
static void tables_look(void)
{
	const unsigned generation = hdr_dt_generation();
	const uint16_t *cube;
	mtl_span to;
	bool there;
	if (generation == hdr.generation)
		return;
	there = table_upload(TABLE_ACES2, hdr_dt_aces2_lut(), HDR_DT_ACES2_LUT_WIDTH, 1, 4)
			&& table_upload(TABLE_FILM, hdr_dt_film_lut(), HDR_DT_FILM_LUT_WIDTH, 1, 1)
			&& table_upload(TABLE_DESAT, hdr_dt_film_desat(), HDR_DT_DESAT_WIDTH, HDR_DT_DESAT_HEIGHT, 4);
	cube = hdr_dt_aces2_cube();
	hdr.cube = false;
	if (cube != NULL)
	{
		const size_t bytes = (size_t)HDR_DT_ACES2_CUBE * HDR_DT_ACES2_CUBE * HDR_DT_ACES2_CUBE * 8;
		to = mtlc_ring_take(bytes);
		if (to.cpu != NULL)
		{
			memcpy(to.cpu, cube, bytes);
			mtlc_copy_to_cube(hdr.tables[TABLE_CUBE], HDR_DT_ACES2_CUBE, &to, HDR_DT_ACES2_CUBE * 8);
			hdr.cube = true;
		}
		else
			there = false;
	}
	if (there)
		hdr.generation = generation;
}

/* ---- Encoding ---- */

static bool pass(void *target, u32 width, u32 height, int load)
{
	mtl_target t;
	memset(&t, 0, sizeof(t));
	t.color = target;
	t.width = width;
	t.height = height;
	t.load = load;
	return mtlc_pass_begin(&t);
}

static void bind_tables(const struct hdr_dt_block *block)
{
	int i;
	mtlc_set_uniforms(block, sizeof(*block));
	for (i = 0; i < TABLES; i++)
		/* (Vulkan's samplers for them) */
		mtlc_set_texture_at((u32)(BIND_TABLES + i), hdr.tables[i], i == TABLE_ACES2 ? MTLC_SAMPLER_WRAP : MTLC_SAMPLER_LINEAR);
}

static void *post_image(int image)
{
	return image == HDR_POST_SCENE ? hdr.scene : hdr.images[image];
}

/* The picture through the post effects: into scene-linear light, the bloom
 * made of that, and both put together and encoded */
static void post_encode(const mtl_picture *p, const struct hdr_dt_block *block, const struct hdr_encode_params *params,
		const struct hdr_post_plan *plan)
{
	const int f = hdr.compact ? 1 : 0;
	struct
	{
		struct hdr_encode_params encode;
		struct hdr_post_params post;
	} both;
	int i;
	if (!pass(hdr.scene, p->width, p->height, MTLC_LOAD_NOTHING))
		return;
	mtlc_set_texture_at(BIND_PICTURE, p->texture, MTLC_SAMPLER_POINT);
	bind_tables(block);
	mtlc_set_push(params, sizeof(*params));
	mtlc_draw_screen(hdr.linear[f]);
	for (i = 0; i < plan->passes; i++)
	{
		const struct hdr_post_pass *q = &plan->pass[i];
		/* (one that is added to what is there needs it) */
		if (!pass(hdr.images[q->dst], plan->w[q->dst], plan->h[q->dst], q->stage == HDR_BLOOM_UP ? MTLC_LOAD_KEEP : MTLC_LOAD_NOTHING))
			return;
		mtlc_set_texture_at(BIND_PICTURE, post_image(q->src), MTLC_SAMPLER_LINEAR);
		mtlc_set_push(&q->params, sizeof(q->params));
		mtlc_draw_screen(hdr.bloom[f][q->stage]);
	}
	if (!pass(p->hdr, p->width, p->height, MTLC_LOAD_NOTHING))
		return;
	both.encode = *params;
	both.encode.pad[1] = (int32_t)p->width;		/* (what the shader would ask the texture for) */
	both.encode.pad[2] = (int32_t)p->height;
	both.post = plan->composite;
	mtlc_set_texture_at(BIND_PICTURE, hdr.scene, MTLC_SAMPLER_LINEAR);
	mtlc_set_texture_at(BIND_BAND_T, post_image(plan->band_t), MTLC_SAMPLER_LINEAR);
	mtlc_set_texture_at(BIND_BAND_W, post_image(plan->band_w), MTLC_SAMPLER_LINEAR);
	bind_tables(block);
	mtlc_set_push(&both, sizeof(both));
	mtlc_draw_screen(hdr.composite);
}

void mtl_hdr_encode(mtl_picture *p)
{
	struct hdr_dt_block block;
	struct hdr_encode_params params;
	if (!hdr.ready || p->hdr == NULL)
		return;
	memset(&block, 0, sizeof(block));
	memset(&params, 0, sizeof(params));
	hdr_dt_fill(&block, hdr_output.paper_white_nits, hdr_output.max_nits, hdr_output.panel_peak_nits, hdr_output.panel_xy);
	tables_look();
	/* the cube only once the texture has it, whatever the block says */
	if (!hdr.cube)
		block.gm[2] = 0.0f;
	hdr_encode_params_fill(&params, &hdr_output, 1);
	if (hdr_post_enabled())
	{
		struct hdr_post_plan plan;
		hdr_post_plan_make(&plan, p->width, p->height);
		/* (they are there: mtl_hdr_prepare(). What cannot be made: the
		 * picture encoded without them) */
		if (images_make(&plan, p->width, p->height))
		{
			post_encode(p, &block, &params, &plan);
			return;
		}
	}
	if (!pass(p->hdr, p->width, p->height, MTLC_LOAD_NOTHING))
		return;
	mtlc_set_texture_at(BIND_PICTURE, p->texture, MTLC_SAMPLER_POINT);
	bind_tables(&block);
	mtlc_set_push(&params, sizeof(params));
	mtlc_draw_screen(hdr.encode);
}
