/* See mtl_oit.h.
 *
 * Three buffers that only the GPU has - the fragments, each pixel's first
 * one, and the count of them with what the shaders need to know - and one it
 * writes the counts to, a part for each command buffer there can be out:
 * what a part holds is read when its turn comes round again, by when those
 * commands are done. */
#include <string.h>
#include "mtl_oit.h"
#include "types.h"
#include "hw/pvr/Renderer_if.h"
#include "hw/pvr/ta_ctx.h"
#include "hw/pvr/ta_words.h"
#include "rend/oit_bands.h"
#include "rend/oit_size.h"

#define PPW(w, f) TAW_GET(w, f)

/* where the shaders have them (tools/rend/gen_air.py: 2 + the binding) */
#define BUFFER_FRAGMENTS 2
#define BUFFER_COUNTER 3
#define BUFFER_HEADS 4
#define BUFFER_POLYS 5

/* a render's counts: each band's passes */
#define COUNTS (OIT_BANDS_MAX * 4)
/* (as PixelCounter_ in metal/oit_lists.glsl) */
#define COUNTER_BYTES (3 * sizeof(u32))
/* pixels a render to a texture has lists for at the least: 1024 x 1024 as the
 * console draws it, and up to twice that a side */
#define RTT_PIXELS (1024u * 1024)

static struct
{
	void *fragments, *counter, *heads, *counts;
	u8 *counts_cpu;
	u32 capacity;			/* fragments there is room for */
	u32 pixels;				/* and pixels */
	bool heads_new;			/* they hold nothing that means anything */
	u32 slot, written[MTLC_FLIGHTS];
	oit_bands_t bands;
	mtl_span polys, start;	/* this render's polygons' words, and what its counts start as */
	/* counted, and said when it goes */
	u32 renders, most_bands;
	u64 kept;
} oit;

/* (smaller in a build for tools/metal/mtl_small.sh) */
#ifndef MTL_OIT_MOST
#define MTL_OIT_MOST ((u64)256 << 20)
#endif

typedef char mtl_oit_slots_are_flights[MTLC_FLIGHTS == OIT_BANDS_SLOTS ? 1 : -1];

void mtl_oit_term(void)
{
	if (oit.renders != 0)
		NOTICE_LOG(RENDERER, "Metal per-pixel renderer: %u renders with lists, %llu fragments kept in those counted, %u bands at most\n",
				oit.renders, (unsigned long long)oit.kept, oit.most_bands);
	mtlc_release(&oit.fragments);
	mtlc_release(&oit.counter);
	mtlc_release(&oit.heads);
	mtlc_release(&oit.counts);
	memset(&oit, 0, sizeof(oit));
}

bool mtl_oit_make(u32 width, u32 height, u32 samples, u32 rtt_scale)
{
	const u32 scale = rtt_scale < 1 ? 1 : rtt_scale > 2 ? 2 : rtt_scale;
	const u32 rtt = RTT_PIXELS * scale * scale;
	const u32 pixels = width * height > rtt ? width * height : rtt;
	/* (of most of what is translucent, a pixel's samples have it all or none) */
	const u64 bytes = oit_buffer_bytes(width, height * (samples > 2 ? samples / 2 : 1), vram_budget_available_kib(&mtlc.vram_budget), MTL_OIT_MOST);
	const u32 capacity = (u32)(bytes / OIT_FRAGMENT_BYTES);
	if (oit.fragments != NULL && oit.capacity == capacity && oit.pixels == pixels)
		return true;
	mtl_oit_term();
	oit.fragments = mtlc_buffer_private((size_t)bytes);
	oit.counter = mtlc_buffer_private(COUNTER_BYTES);
	oit.heads = mtlc_buffer_private((size_t)pixels * sizeof(u32));
	oit.counts = mtlc_buffer_new(MTLC_FLIGHTS * COUNTS * sizeof(u32), &oit.counts_cpu);
	if (oit.fragments == NULL || oit.counter == NULL || oit.heads == NULL || oit.counts == NULL)
	{
		mtl_oit_term();
		return false;
	}
	oit.capacity = capacity;
	oit.pixels = pixels;
	oit.heads_new = true;
	oit_bands_init(&oit.bands);
	NOTICE_LOG(RENDERER, "Metal per-pixel renderer: room for %u fragments, %u MB\n", capacity, (u32)(bytes >> 20));
	return true;
}

