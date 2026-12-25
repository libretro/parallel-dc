// The chip's write-out (rend/tile/pvr_scaler.h: the Y filter, then the
// packing to a framebuffer of 16 bits a pixel and its dither), as the core
// option reicast_pvr2_scaler asks: the compute renderer's own pass over its
// picture (pvr_compute.h's PVRC_K_YFILTER), which is in place there and a
// column at a time; here a pixel at a time, from the picture drawn to the
// one handed over. After pvr_resolve.h and pvr_scaler.h, whose functions
// do it: tools/rend/kernels_dksh.sh.

layout (binding = 0) uniform sampler2D picture;

// (the polygons' constants: dk_poly_constants)
layout (std140, binding = 2) uniform pushBlock
{
	vec4 size;	// the picture's
	float unused0, unused1;
	int flags;	// the frame's PVRC_F_FLAGS
} pushConstants;

layout (location = 0) out vec4 FragColor;

uint wo_load(int x, int y)
{
	uvec4 v = uvec4(texelFetch(picture, ivec2(x, y), 0) * 255.0 + 0.5);
	return v.x | (v.y << 8) | (v.z << 16) | (v.w << 24);
}

void main()
{
	uint flags = uint(pushConstants.flags);
	uint m = (flags >> 3) & 31u, ycoeff = flags >> 16, fbw = (flags >> 8) & 63u;
	int x = int(gl_FragCoord.x), y = int(gl_FragCoord.y), step = int(m);
	uint c = wo_load(x, y);
	if ((flags & 0x4000u) != 0u)	// PVRC_FF_YON
	{
		uint above = y >= step ? wo_load(x, y - step) : c;
		uint below = y + step < int(pushConstants.size.y) ? wo_load(x, y + step) : c;
		c = pvr_scaler_y(above, c, below, ycoeff);
	}
	// (gl_FragCoord is a pixel's middle: the quotient is never a hair under a
	// whole number, as dividing the integers, which the GPU does in floats, is)
	uvec2 chip = uvec2(gl_FragCoord.xy / float(m));
	c = pvr_fb_write(c, chip.x, chip.y, fbw);
	FragColor = vec4(float(c & 255u), float((c >> 8) & 255u), float((c >> 16) & 255u), float(c >> 24)) / 255.0;
}
