/* The Direct3D 9 renderer's polygons in shader model 2: which pixel shader
 * draws one, and its constants. The flags (DX9B_*) that shader model 3's
 * shader branches on are made numbers here, which the shader's arithmetic
 * takes - 64 instructions and no branches are what there is (dx9_shaders.hlsl,
 * DX9_SM 2) - and what costs most is a shader of its own.
 *
 * Nothing of Direct3D's in here: tools/rend/dx9_bytecode_test.c runs these
 * and the bytecode of both models against each other, on any host. */
#ifndef DX9_SM2_H
#define DX9_SM2_H

#include <retro_inline.h>

/* The polygons' flags: bit i is component i % 4 of constant register
 * c8 + i / 4 in shader model 3, 0 or 1 */
enum
{
	DX9B_UseAlpha,
	DX9B_IgnoreTexA,
	DX9B_Offset,
	DX9B_BumpMap,
	DX9B_ColorClamp,
	DX9B_TriLinear,
	DX9B_ClipInside,
	DX9B_AlphaTest,
	DX9B_Shadowed,		/* drawn a second time where it is in a modifier volume: rend/shadows.h */
	DX9B_ShadInstr0,	/* the shading instruction, 0 to 3 */
	DX9B_ShadInstr1,
	DX9B_Fog0,			/* the fog control, 0 to 3 */
	DX9B_Fog1,
	DX9B_SwapRB,		/* a texture that holds R G B A bytes (and the card reads B G R A) */
	DX9B_Count
};

/* The polygons' shaders: what is drawn (as DX9PS_Plain to DX9PS_Palette,
 * then a bump map), + DX9SM2_FOG_TABLE with the fog's table; DX9SM2_FogAlone
 * for the fog's colour in place of the pixel; + DX9SM2_DISCARD where a pixel
 * can be left out (which costs the card its early depth test) */
enum
{
	DX9SM2_Plain,
	DX9SM2_Texture,
	DX9SM2_Palette,
	DX9SM2_Bump,
	DX9SM2_FogAlone = 8,
	DX9SM2_Undiscarded,		/* (as many as there are of either kind) */
	DX9SM2_Polygons = 2 * DX9SM2_Undiscarded
};
#define DX9SM2_FOG_TABLE 4
#define DX9SM2_DISCARD DX9SM2_Undiscarded

/* The constant registers */
enum
{
	DX9SM2_FirstConstant = 12,	/* a polygon's: a dx9_sm2_constants */
	DX9SM2_FogConstant = 24,	/* a frame's: the fog density, 0, 0, 1; then dx9_sm2_steps */
	DX9SM2_StepsConstant = 25
};

/* What the fog's table is looked up with: of the frame's constants, as they
 * never change. (Constants, and not numbers of the shader's own: an
 * instruction reads one register, and the compiler does not pack them so.) */
static const float dx9_sm2_steps[6][4] =
{
	{ 1.f / 16.f, 1.f, 64.f, 0.f },
	{ 1.f / 4.f, 1.f, 32.f, 0.f },
	{ 1.f / 2.f, 1.f, 16.f, 0.f },
	{ 16.f, 1.f, 0.5f, -16.f },
	{ 1.f / 128.f, 0.f, 0.5f, 0.f },
	{ 255.f / 256.f, -255.f / 256.f, 255.f * 255.f / 256.f, 0.f }
};

/* (as dx9_shaders.hlsl names them) */
typedef struct dx9_sm2_constants
{
	float color_mul[4];
	float color_add[4];
	float tex_red[4];
	float tex_blue[4];
	float shade[4];
	float palette_row[4];
	float fog_keep[4];
	float fog_color[4];
	float discard[4];
	float written_alpha[4];
	float clamp_min[4];
	float clamp_max[4];
} dx9_sm2_constants;

/* The frame's, as shader model 3's shader has them in c0 to c4: the clamping
 * limits, the fog's colours for the table and for the vertices, and the alpha
 * test's value, the fog density, the shadows' scale */
enum { DX9SM2_ClampMin, DX9SM2_ClampMax, DX9SM2_FogColRam, DX9SM2_FogColVert, DX9SM2_FrameParams, DX9SM2_FrameConstants };

static INLINE void dx9_sm2_set(float *to, float x, float y, float z, float w)
{
	to[0] = x;
	to[1] = y;
	to[2] = z;
	to[3] = w;
}

/* @kind: DX9SM2_Plain to DX9SM2_Palette; @flags: DX9B_*, but for
 * DX9B_ClipInside, which is not the shader's here; @params: the trilinear
 * pass's alpha, where the palette's first colour is, the depth prepass's
 * least alpha. Which shader. */
