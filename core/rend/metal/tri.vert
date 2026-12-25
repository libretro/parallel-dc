// The Metal renderer's polygons, after vulkan/shaders/position.glsl: what
// vulkan/shaders/tri.vert is, with its colours handed over both ways, as
// one fragment function serves flat and smooth polygons (inputs.glsl), and
// the texture's coordinates twice, as SSAA wants them at two places.

layout (location = 0) in vec4 in_pos;
layout (location = 1) in uvec4 in_base;
layout (location = 2) in uvec4 in_offs;
layout (location = 3) in vec2 in_uv;

layout (location = 0) out vec4 vtx_base;
layout (location = 1) out vec4 vtx_offs;
layout (location = 2) out vec2 vtx_uv;
layout (location = 3) flat out vec4 vtx_flat_base;
layout (location = 4) flat out vec4 vtx_flat_offs;
layout (location = 5) out vec2 vtx_uv_centre;

void main()
{
	vtx_base = vec4(in_base) / 255.0;
	vtx_offs = vec4(in_offs) / 255.0;
	vtx_flat_base = vtx_base;
	vtx_flat_offs = vtx_offs;
	vtx_uv = in_uv;
	vtx_uv_centre = in_uv;
	gl_Position = pvr_position(in_pos);
}
