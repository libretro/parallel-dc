// The Direct3D 9 renderer's shaders, in shader model 3 and in shader model 2
// (DX9_SM: 3 or 2). tools/rend/kernels_dx9.sh makes dx9_dxbc.inc of them,
// which is all the core has: nothing compiles them when it runs.
//
// They do with a pixel what the Vulkan and OpenGL renderers' do, with these
// differences of Direct3D 9's:
//
// - There is no interpolation without the perspective. What the pixel
//   shaders take for the depth, 1/w, goes across the screen in a straight
//   line: the vertex shader hands over its inverse, which the perspective
//   interpolation brings to the inverse of the straight line's value.
// - A pixel's centre is where its coordinates are whole numbers, and not
//   half a pixel further on: the vertices are moved back by half a pixel.
// - The depth is the position's, as in the other renderers
//   (rend/depth_scale.h): the vertex goes out at z = S, a depth of S*z,
//   the guest's 1/w up to 1 at fZ_max; no pixel shader writes a depth, and
//   one function places the vertices of every shader. (Neither shader model
//   has precise: the same text in every shader is what there is.)
// - Vertex colours are read as D3DCOLOR, blue in the first byte: the
//   vertices have red there, and the vertex shader puts it back.
// - Flat shading is the device's (D3DRS_SHADEMODE), as is culling.
//
// Shader model 3's polygon shader branches on a polygon's flags. Shader
// model 2 has no branches and 64 instructions: there the flags are made
// constants of the arithmetic by the core (dx9_shaders.c, dx9_shade_sm2()),
// and what costs most, or costs the card its early depth test, is a shader
// of its own - the fog's table (pp_FogTable), the pixels discarded
// (pp_Discard), the bump mapping (pp_Bump).

#if defined(DX9_VS_MAIN) || defined(DX9_VS_MODVOL)
float4 normalScale : register(c0);
float4 normalOffset : register(c1);
float4 halfPixel : register(c2);
// 1/fZ_max, and the inverse of what the matrix scales z by (rend/depth_scale.h)
float4 depthScale : register(c3);

// A vertex's z is the guest's 1/w. It is made the clip space w's inverse,
// and x and y are multiplied by w, so that the division by it leaves them
// where they are and everything in between is interpolated with the
// perspective. The clip space z is S, so that the depth is S*z: the
// guest's 1/w, linear across the screen, as the chip has it.
float4 transformVertex(float3 pos, out float invW)
{
	float4 vpos = float4(pos * normalScale.xyz + normalOffset.xyz, 1.0);
	vpos.w = 1.0 / vpos.z;
	invW = vpos.w;
	vpos.xy = (vpos.xy + halfPixel.xy) * vpos.w;
	// (a z beyond fZ_max is at depth 1, not clipped)
	vpos.z = min(depthScale.x * depthScale.y, vpos.w);
	return vpos;
}
#endif

#ifdef DX9_VS_MAIN
struct VertexIn
{
	float3 pos : POSITION;
	float4 col : COLOR0;
	float4 spec : COLOR1;
	float2 uv : TEXCOORD0;
};

struct VertexOut
{
	float4 pos : POSITION;
	float4 col : COLOR0;
	float4 spec : COLOR1;
	float2 uv : TEXCOORD0;
	float invW : TEXCOORD1;
};

VertexOut main(in VertexIn vin)
{
	VertexOut vo;
	vo.pos = transformVertex(vin.pos, vo.invW);
	vo.col = vin.col.bgra;
	vo.spec = vin.spec.bgra;
	vo.uv = vin.uv;
	return vo;
}
#endif

#ifdef DX9_VS_MODVOL
struct VertexOut
{
	float4 pos : POSITION;
	float invW : TEXCOORD1;
};

