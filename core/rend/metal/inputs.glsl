// What a polygon's fragment function reads of its vertices, in the place
// of the Vulkan renderer's own declarations (tri.frag, prepass.frag):
// tools/rend/kernels_air.sh puts it there. Made with
//   pp_Gouraud  0 flat, 1 smooth, 2 as the key's bit 15 says
//   AIR_RATE    0 one sample a pixel; with SSAA, 1 run at each sample, 2
//               once a pixel (rend/ssaa_rate.h)
//
// A pipeline state is made for each of these and each blend, so a polygon
// that is blended has a function for both ways to shade.

#if AIR_RATE == 1
#define AIR_AT sample
#elif AIR_RATE == 2
// (the pixel's centre where the polygon covers all of it, else a place that
// it does cover)
#define AIR_AT centroid
#else
#define AIR_AT
#endif

#if pp_Gouraud != 0
layout (location = 0) AIR_AT in vec4 in_vtx_base;
layout (location = 1) AIR_AT in vec4 in_vtx_offs;
#endif
#if pp_Gouraud != 1
layout (location = 3) flat in vec4 in_flat_base;
layout (location = 4) flat in vec4 in_flat_offs;
#endif
layout (location = 2) AIR_AT in vec2 in_vtx_uv;

#if pp_Gouraud == 0
#define vtx_base in_flat_base
#define vtx_offs in_flat_offs
#elif pp_Gouraud == 1
#define vtx_base in_vtx_base
#define vtx_offs in_vtx_offs
#else
#define vtx_base (((pushConstants.key >> 15) & 1) != 0 ? in_vtx_base : in_flat_base)
#define vtx_offs (((pushConstants.key >> 15) & 1) != 0 ? in_vtx_offs : in_flat_offs)
#endif
#define vtx_uv in_vtx_uv

// A polygon's texture. Metal's samplers have no bias of the level, which
// Vulkan's have: it is the shader's to add.
#if AIR_RATE != 2
#define air_texture(t, uv) texture(t, uv, pushConstants.lod_bias)
#else
layout (location = 5) in vec2 in_uv_centre;

// The level is that of the coordinates at the pixels' centres, as without
// SSAA: those at the places covered are not a pixel apart (tri.frag has
// what came of it). So a pixel that is covered whole is sampled at its
// centre with its neighbours' centres for derivatives, whatever they cover;
// one that is not, where it is covered, at the level worked out of them.
vec4 air_texture(sampler2D t, vec2 uv)
{
	vec4 whole = texture(t, in_uv_centre, pushConstants.lod_bias);
	vec2 dx = dFdx(in_uv_centre) * pushConstants.texture_size;
	vec2 dy = dFdy(in_uv_centre) * pushConstants.texture_size;
	if (uv == in_uv_centre)
		return whole;
	return textureLod(t, uv, 0.5 * log2(max(max(dot(dx, dx), dot(dy, dy)), 1.0e-20)) + pushConstants.lod_bias);
}
#endif
