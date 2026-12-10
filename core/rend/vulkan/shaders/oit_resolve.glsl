// The per-pixel renderer's lists put together: a pixel's fragments sorted
// and blended. After oit_header.glsl, before oit_final.frag (the last
// subpass's) and oit.frag's layer pass, which have the same text of it.
/* A pixel's fragments sorted, at most. With SSAA a translucent fragment
 * is kept once a pixel with the samples it covers, so where a polygon's
 * triangles share an edge that crosses the pixel, each of them has one
 * there: small triangles - a character's - give a pixel two or three for
 * each layer, and the layers kept are three times as many. */
#ifdef SSAA
#define MAX_PIXELS_PER_FRAGMENT 96
#else
#define MAX_PIXELS_PER_FRAGMENT 32
#endif

#ifdef SSAA
layout (input_attachment_index = 0, set = 2, binding = 0) uniform subpassInputMS tex;
#else
layout (input_attachment_index = 0, set = 2, binding = 0) uniform subpassInput tex;
#endif

/* A pixel's fragments, sorted back to front: what blending needs of each,
 * read from the list once. Sorting moves these, and never reads the list
 * again. */
float frag_depth[MAX_PIXELS_PER_FRAGMENT];
uint frag_seq[MAX_PIXELS_PER_FRAGMENT];
uint frag_color[MAX_PIXELS_PER_FRAGMENT];

/* From the list that starts at @idx; the layer's pass (oit.frag) has its
 * own fragment in the arrays first, as the list's head would be */
#ifdef OIT_LAYER
int frag_seeded = 0;
#define FRAG_SEEDED frag_seeded
#else
#define FRAG_SEEDED 0
#endif
int fillAndSortFragmentArray(uint idx)
{
	int count = FRAG_SEEDED;
	for (; idx != EOL && count < MAX_PIXELS_PER_FRAGMENT; count++)
	{
		const Pixel p = loadPixel(idx);
		const uint poly = getPolyNumber(p);
		/* Insertion sort, farthest first; the same depth by polygon number */
		int j = count - 1;
		while (j >= 0)
		{
			if (!(frag_depth[j] > p.depth
					|| (frag_depth[j] == p.depth && (frag_seq[j] & POLY_NUMBER_MASK) > poly)))
				break;
			frag_depth[j + 1] = frag_depth[j];
			frag_seq[j + 1] = frag_seq[j];
			frag_color[j + 1] = frag_color[j];
			j--;
		}
		frag_depth[j + 1] = p.depth;
		frag_seq[j + 1] = p.seq_num;
		frag_color[j + 1] = p.color;
		idx = p.next;
	}
	return count;
}

/* Blend fragments back-to-front: the @num_frag sorted ones onto @finalColor;
 * with SSAA, those of a sample, @sampleBit */
vec4 blendFragments(int num_frag, vec4 finalColor, uint sampleBit)
{
	vec4 secondaryBuffer = vec4(0.0); // Secondary accumulation buffer

	for (int i = 0; i < num_frag; i++)
	{
		Pixel pixel;
		pixel.color = frag_color[i];
		pixel.seq_num = frag_seq[i];
#ifdef SSAA
		if ((getCoverage(pixel) & sampleBit) == 0u)
			continue;
#endif
		const PolyParam pp = TrPolyParam.tr_poly_params[getPolyNumber(pixel)];
		bool area1 = false;
		bool shadowed = false;
		if (isShadowed(pixel))
		{
			if (isTwoVolumes(pp))
				area1 = true;
			else
				shadowed = true;
		}
		vec4 srcColor;
		if (getSrcSelect(pp, area1))
			srcColor = secondaryBuffer;
		else
		{
			srcColor = unpackColors(pixel.color);
			if (shadowed)
				srcColor.rgb *= uniformBuffer.shade_scale_factor;
		}
		vec4 dstColor = getDstSelect(pp, area1) ? secondaryBuffer : finalColor;
		vec4 srcCoef;
		vec4 dstCoef;

		int srcBlend = getSrcBlendFunc(pp, area1);
		switch (srcBlend)
		{
			case ZERO:
				srcCoef = vec4(0.0);
				break;
			case ONE:
				srcCoef = vec4(1.0);
				break;
			case OTHER_COLOR:
				// the colour of what it is blended onto - which, when that is the second accumulation buffer, is that buffer's
				srcCoef = dstColor;
				break;
			case INVERSE_OTHER_COLOR:
				srcCoef = vec4(1.0) - dstColor;
				break;
			case SRC_ALPHA:
				srcCoef = vec4(srcColor.a);
				break;
			case INVERSE_SRC_ALPHA:
				srcCoef = vec4(1.0 - srcColor.a);
				break;
			case DST_ALPHA:
				srcCoef = vec4(dstColor.a);
				break;
			case INVERSE_DST_ALPHA:
				srcCoef = vec4(1.0 - dstColor.a);
				break;
		}
		int dstBlend = getDstBlendFunc(pp, area1);
		switch (dstBlend)
		{
			case ZERO:
				dstCoef = vec4(0.0);
				break;
			case ONE:
				dstCoef = vec4(1.0);
				break;
			case OTHER_COLOR:
				dstCoef = srcColor;
				break;
			case INVERSE_OTHER_COLOR:
				dstCoef = vec4(1.0) - srcColor;
				break;
			case SRC_ALPHA:
				dstCoef = vec4(srcColor.a);
				break;
			case INVERSE_SRC_ALPHA:
				dstCoef = vec4(1.0 - srcColor.a);
				break;
			case DST_ALPHA:
				dstCoef = vec4(dstColor.a);
				break;
			case INVERSE_DST_ALPHA:
				dstCoef = vec4(1.0 - dstColor.a);
				break;
		}
		const vec4 result = clamp(dstColor * dstCoef + srcColor * srcCoef, 0.0, 1.0);
		if (getDstSelect(pp, area1))
			secondaryBuffer = result;
		else
			finalColor = result;
	}

	return finalColor;

}