static INLINE int dx9_sm2_polygon(int kind, unsigned flags, const float params[4],
		float frame[DX9SM2_FrameConstants][4], dx9_sm2_constants *c)
{
#define DX9SM2_HAS(b) (((flags >> DX9B_##b) & 1u) != 0)
	const float quarter_turn = 1.5707963f;
	const float shadow = DX9SM2_HAS(Shadowed) ? frame[DX9SM2_FrameParams][2] : 1.f;
	const float trilinear = DX9SM2_HAS(TriLinear) ? params[0] : 1.f;
	const unsigned instr = (flags >> DX9B_ShadInstr0) & 3u;
	const unsigned fog = (flags >> DX9B_Fog0) & 3u;
	const int textured = kind != DX9SM2_Plain;
	const int bump = textured && DX9SM2_HAS(BumpMap);
	const int swapped = kind == DX9SM2_Palette || DX9SM2_HAS(SwapRB);
	const int alpha_test = DX9SM2_HAS(AlphaTest);
	const int prepass = params[2] > 0.f;
	/* decal and modulate have the texture's alpha, and decal its colour */
	const float color = textured && instr == 0 ? 0.f : 1.f;
	const float alpha = (textured && instr < 2) || !DX9SM2_HAS(UseAlpha) ? 0.f : 1.f;
	int shader = bump ? DX9SM2_Bump : kind;
	int i;

	dx9_sm2_set(c->color_mul, color * shadow, color * shadow, color * shadow, alpha);
	dx9_sm2_set(c->color_add, 1.f - color, 1.f - color, 1.f - color, 1.f - alpha);
	if (bump)
	{
		dx9_sm2_set(c->tex_red, swapped ? 0.f : quarter_turn * 15.f / 255.f, 0.f, swapped ? quarter_turn * 15.f / 255.f : 0.f, 0.f);
		dx9_sm2_set(c->tex_blue, swapped ? 15.f / 255.f : 0.f, 240.f / 255.f, swapped ? 0.f : 15.f / 255.f, 0.f);
	}
	else
	{
		dx9_sm2_set(c->tex_red, swapped ? 0.f : 1.f, 0.f, swapped ? 1.f : 0.f, 0.f);
		dx9_sm2_set(c->tex_blue, swapped ? 1.f : 0.f, 0.f, swapped ? 0.f : 1.f, 0.f);
	}
	dx9_sm2_set(c->shade, bump || (textured && DX9SM2_HAS(Offset)) ? shadow : 0.f, instr == 2 ? 1.f : -1.f,
			DX9SM2_HAS(IgnoreTexA) ? 0.f : 1.f, DX9SM2_HAS(IgnoreTexA) ? 1.f : 0.f);
	dx9_sm2_set(c->palette_row, 255.f / 1024.f, 0.f, 0.5f, params[1]);

	/* the fog: none, the vertices' in the offset alpha, or the table's */
	dx9_sm2_set(c->fog_keep, trilinear, trilinear, trilinear, trilinear);
	dx9_sm2_set(c->fog_color, 0.f, 0.f, 0.f, 0.f);
	if (fog == 3)
	{
		shader = DX9SM2_FogAlone;
		for (i = 0; i < 3; i++)
			c->fog_color[i] = frame[DX9SM2_FogColRam][i] * trilinear;
		c->fog_color[3] = trilinear / 255.f;
	}
	else if (fog == 0 || (fog == 1 && DX9SM2_HAS(Offset) && !DX9SM2_HAS(BumpMap)))
	{
		for (i = 0; i < 3; i++)
		{
			c->fog_keep[i] = trilinear * (255.f / 256.f);
			c->fog_color[i] = frame[fog == 0 ? DX9SM2_FogColRam : DX9SM2_FogColVert][i];
		}
		c->fog_color[3] = trilinear * (fog == 0 ? 1.f / 256.f : 255.f / 256.f);
		if (fog == 0)
			shader += DX9SM2_FOG_TABLE;
	}

	/* the alpha test's x and w, the depth prepass's y and z: see the shader */
	dx9_sm2_set(c->discard, alpha_test ? 1.f : 0.f, prepass ? 1.f : 0.f, prepass ? -params[2] : 1.f,
			alpha_test ? -frame[DX9SM2_FrameParams][0] : 1.f);
	dx9_sm2_set(c->written_alpha, alpha_test ? 0.f : 1.f, alpha_test ? 1.f : 0.f, 0.f, 0.f);
	for (i = 0; i < 4; i++)
	{
		/* (no limits: wider than any colour is) */
		c->clamp_min[i] = DX9SM2_HAS(ColorClamp) ? frame[DX9SM2_ClampMin][i] : -16.f;
		c->clamp_max[i] = DX9SM2_HAS(ColorClamp) ? frame[DX9SM2_ClampMax][i] : 16.f;
	}
	return alpha_test || prepass ? shader + DX9SM2_DISCARD : shader;
#undef DX9SM2_HAS
}

#endif