VertexOut main(in float3 pos : POSITION)
{
	VertexOut vo;
#if DX9_SM == 2
	// (nowhere where the other shader model has it nowhere, and w with no
	// arithmetic of its own: a branch here is a blend of both sides)
	vo.pos = transformVertex(pos, vo.invW);
	vo.pos.xyz *= (pos.z >= 0.0) * (pos.z <= 3.4e37);
#else
	// (behind the eye, or as good as at an infinite distance: nowhere)
	if (pos.z < 0.0 || pos.z > 3.4e37)
	{
		vo.pos = float4(0.0, 0.0, 0.0, 1.0 / pos.z);
		vo.invW = vo.pos.w;
		return vo;
	}
	vo.pos = transformVertex(pos, vo.invW);
#endif
	return vo;
}
#endif

#ifdef DX9_VS_QUAD
float4 halfPixel : register(c2);

struct VertexIn
{
	float2 pos : POSITION;
	float2 uv : TEXCOORD0;
};

struct VertexOut
{
	float4 pos : POSITION;
	float2 uv : TEXCOORD0;
};

VertexOut main(in VertexIn vin)
{
	VertexOut vo;
	vo.pos = float4(vin.pos + halfPixel.xy, 0.0, 1.0);
	vo.uv = vin.uv;
	return vo;
}
#endif

#if (defined(DX9_PS_POLYGON) && DX9_SM == 3) || defined(DX9_PS_MODVOL)
float4 colorClampMin : register(c0);
float4 colorClampMax : register(c1);
float4 sp_FOG_COL_RAM : register(c2);
float4 sp_FOG_COL_VERT : register(c3);
// the alpha test's value, the fog density, the shadows' scale
float4 frameParams : register(c4);

sampler2D fog_table : register(s2);

// The fog coefficient for a depth, worked out the way the PowerVR2 does it.
// The depth times the fog density, between 1 and just under 256, is taken
// apart as a float: its exponent and the top four bits of its mantissa
// pick one of the 128 table entries, and the next eight bits of mantissa
// blend that entry with the following one. The blend is done in whole
// numbers out of 256 and so is the result, which is returned over 256.
float fog_mode2(float w)
{
	float z = min(max(w * frameParams.y, 1.0), 255.9999);
	float e = 0.0;
	if (z >= 16.0) { z *= 0.0625; e = 4.0; }
	if (z >= 4.0) { z *= 0.25; e += 2.0; }
	if (z >= 2.0) { z *= 0.5; e += 1.0; }
	float t = (z - 1.0) * 16.0;
	float i = floor(t);
	float blend = floor((t - i) * 256.0);
	float u = (e * 16.0 + i + 0.5) / 128.0;
	// The table is two rows: the entry's own value under 0.75, the next entry's under 0.25
	float next = floor(tex2Dlod(fog_table, float4(u, 0.25, 0.0, 0.0)).a * 255.0 + 0.5);
	float cur = floor(tex2Dlod(fog_table, float4(u, 0.75, 0.0, 0.0)).a * 255.0 + 0.5);
	return floor((next * blend + cur * (255.0 - blend)) / 256.0) / 256.0;
}

// (the depth is the position's, which the depth test took: none written here)
struct PSO
{
	float4 col : COLOR0;
};
#endif

#if defined(DX9_PS_POLYGON) && DX9_SM == 3
#define PI 3.1415926

float4 clipTest : register(c5);
// the trilinear pass's alpha, where in the palette's row the first colour
// is, the depth prepass's least alpha (0 for the colour: rend/sorter.h)
float4 polyParams : register(c6);

// What the other renderers make a shader for: flags, 0 or 1, in c8 to c11
// (as constants of their own: not every compiler places booleans where
// they are asked to go). Every pixel of a polygon branches the same way.
float4 flags[4] : register(c8);
#define pp_UseAlpha (flags[0].x > 0.5)
#define pp_IgnoreTexA (flags[0].y > 0.5)
#define pp_Offset (flags[0].z > 0.5)
#define pp_BumpMap (flags[0].w > 0.5)
#define pp_ColorClamp (flags[1].x > 0.5)
#define pp_TriLinear (flags[1].y > 0.5)
#define pp_ClipInside (flags[1].z > 0.5)
#define cp_AlphaTest (flags[1].w > 0.5)
#define pp_Shadowed (flags[2].x > 0.5)
#define pp_ShadInstr0 (flags[2].y > 0.5)
#define pp_ShadInstr1 (flags[2].z > 0.5)
#define pp_Fog0 (flags[2].w > 0.5)
#define pp_Fog1 (flags[3].x > 0.5)
#define pp_SwapRB (flags[3].y > 0.5)

