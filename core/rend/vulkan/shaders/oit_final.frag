// The per-pixel renderer's last subpass (oit_shaders.cpp), after oit_header.glsl and oit_resolve.glsl;
// with SSAA and SSAA_PER_SAMPLE defined, of a render pass that is not the last;
// with OIT_REST, of the pixels a layer (oit.frag) has not put together
#ifdef OIT_REST
/* (the stencil test before the shader: a layer's pixel is not read here at all) */
layout (early_fragment_tests) in;
#endif
layout (location = 0) out vec4 FragColor;

#if defined(SSAA) && !defined(SSAA_PER_SAMPLE)
/* SSAA's last subpass: the list sorted once, put together at each sample,
 * and the samples resolved by the shared rule (rend/tile/pvr_resolve.h):
 * each as the unorm8 the attachment holds, (sum + N/2) / N per channel.
 * With SSAA_SUMS (the HDR output's), the channel sums stored as well, for
 * the encode to have the exact average (hdr_encode.frag) */
#ifdef SSAA_SUMS
layout (set = 3, binding = 3, rgba16ui) uniform writeonly restrict uimage2D sums;
#endif
void main(void)
{
	ivec2 coords = ivec2(gl_FragCoord.xy);
	int num_frag = fillAndSortFragmentArray(imageLoad(abufferPointerImg, coords).x);
	uint rb = 0u;
	uint ga = 0u;
	for (int s = 0; s < SSAA_SAMPLES; s++)
	{
		uint c = packUnorm4x8(blendFragments(num_frag, subpassLoad(tex, s), 1u << s));
		rb += pvr_resolve_rb(c);
		ga += pvr_resolve_ga(c);
	}
	FragColor = unpackUnorm4x8(pvr_resolve_join(rb, ga, SSAA_LOG2N));
#ifdef SSAA_SUMS
	/* (scaled to 16 samples: hdr_encode_vk.h's HDR_VK_SUMS_LOG2) */
	rb <<= 4u - SSAA_LOG2N;
	ga <<= 4u - SSAA_LOG2N;
	imageStore(sums, coords, uvec4(rb & 0xffffu, ga & 0xffffu, rb >> 16, ga >> 16));
#endif
}
#elif defined(SSAA)
/* ...and of a render pass that is not the last: each sample put together
 * into the samples the next one draws over */
void main(void)
{
	ivec2 coords = ivec2(gl_FragCoord.xy);
	FragColor = blendFragments(fillAndSortFragmentArray(imageLoad(abufferPointerImg, coords).x), subpassLoad(tex, gl_SampleID), 1u << gl_SampleID);
}
#else
void main(void)
{
	ivec2 coords = ivec2(gl_FragCoord.xy);
	const uint head = imageLoad(abufferPointerImg, coords).x;
	const int num_frag = fillAndSortFragmentArray(head);
	/* The list emptied for the next render pass here, where it is read:
	 * nothing after this reads it (in place of a pass of oit_clear.frag) */
	if (head != EOL)
		imageStore(abufferPointerImg, coords, uvec4(EOL));
	FragColor = blendFragments(num_frag, subpassLoad(tex), 1u);
}
#endif