bool mtl_oit_has_room(u32 width, u32 height)
{
	return oit.fragments != NULL && (u64)width * height <= oit.pixels;
}

u32 mtl_oit_begin(bool rtt, u32 width, u32 height, u32 passes)
{
	const PolyParam *pp = TA_LIST_HEAD(pvrrc.global_param_tr, PolyParam);
	const u32 polys = (u32)TA_LIST_USED(pvrrc.global_param_tr, PolyParam);
	const u32 slot = mtlc_flight_slot();
	u32 i, bands, *words;
	oit.polys = mtlc_ring_take((polys != 0 ? polys : 1) * 2 * sizeof(u32));
	oit.start = mtlc_ring_take(COUNTER_BYTES);
	if (oit.polys.cpu == NULL || oit.start.cpu == NULL)
		return 0;
	words = (u32 *)(void *)oit.polys.cpu;
	words[0] = words[1] = 0;
	/* (as metal/oit_lists.glsl's getters read them: vulkan/shaders/oit_header.glsl) */
	for (i = 0; i < polys; i++, pp++)
	{
		*words++ = (pp->tsp & 0xffff00c0) | ((pp->isp >> 16) & 0xe400) | PPW(pp->pcw, PCW_Shadow);
		*words++ = pp->tsp1;
	}
	words = (u32 *)(void *)oit.start.cpu;
	words[0] = 0;
	words[1] = oit.capacity;
	words[2] = width;
	/* what the commands this slot had last counted; they are done */
	if (oit.written[slot] != 0)
	{
		const u32 *count = (const u32 *)(const void *)oit.counts_cpu + slot * COUNTS;
		for (i = 0; i < oit.written[slot]; i++)
			oit.kept += count[i];
		oit_bands_count(&oit.bands, slot, count, oit.written[slot], oit.capacity);
	}
	oit.written[slot] = 0;
	oit.slot = slot;
	bands = oit_bands_begin(&oit.bands, slot, rtt, height, passes);
	oit.renders++;
	if (bands > oit.most_bands)
		oit.most_bands = bands;
	return bands;
}

u32 mtl_oit_band_top(u32 band)
{
	return oit_bands_top(&oit.bands, oit.slot, band);
}

void mtl_oit_reset(void)
{
	if (oit.heads_new)
	{
		/* No pixel has a fragment. The pass that puts the pixels together
		 * leaves it so for the next. */
		mtlc_fill_buffer(oit.heads, 0, (size_t)oit.pixels * sizeof(u32), 0xff);
		oit.heads_new = false;
	}
	mtlc_copy_buffer(oit.start.buffer, oit.start.offset, oit.counter, 0, COUNTER_BYTES);
}

void mtl_oit_empty(void)
{
	oit.heads_new = true;
}

void mtl_oit_count(void)
{
	if (oit.written[oit.slot] < COUNTS)
		mtlc_copy_buffer(oit.counter, 0, oit.counts, (oit.slot * COUNTS + oit.written[oit.slot]++) * sizeof(u32), sizeof(u32));
}

void mtl_oit_bind(void)
{
	mtl_span span;
	memset(&span, 0, sizeof(span));
	span.buffer = oit.fragments;
	mtlc_set_fragment_buffer(BUFFER_FRAGMENTS, &span);
	span.buffer = oit.counter;
	mtlc_set_fragment_buffer(BUFFER_COUNTER, &span);
	span.buffer = oit.heads;
	mtlc_set_fragment_buffer(BUFFER_HEADS, &span);
	mtlc_set_fragment_buffer(BUFFER_POLYS, &oit.polys);
}