sampler2D tex : register(s0);
sampler2D palette : register(s1);

#if pp_Palette == 1
float4 palettePixel(float2 coords)
{
	// polyParams.y is where the middle of the palette's first colour is in the row of 1024
	float2 c = float2(tex2D(tex, coords).a * (255.0 / 1024.0) + polyParams.y, 0.5);
	// (B G R A in the texture, the palette's R G B A bytes)
	return tex2Dlod(palette, float4(c, 0.0, 0.0)).bgra;
}
#endif

struct Pixel
{
	float4 col : COLOR0;
	float4 spec : COLOR1;
	float2 uv : TEXCOORD0;
	float invW : TEXCOORD1;
	float2 vpos : VPOS;
};

PSO main(in Pixel inpix)
{
	float w = 1.0 / inpix.invW;

	// Clip inside the box (a pixel's centre, as the other renderers have it)
	if (pp_ClipInside)
	{
		float2 p = inpix.vpos + 0.5;
		if (p.x >= clipTest.x && p.x <= clipTest.z && p.y >= clipTest.y && p.y <= clipTest.w)
			discard;
	}

	float4 color = inpix.col;
	if (!pp_UseAlpha)
		color.a = 1.0;
	float4 offset = inpix.spec;
	// A pixel inside a modifier volume: what the polygon is shaded with,
	// its base and offset colours, is scaled before the texture is
	// combined with them. The texture itself is not.
	if (pp_Shadowed)
	{
		color.rgb *= frameParams.z;
		offset.rgb *= frameParams.z;
	}
#if pp_Texture == 1
	{
	#if pp_Palette == 0
		float4 texcol = tex2D(tex, inpix.uv);
		if (pp_SwapRB)
			texcol = texcol.bgra;
	#else
		float4 texcol = palettePixel(inpix.uv);
	#endif
		if (pp_BumpMap)
		{
			float s = PI / 2.0 * (texcol.a * 15.0 * 16.0 + texcol.r * 15.0) / 255.0;
			float r = 2.0 * PI * (texcol.g * 15.0 * 16.0 + texcol.b * 15.0) / 255.0;
			texcol.a = clamp(offset.a + offset.r * sin(s) + offset.g * cos(s) * cos(r - 2.0 * PI * offset.b), 0.0, 1.0);
			texcol.rgb = float3(1.0, 1.0, 1.0);
		}
		else
		{
			if (pp_IgnoreTexA)
				texcol.a = 1.0;
		}
		if (pp_ShadInstr1)
		{
			if (pp_ShadInstr0)
				color *= texcol;
			else
				color.rgb = lerp(color.rgb, texcol.rgb, texcol.a);
		}
		else
		{
			if (pp_ShadInstr0)
			{
				color.rgb *= texcol.rgb;
				color.a = texcol.a;
			}
			else
				color = texcol;
		}
		if (pp_Offset)
		{
			if (!pp_BumpMap)
				color.rgb += offset.rgb;
		}
	}
#endif

	if (pp_ColorClamp)
		color = clamp(color, colorClampMin, colorClampMax);

	if (pp_Fog1)
	{
		// Look-up table mode 2: the fog colour takes the place of the
		// pixel's colour and the fog coefficient the place of its alpha,
		// after the texture has been combined in.
		if (pp_Fog0)
			color = float4(sp_FOG_COL_RAM.rgb, fog_mode2(w) * (256.0 / 255.0));
	}
	else
	{
		if (pp_Fog0)
		{
			if (pp_Offset)
			{
				if (!pp_BumpMap)
				{
					float fog = offset.a * (255.0 / 256.0);
					color.rgb = color.rgb * (255.0 / 256.0 - fog) + sp_FOG_COL_VERT.rgb * fog;
				}
			}
		}
		else
		{
			float fog = fog_mode2(w);
			color.rgb = color.rgb * (255.0 / 256.0 - fog) + sp_FOG_COL_RAM.rgb * fog;
		}
	}

	if (pp_TriLinear)
		color *= polyParams.x;

	// Punch-through polygons are tested on the alpha of the finished colour,
	// after the texture and the vertex colours are combined and clamped.
	if (cp_AlphaTest)
	{
		if (frameParams.x > color.a)
			discard;
		color.a = 1.0;
	}
	// The depth prepass of sorted translucent polygons: the pixels that
	// hide what is behind them
	if (color.a < polyParams.z)
		discard;

	PSO pso;
	pso.col = color;
	return pso;
}
#endif

