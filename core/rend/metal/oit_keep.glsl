// The end of a translucent polygon's fragment function: its colour, worked
// out by vulkan/shaders/tri.frag, goes in its pixel's list. After
// oit_lists.glsl; oitLeavesPixel() is made of vulkan/shaders/oit.frag's text
// (tools/rend/kernels_air.sh). The hardware has done the depth test
// (early_fragment_tests), against the opaque polygons' depth.
//
// A fragment that is dropped is not discarded: whether a function that goes
// on after that may still write to memory is not for this to rely on.
bool oitDropped = false;

void oitKeep(vec4 color)
{
	if (oitDropped || oitLeavesPixel(color))
		return;
	// (every fragment is counted, those that find no room too: rend/oit_bands.h)
	const uint idx = atomicAdd(PixelCounter.buffer_index, 1u);
	if (idx >= PixelCounter.capacity)
		return;
	PixelBuffer.pixels[idx].color = packColors(clamp(color, vec4(0.0), vec4(1.0)));
	PixelBuffer.pixels[idx].depth = gl_FragCoord.z;
#ifdef SSAA
	// (run at each sample: a fragment is of one of them)
	PixelBuffer.pixels[idx].seq_num = uint(pushConstants.pp_Number) | (1u << (uint(gl_SampleID) + COVERAGE_SHIFT));
#else
	PixelBuffer.pixels[idx].seq_num = uint(pushConstants.pp_Number);
#endif
	PixelBuffer.pixels[idx].next = atomicExchange(PixelHeads.heads[headIndex(ivec2(gl_FragCoord.xy))], idx);
}
