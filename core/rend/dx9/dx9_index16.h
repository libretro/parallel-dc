/* Draws on a card whose indexes are 16 bits, or that takes fewer triangles
 * a draw than there are: as much of one at a time as the card takes
 * (dx9_renderer.c, draw_parts(); tools/rend/dx9_bytecode_test.c).
 *
 * The frame's indexes are in the index buffer twice, one copy after the
 * other: each less a multiple of 65536, and each less that plus 32768. What
 * reaches less than 32768 vertices from its lowest to its highest is whole in
 * one copy or the other, drawn from the multiple as the first vertex - and a
 * polygon's vertices are one after another, so that few draws need two. */
#ifndef DX9_INDEX16_H
#define DX9_INDEX16_H

#include <retro_inline.h>

typedef struct dx9_index_part
{
	unsigned base;		/* the first vertex, which the indexes count from */
	int second;			/* in the second copy */
	unsigned low, high;	/* the vertices, from the base */
	unsigned count;		/* indexes to draw: under 3, nothing */
	unsigned next;		/* ...and where the next part starts */
} dx9_index_part;

/* (as the card reads them back) */
static INLINE void dx9_index16_copy(unsigned short *to, const unsigned *indexes, unsigned count, int second)
{
	const unsigned less = second ? 0x8000 : 0;
	unsigned i;
	for (i = 0; i < count; i++)
		to[i] = (unsigned short)(indexes[i] - less);
}

/* The first part of the @count @indexes of a list or a @strip, of
 * @triangles at most (two or more) */
static INLINE void dx9_index_part_of(const unsigned *indexes, unsigned count, int strip, unsigned triangles,
		dx9_index_part *part)
{
	unsigned most, low = 0xffffffffu, high = 0, n;
	if (strip)
		most = triangles > 0xffffffffu - 2 ? 0xffffffffu : triangles + 2;
	else
		most = triangles > 0xffffffffu / 3 ? 0xffffffffu : triangles * 3;
	if (most > count)
		most = count;
	for (n = 0; n < most; n++)
	{
		const unsigned l = indexes[n] < low ? indexes[n] : low;
		const unsigned h = indexes[n] > high ? indexes[n] : high;
		if (h - l >= 0x8000)
			break;
		low = l;
		high = h;
	}
	if (!strip)
		part->next = n -= n % 3;
	else if (n == count)
		part->next = n;
	else
	{
		/* (the next part's first triangle faces the way this one's does: an even number of them on) */
		if (n > 3)
			n &= ~1u;
		part->next = n > 3 ? n - 2 : 2;
	}
	part->count = n;
	/* (a triangle whose own vertices are so far apart is left out: the lists have none) */
	if (part->next == 0)
		part->next = 3;
	part->second = ((low ^ high) & ~0xffffu) != 0;
	part->base = low - ((low - (part->second ? 0x8000 : 0)) & 0xffff);
	part->low = low - part->base;
	part->high = high - part->base;
}

#endif