#if defined(DX9_PS_POLYGON) && DX9_SM == 2
// The polygon's flags as numbers: a dx9_sm2_constants (dx9_shaders.c). An
// instruction reads one constant register: what one multiplies by and what
// it adds are in the same, in the orders a swizzle of this shader model can
// have (xyzw and wzyx).
float4 colorMul : register(c12);
float4 colorAdd : register(c13);
// red's and blue's places in the texture; of a bump map, what its channels
// have of the first angle (red's: alpha's is the same in any order) and of
// the second
float4 texRed : register(c14);
float4 texBlue : register(c15);
// what the offset colour is times, whether the shading is decal alpha (1 or
// -1), the texture's alpha times z plus w
float4 shade : register(c16);
// 255/1024, 0, 1/2, where in the palette's row the first colour is
float4 paletteRow : register(c17);
// the fog: what is left of the pixel without any, its colour, and what the
// coefficient is times
float4 fogKeep : register(c18);
float4 fogColor : register(c19);
// the alpha times this, plus this backwards: none under 0 is drawn (the
// alpha test in x, the depth prepass in y; z and w never are)
float4 discardParams : register(c20);
// what is written: the alpha times x plus y
float4 writtenAlpha : register(c21);
float4 clampMin : register(c22);
float4 clampMax : register(c23);

sampler2D tex : register(s0);
sampler2D palette : register(s1);
sampler2D fog_table : register(s2);

#define HALF_PI 1.5707963

#if pp_Fog != 0
// the fog density, 0, 0, 1; and the steps' numbers
float4 fogRange : register(c24);
float4 fogStep16 : register(c25);	// 1/16, 1, 64, 0
float4 fogStep4 : register(c26);	// 1/4, 1, 32, 0
float4 fogStep2 : register(c27);	// 1/2, 1, 16, 0
float4 fogEntry : register(c28);	// 16, 1, 1/2, -16
float4 fogRow : register(c29);		// 1/128, 0, 1/2, 0
float4 fogBlend : register(c30);	// 255/256, -255/256, 255 * 255/256, 0

// Shader model 3's fog_mode2(), to the same number (times 256) in half the
// instructions. The second number is 16 times the exponent. The table has
// the next entry and the entry in red and green, and 1 in blue (dx9_renderer.c,
// check_fog_texture()): one look up, and one product blends the two. Their
// rounding is left to the last line: the sum is a whole number over 256, and
// half of one more puts it well clear of the next.
float fogCoefficient(float invW)
{
	// (the most under 256 there is in the 24 bit floats some of these cards have)
	float2 z = min(max(fogRange.xy / invW, fogRange.wz), float2(255.998046875, 1.0));
	z = z.x >= 16.0 ? z * fogStep16.xy + fogStep16.wz : z;
	z = z.x >= 4.0 ? z * fogStep4.xy + fogStep4.wz : z;
	z = z.x >= 2.0 ? z * fogStep2.xy + fogStep2.wz : z;
	z = z * fogEntry.xy + fogEntry.wz;
	float part = frac(z.x);
	float2 entry = (z.x - part + z.y) * fogRow.xy + fogRow.wz;
	float blend = part * 256.0;
	blend -= frac(blend);
	float sum = dot(tex2D(fog_table, entry).rgb, float3(blend * fogBlend.xy + fogBlend.wz, 1.0 / 512.0));
	return sum - frac(sum);
}
#endif

