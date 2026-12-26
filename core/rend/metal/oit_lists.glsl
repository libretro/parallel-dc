// The per-pixel renderer's lists of translucent fragments, as the Metal
// renderer has them: in the place of what vulkan/shaders/oit_header.glsl
// declares before its blend instructions (tools/rend/kernels_air.sh puts it
// there, and the rest of that file after it).
//
// The fragments are in one buffer, and each pixel's first is in another, by
// the rows: Metal 1.2 has atomics on buffers and none on textures. A buffer
// is a fragment function's 2 + binding (tools/rend/gen_air.py).

struct Pixel {
	uint color;
	float depth;
	uint seq_num;
	uint next;
};
#define EOL 0xFFFFFFFFu
layout (set = 3, binding = 0, std430) coherent restrict buffer PixelBuffer_ {
	Pixel pixels[];
} PixelBuffer;
layout (set = 3, binding = 1, std430) coherent restrict buffer PixelCounter_ {
	uint buffer_index;
	uint capacity;	// fragments there is room for
	uint width;		// pixels in a row of the heads
} PixelCounter;
layout (set = 3, binding = 2, std430) coherent restrict buffer PixelHeads_ {
	uint heads[];
} PixelHeads;

uint headIndex(ivec2 coords)
{
	return uint(coords.y) * PixelCounter.width + uint(coords.x);
}
#define imageLoad(image, coords) uvec4(PixelHeads.heads[headIndex(coords)])
#define imageStore(image, coords, value) PixelHeads.heads[headIndex(coords)] = (value).x

Pixel loadPixel(uint i)
{
	return PixelBuffer.pixels[i];
}
uint pixelAtomicOr(uint i, uint v)
{
	return atomicOr(PixelBuffer.pixels[i].seq_num, v);
}
uint pixelAtomicXor(uint i, uint v)
{
	return atomicXor(PixelBuffer.pixels[i].seq_num, v);
}
uint pixelAtomicAnd(uint i, uint v)
{
	return atomicAnd(PixelBuffer.pixels[i].seq_num, v);
}
void storeSeqNum(uint i, uint v)
{
	PixelBuffer.pixels[i].seq_num = v;
}