struct Pixel
{
	float4 col : COLOR0;
	float4 spec : COLOR1;
	float2 uv : TEXCOORD0;
	float invW : TEXCOORD1;
};

float4 main(in Pixel inpix) : COLOR0
{
#if pp_Fog == 2
	// Look-up table mode 2: the fog's colour and coefficient are the pixel
	float4 color = float4(fogColor.rgb, fogCoefficient(inpix.invW) * fogColor.w);
#else
	float4 color = inpix.col * colorMul + colorAdd;

#if pp_Bump == 1
	// The bump map's two angles, 0 to 255 quarters of a turn and turns, and
	// the sines of three angles between -90 and 90 degrees at once: of the
	// first, of what it lacks to 90 (its cosine), and of the one with the
	// second's cosine. (sincos takes 8 instructions each.)
	float4 texcol = tex2D(tex, inpix.uv);
	float3 offset = inpix.spec.rgb * shade.x;
	float turn = frac(dot(texcol.rgb, texBlue.rgb) - offset.b);
	float quarter = texcol.a * (HALF_PI * 240.0 / 255.0) + dot(texcol.rgb, texRed.rgb);
	float3 angle = float3(quarter, HALF_PI - quarter, abs(turn - 0.5) * (4.0 * HALF_PI) - HALF_PI);
	float3 square = angle * angle;
	float3 sine = (((square * 2.6083e-6 - 1.980954e-4) * square + 8.3330255e-3) * square - 0.16666657) * square * angle + angle;
	float bump = saturate(sine.y * sine.z * offset.g + sine.x * offset.r + inpix.spec.a);
	color = shade.y >= 0.0 ? float4(lerp(color.rgb, 1.0, bump), color.a) : float4(color.rgb, color.a * bump);
#elif pp_Texture == 1
	float4 texcol = tex2D(tex, inpix.uv);
	#if pp_Palette == 1
	texcol = tex2D(palette, texcol.a * paletteRow.xy + paletteRow.wz);
	#endif
	texcol = float4(dot(texcol.rgb, texRed.rgb), texcol.g, dot(texcol.rgb, texBlue.rgb), texcol.a * shade.z + shade.w);
	color = shade.y >= 0.0 ? float4(lerp(color.rgb, texcol.rgb, texcol.a), color.a) : color * texcol;
	color.rgb += inpix.spec.rgb * shade.x;
#endif
	color = min(max(color, clampMin), clampMax);

#if pp_Fog == 1
	float fog = fogCoefficient(inpix.invW) * fogColor.w;
#else
	float fog = inpix.spec.a * fogColor.w;
#endif
	float3 toFog = fogColor.rgb - color.rgb;
	color *= fogKeep;
	color.rgb += toFog * fog;
#endif

#if pp_Discard == 1
	clip(color.a * discardParams + discardParams.wzyx);
	color.a = color.a * writtenAlpha.x + writtenAlpha.y;
#endif
	return color;
}
#endif

#ifdef DX9_PS_MODVOL
// The colour is only ever written by the pass that darkens what is left
// in the volumes: by what the shadows take away
PSO main(in float invW : TEXCOORD1)
{
	PSO pso;
	pso.col = float4(0.0, 0.0, 0.0, 1.0 - frameParams.z);
	return pso;
}
#endif

#ifdef DX9_PS_QUAD
sampler2D tex : register(s0);
float4 quadColor : register(c7);
// (the polygons' flag pp_SwapRB)
float4 flags3 : register(c11);

float4 main(in float2 uv : TEXCOORD0) : COLOR0
{
	float4 c = tex2D(tex, uv);
	if (flags3.y > 0.5)
		c = c.bgra;
	return c * quadColor;
}
#endif
