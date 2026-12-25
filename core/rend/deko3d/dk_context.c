/* See dk_context.h. deko3d's release library ends the process on any
 * error it meets, and has no other way to report one: so memory is this
 * file's own allocation, handed over, and room in the commands' memory is
 * made sure of before anything is recorded. */
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include "dk_context.h"
#include "lr_contexts.h"
#include "rend/TexCache.h"
#include "hw/pvr/Renderer_if.h"
#ifdef __SWITCH2__
#include "dk_dksh2.inc"
#else
#include "dk_dksh.inc"
#endif

struct dkc_context dkc;

#define DKC_ALIGN(v, a) (((v) + ((a) - 1)) & ~((a) - 1))

/* The commands' sizes, in bytes: what deko3d asks its list for each
 * (0.5.0's w.reserve()) */
#define WORDS(n) ((n) * 4u)
#define COST_SHADERS	WORDS(64)
#define COST_TEXTURE	WORDS(4)
#define COST_SCISSOR	WORDS(3)
#define COST_VTX_STATE	WORDS(33 + 19)
#define COST_VTX_BUFFER	WORDS(5)
#define COST_RASTERIZER	WORDS(15)
#define COST_COLOR		WORDS(5)
#define COST_WRITE		WORDS(2)
#define COST_BLEND		WORDS(7)
#define COST_BLEND_CONST	WORDS(5)
#define COST_DEPTH		WORDS(3)
#define COST_STENCIL	WORDS(6)
#define COST_BARRIER	WORDS(12)
#define COST_COPY		WORDS(28)
#define COST_CLEAR		WORDS(13)
#define COST_TARGET		WORDS(2 + 9 + 7 + 26 + 4)
#define COST_VIEWPORT	WORDS(12)
#define COST_DRAW		WORDS(8)
#define COST_PUSH(bytes)	(WORDS(7) + (bytes))
#define COST_FRAME		WORDS(8 + 8 + 3 * 5 + 2 + 4)
/* A draw with everything it can have changed, and the barrier before it */
#define DRAW_ROOM 1024u
/* (what a list keeps back for the barrier that ends it) */
#define COMMAND_MARGIN 256u

/* A frame's commands: some 100 bytes a polygon that changes little,
 * so ten thousand of them and more. A frame with more waits for its own
 * first part (dkc_finish()). */
#ifndef DKC_COMMAND_BYTES	/* (smaller in a build for tools/deko3d/dk_small.sh) */
#define DKC_COMMAND_BYTES (2u << 20)
#endif
#define COMMAND_BYTES DKC_COMMAND_BYTES
#define QUAD_BYTES (4u * 5u * (u32)sizeof(float))
#define QUADS 256u
#ifndef DKC_IMAGE_DESCRIPTORS
#define DKC_IMAGE_DESCRIPTORS 16384u
#endif
#define IMAGE_DESCRIPTORS DKC_IMAGE_DESCRIPTORS
#ifndef DKC_RING_BYTES
#define DKC_RING_BYTES (24u << 20)
#endif
/* A full barrier takes two pieces of the list deko3d keeps beside the
 * commands, in runs of 1 KB with room for some 60, of which dkCmdBufClear()
 * loses all but the last: after this many the list is given to the GPU,
 * and begun again. */
#define LIST_PIECES 48u

/* Where the constants are in their buffer */
#define UNIFORM_VERTEX 0u
#define UNIFORM_FRAGMENT 0x100u
#define UNIFORM_POLY 0x200u
#define UNIFORM_BYTES 0x300u

bool lr_dk_library_there(void)
{
#define THERE(f) && f != NULL
	return true DK_LIBRARY(THERE);
#undef THERE
}

/* ---- Memory ---- */

bool dkc_memory_make(dk_memory *m, u32 size, u32 flags)
{
	DkMemBlockMaker maker;
	memset(m, 0, sizeof(*m));
	size = DKC_ALIGN(size, (u32)DK_MEMBLOCK_ALIGNMENT);
	m->storage = memalign(DK_MEMBLOCK_ALIGNMENT, size);
	if (m->storage == NULL)
		return false;
	dkMemBlockMakerDefaults(&maker, dkc.device, size);
	maker.flags = flags;
	maker.storage = m->storage;
	m->block = dkMemBlockCreate(&maker);
	if (m->block == NULL)
	{
		free(m->storage);
		m->storage = NULL;
		return false;
	}
	if (flags & DkMemBlockFlags_CpuAccessMask)
		m->cpu = (u8 *)dkMemBlockGetCpuAddr(m->block);
	if (!(flags & DkMemBlockFlags_Code))
		m->gpu = dkMemBlockGetGpuAddr(m->block);
	m->size = size;
	return true;
}

/* Memory the processor writes and the GPU reads in place */
static bool buffer_make(dk_memory *m, u32 size)
{
	return dkc_memory_make(m, size, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
}

void dkc_memory_free(dk_memory *m)
{
	if (m->block != NULL)
		dkMemBlockDestroy(m->block);
	free(m->storage);
	memset(m, 0, sizeof(*m));
}

void dkc_memory_retire(dk_memory *m)
{
	dk_slot *s = &dkc.slots[dkc.slot];
	if (m->block == NULL)
		return;
	if (!dkc.open || s->garbage_count >= DKC_GARBAGE)
	{
		/* (between frames, or more in one than there is any use for) */
		dkc_finish();
		dkc_memory_free(m);
		return;
	}
	s->garbage[s->garbage_count++] = *m;
	memset(m, 0, sizeof(*m));
}

/* ---- Frames ---- */

static void slot_done(dk_slot *s)
{
	u32 i;
	s->pending = false;
	for (i = 0; i < s->garbage_count; i++)
		dkc_memory_free(&s->garbage[i]);
	s->garbage_count = 0;
	if (s->ring_end > dkc.ring_tail)
		dkc.ring_tail = s->ring_end;
}

/* Whether the frame @s went out with is off the GPU: never waits */
static bool slot_idle(dk_slot *s)
{
	if (s->pending && dkFenceWait(&s->fence, 0) == DkResult_Success)
		slot_done(s);
	return !s->pending;
}

static void slot_wait(dk_slot *s)
{
	if (slot_idle(s))
		return;
	/* The GPU is behind by every frame there is room for: the frontend
	 * runs the core ahead of it. Nothing can be let go of sooner. */
	dkc.waits++;
	if (!dkc.said_waits)
	{
		dkc.said_waits = true;
		NOTICE_LOG(RENDERER, "deko3d: a frame waited for the GPU\n");
	}
	dkFenceWait(&s->fence, -1);
	slot_done(s);
}

/* A list begins after what the commands' memory has of the frame's others.
 * deko3d has read the last one whole when it is submitted (not the
 * commands themselves, which are the GPU's to read). */
static void list_begin(dk_slot *s)
{
	dkCmdBufClear(s->cmd);
	dkCmdBufAddMemory(s->cmd, s->commands.block, s->used, COMMAND_BYTES - s->used);
	s->pieces = 0;
}

/* What is bound in the queue stays so from one list to the next; what this
 * file knows of it is forgotten once, at the start */
static void bind_frame(dk_slot *s)
{
	DkColorWriteState writes;
	DkBufExtents buffer;
	s->used += COST_FRAME;
	buffer.addr = dkc.uniforms.gpu + UNIFORM_VERTEX;
	buffer.size = 0x100;
	dkCmdBufBindUniformBuffers(s->cmd, DkStage_Vertex, 0, &buffer, 1);
	buffer.addr = dkc.uniforms.gpu + UNIFORM_FRAGMENT;
	dkCmdBufBindUniformBuffers(s->cmd, DkStage_Fragment, 1, &buffer, 1);
	buffer.addr = dkc.uniforms.gpu + UNIFORM_POLY;
	dkCmdBufBindUniformBuffers(s->cmd, DkStage_Fragment, 2, &buffer, 1);
	dkCmdBufBindImageDescriptorSet(s->cmd, dkc.descriptors.gpu, IMAGE_DESCRIPTORS);
	dkCmdBufBindSamplerDescriptorSet(s->cmd, dkc.descriptors.gpu + IMAGE_DESCRIPTORS * sizeof(DkImageDescriptor),
			2 + 5 * 288);
	dkColorWriteStateDefaults(&writes);
	dkCmdBufBindColorWriteState(s->cmd, &writes);
}

static void forget_bound(void)
{
	memset(&dkc.bound, 0, sizeof(dkc.bound));
	dkc.bound.vs = dkc.bound.fs = -1;
	dkc.bound.vertices = DK_VERTICES_NONE;
	dkc.bound.cull = dkc.bound.blend = dkc.bound.stencil = -1;
	dkc.bound.depth = 0xffffffffu;
	dkc.bound.texture = 0xffffffffu;
}

bool dkc_begin(void)
{
	dk_slot *s;
	if (dkc.open)
		return true;
	if (dkc.device == NULL || dkQueueIsInErrorState(dkc.queue))
		return false;
	dkc.slot = (dkc.slot + 1) % dkc.slot_count;
	s = &dkc.slots[dkc.slot];
	slot_wait(s);
	s->used = 0;
	s->quad_count = 0;
	list_begin(s);
	dkc.open = true;
	dkc.geometry = false;
	forget_bound();
	bind_frame(s);
	return true;
}

static void barrier(DkBarrier mode, u32 invalidate)
{
	dk_slot *s = &dkc.slots[dkc.slot];
	dkCmdBufBarrier(s->cmd, mode, invalidate);
	s->used += COST_BARRIER;
	if (mode == DkBarrier_Full)
		s->pieces += 2;
}

/* The list so far to the GPU */
static void list_submit(dk_slot *s)
{
	dkQueueSubmitCommands(dkc.queue, dkCmdBufFinishList(s->cmd));
	list_begin(s);
}

void dkc_submit(bool more)
{
	dk_slot *s = &dkc.slots[dkc.slot];
	if (!dkc.open)
		return;
	/* (the fence is the 3D engine's, which does not wait for the copies) */
	if (dkc.copied)
	{
		barrier(DkBarrier_Full, DkInvalidateFlags_Image);
		dkc.copied = dkc.drawn = false;
	}
	list_submit(s);
	dkQueueSignalFence(dkc.queue, &s->fence, true);
	dkQueueFlush(dkc.queue);
	if (more)
		return;
	s->pending = true;
	s->ring_end = dkc.ring_head;
	dkc.open = false;
}

void dkc_finish(void)
{
	u32 i;
	if (dkc.queue == NULL)
		return;
	if (dkc.open)
	{
		/* everything the frame has had is free again, and it goes on */
		dk_slot *s = &dkc.slots[dkc.slot];
		dkc_submit(true);
		dkQueueWaitIdle(dkc.queue);
		s->used = 0;
		s->quad_count = 0;
		list_begin(s);
	}
	else
		dkQueueWaitIdle(dkc.queue);
	for (i = 0; i < dkc.slot_count; i++)
		if (dkc.slots[i].pending)
			slot_done(&dkc.slots[i]);
	/* (but for the vertices and indices the rest of the frame draws from) */
	if (!dkc.open || !dkc.geometry)
		dkc.ring_tail = dkc.ring_head;
	else if (dkc.geometry_at > dkc.ring_tail)
		dkc.ring_tail = dkc.geometry_at;
	dkc.copied = dkc.drawn = false;
}

/* Room for @bytes of commands */
static bool room(u32 bytes)
{
	dk_slot *s;
	if (!dkc_begin())
		return false;
	s = &dkc.slots[dkc.slot];
	if (s->used + bytes + COMMAND_MARGIN > COMMAND_BYTES)
	{
		dkc.waits++;
		dkc_finish();
	}
	else if (s->pieces >= LIST_PIECES)
		list_submit(s);
	return true;
}

/* ---- The ring ---- */

/* The oldest frame still out */
static dk_slot *oldest_pending(void)
{
	u32 i;
	for (i = 1; i <= dkc.slot_count; i++)
	{
		dk_slot *s = &dkc.slots[(dkc.slot + i) % dkc.slot_count];
		if (s->pending)
			return s;
	}
	return NULL;
}

u8 *dkc_ring_take(u32 size, u32 align, DkGpuAddr *gpu)
{
	u64 at;
	if (!dkc_begin())
		return NULL;
	if (size > dkc.ring.size)
	{
		/* (a replaced texture larger than any of the console's) */
		dkc_finish();
		if (dkc.large.size < size)
		{
			dkc_memory_free(&dkc.large);
			if (!buffer_make(&dkc.large, size))
			{
				WARN_LOG(RENDERER, "deko3d: no memory for %u bytes of texels\n", size);
				return NULL;
			}
		}
		*gpu = dkc.large.gpu;
		return dkc.large.cpu;
	}
	for (;;)
	{
		dk_slot *s;
		at = (dkc.ring_head + align - 1) / align * align;
		if (at % dkc.ring.size + size > dkc.ring.size)
			at = (at / dkc.ring.size + 1) * dkc.ring.size;
		if (at + size - dkc.ring_tail <= dkc.ring.size)
			break;
		s = oldest_pending();
		if (s != NULL)
			slot_wait(s);
		else
		{
			dkc.waits++;
			dkc_finish();
			/* (nothing is out: from the start) */
			dkc.ring_head = dkc.ring_tail = (dkc.ring_head / dkc.ring.size + 1) * dkc.ring.size;
		}
	}
	dkc.ring_last = at;
	dkc.ring_head = at + size;
	at %= dkc.ring.size;
	*gpu = dkc.ring.gpu + at;
	return dkc.ring.cpu + at;
}

/* ---- Images ---- */

void dkc_image_layout(DkImageLayout *layout, DkImageFormat format, u32 width, u32 height, u32 levels, u32 flags,
		u32 *size, u32 *align)
{
	DkImageLayoutMaker maker;
	dkImageLayoutMakerDefaults(&maker, dkc.device);
	maker.format = format;
	maker.dimensions[0] = width;
	maker.dimensions[1] = height;
	maker.mipLevels = levels;
	maker.flags = flags;
	dkImageLayoutInitialize(layout, &maker);
	*size = (u32)dkImageLayoutGetSize(layout);
	*align = dkImageLayoutGetAlignment(layout);
}

/* An image in memory of its own */
static bool image_make(DkImage *image, dk_memory *memory, DkImageFormat format, u32 width, u32 height, u32 flags)
{
	DkImageLayout layout;
	u32 size, align;
	dkc_image_layout(&layout, format, width, height, 1, flags, &size, &align);
	if (!dkc_memory_make(memory, size, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image))
		return false;
	dkImageInitialize(image, &layout, memory->block, 0);
	return true;
}

/* The next of those given back, plus one, 0: none */
static u16 descriptor_next[IMAGE_DESCRIPTORS];

u32 dkc_descriptors_take(u32 count)
{
	u32 at;
	if (dkc.descriptors_free[count] != 0)
	{
		at = dkc.descriptors_free[count] - 1;
		dkc.descriptors_free[count] = descriptor_next[at];
		return at;
	}
	at = dkc.descriptor_count;
	if (at + count > IMAGE_DESCRIPTORS)
		return DKC_NO_TEXTURE;
	dkc.descriptor_count += count;
	return at;
}

void dkc_descriptors_give(u32 descriptor, u32 count)
{
	if (descriptor == DKC_NO_TEXTURE)
		return;
	descriptor_next[descriptor] = (u16)dkc.descriptors_free[count];
	dkc.descriptors_free[count] = descriptor + 1;
}

void dkc_descriptor_write(u32 descriptor, const DkImage *image, DkImageFormat format, const DkImageSwizzle *swizzle)
{
	DkImageDescriptor made;
	DkImageView view;
	dkImageViewDefaults(&view, image);
	view.format = format;
	if (swizzle != NULL)
		memcpy(view.swizzle, swizzle, sizeof(view.swizzle));
	dkImageDescriptorInitialize(&made, &view, false, false);
	memcpy(dkc.descriptors.cpu + descriptor * sizeof(made), &made, sizeof(made));
	dkc.descriptors_new = true;
}

/* The copy engine runs beside the 3D engine, and only a full barrier has
 * one wait for the other. */
static bool copy_room(void)
{
	if (!room(COST_BARRIER + COST_COPY))
		return false;
	if (dkc.drawn)
	{
		barrier(DkBarrier_Full, 0);
		dkc.drawn = false;
	}
	dkc.slots[dkc.slot].used += COST_COPY;
	return true;
}

static void copy_rect(DkImageRect *rect, u32 x, u32 y, u32 width, u32 height)
{
	rect->x = x;
	rect->y = y;
	rect->z = 0;
	rect->width = width;
	rect->height = height;
	rect->depth = 1;
}

void dkc_copy_to_image(const DkImage *image, u32 level, u32 x, u32 y, u32 width, u32 height, DkGpuAddr from)
{
	DkImageView view;
	DkImageRect rect;
	DkCopyBuf source;
	if (!copy_room())
		return;
	dkImageViewDefaults(&view, image);
	view.mipLevelOffset = (u8)level;
	copy_rect(&rect, x, y, width, height);
	source.addr = from;
	source.rowLength = 0;
	source.imageHeight = 0;
	dkCmdBufCopyBufferToImage(dkc.slots[dkc.slot].cmd, &source, &view, &rect, 0);
	dkc.copied = true;
}

void dkc_copy_from_image(const DkImage *image, u32 x, u32 y, u32 width, u32 height, DkGpuAddr to)
{
	DkImageView view;
	DkImageRect rect;
	DkCopyBuf target;
	if (!copy_room())
		return;
	dkImageViewDefaults(&view, image);
	copy_rect(&rect, x, y, width, height);
	target.addr = to;
	target.rowLength = 0;
	target.imageHeight = 0;
	dkCmdBufCopyImageToBuffer(dkc.slots[dkc.slot].cmd, &view, &rect, &target, 0);
	dkc.copied = true;
}

/* ---- What is drawn into ---- */

/* Drawing may read what the copies, and the drawing before it into other
 * images, have written */
static void draw_barrier(bool other_target)
{
	u32 invalidate = DkInvalidateFlags_Image;
	if (dkc.descriptors_new)
		invalidate |= DkInvalidateFlags_Descriptors;
	if (dkc.copied)
		barrier(DkBarrier_Full, invalidate);
	else if (other_target)
		barrier(DkBarrier_Fragments, invalidate);
	else if (dkc.descriptors_new)
		barrier(DkBarrier_None, invalidate);
	dkc.copied = false;
	dkc.descriptors_new = false;
}

void dkc_set_view(u32 width, u32 height)
{
	DkViewport viewport;
	if (!room(DRAW_ROOM))
		return;
	viewport.x = viewport.y = 0.f;
	viewport.width = (float)width;
	viewport.height = (float)height;
	viewport.near = 0.f;
	viewport.far = 1.f;
	dkCmdBufSetViewports(dkc.slots[dkc.slot].cmd, 0, &viewport, 1);
	dkc.slots[dkc.slot].used += COST_VIEWPORT;
	dkc.view_width = width;
	dkc.view_height = height;
}

void dkc_set_target(const DkImage *color, u32 level, const DkImage *depth, u32 width, u32 height)
{
	DkImageView color_view, depth_view;
	const DkImageView *colors[1];
	dk_slot *s;
	int all[4];
	if (!room(2 * DRAW_ROOM))
		return;
	s = &dkc.slots[dkc.slot];
	draw_barrier(true);
	dkImageViewDefaults(&color_view, color);
	color_view.mipLevelOffset = (u8)level;
	colors[0] = &color_view;
	if (depth != NULL)
		dkImageViewDefaults(&depth_view, depth);
	dkCmdBufBindRenderTargets(s->cmd, colors, 1, depth != NULL ? &depth_view : NULL);
	s->used += COST_TARGET;
	dkc_set_view(width, height);
	memset(&dkc.bound.scissor, 0, sizeof(dkc.bound.scissor));
	all[0] = all[1] = 0;
	all[2] = (int)width;
	all[3] = (int)height;
	dkc_set_scissor(all);
	dkc.drawn = true;
}

/* (a clear is within the scissor: dkc_set_target() leaves it whole) */
void dkc_clear_color(float r, float g, float b, float a)
{
	float color[4];
	if (!room(DRAW_ROOM))
		return;
	color[0] = r;
	color[1] = g;
	color[2] = b;
	color[3] = a;
	dkCmdBufClearColor(dkc.slots[dkc.slot].cmd, 0, DkColorMask_RGBA, color);
	dkc.slots[dkc.slot].used += COST_CLEAR;
	dkc.drawn = true;
}

void dkc_clear_depth(void)
{
	if (!room(DRAW_ROOM))
		return;
	dkCmdBufClearDepthStencil(dkc.slots[dkc.slot].cmd, true, 0.f, 0xff, 0);
	dkc.slots[dkc.slot].used += COST_CLEAR;
	dkc.drawn = true;
}

/* ---- State ---- */

bool dkc_draw_room(void)
{
	if (!room(DRAW_ROOM))
		return false;
	if (dkc.copied || dkc.descriptors_new)
		draw_barrier(false);
	return true;
}

#define CMD (dkc.slots[dkc.slot].cmd)
#define SPENT(bytes) (dkc.slots[dkc.slot].used += (bytes))

bool dkc_set_scissor(const int *rect)
{
	const int x0 = rect[0] > 0 ? rect[0] : 0, y0 = rect[1] > 0 ? rect[1] : 0;
	const int x1 = rect[2] < (int)dkc.view_width ? rect[2] : (int)dkc.view_width;
	const int y1 = rect[3] < (int)dkc.view_height ? rect[3] : (int)dkc.view_height;
	DkScissor s;
	if (x1 <= x0 || y1 <= y0)
		return false;
	s.x = (u32)x0;
	s.y = (u32)y0;
	s.width = (u32)(x1 - x0);
	s.height = (u32)(y1 - y0);
	if (memcmp(&s, &dkc.bound.scissor, sizeof(s)))
	{
		dkCmdBufSetScissors(CMD, 0, &s, 1);
		SPENT(COST_SCISSOR);
		dkc.bound.scissor = s;
	}
	return true;
}

void dkc_set_shaders(int vs, int fs)
{
	const DkShader *shaders[2];
	if (dkc.bound.vs == vs && dkc.bound.fs == fs)
		return;
	shaders[0] = &dkc.shaders[vs];
	shaders[1] = &dkc.shaders[fs];
	dkCmdBufBindShaders(CMD, DkStageFlag_GraphicsMask, shaders, 2);
	SPENT(COST_SHADERS);
	dkc.bound.vs = vs;
	dkc.bound.fs = fs;
}

static void attribute(DkVtxAttribState *a, u32 offset, DkVtxAttribSize size, DkVtxAttribType type)
{
	memset(a, 0, sizeof(*a));
	a->bufferId = 0;
	a->isFixed = 0;
	a->offset = offset;
	a->size = size;
	a->type = type;
	a->isBgra = 0;
}

void dkc_set_vertices(int kind)
{
	DkVtxAttribState attributes[4];
	DkVtxBufferState state;
	DkBufExtents buffer;
	u32 count = 1;
	if (dkc.bound.vertices == kind)
		return;
	attribute(&attributes[0], 0, DkVtxAttribSize_3x32, DkVtxAttribType_Float);
	state.divisor = 0;
	switch (kind)
	{
	case DK_VERTICES_MAIN:
		attribute(&attributes[1], (u32)offsetof(Vertex, col), DkVtxAttribSize_4x8, DkVtxAttribType_Uint);
		attribute(&attributes[2], (u32)offsetof(Vertex, vtx_spc), DkVtxAttribSize_4x8, DkVtxAttribType_Uint);
		attribute(&attributes[3], (u32)offsetof(Vertex, u), DkVtxAttribSize_2x32, DkVtxAttribType_Float);
		count = 4;
		/* fall through */
	case DK_VERTICES_POSITION:
		state.stride = sizeof(Vertex);
		buffer.addr = dkc.vertices[0];
		buffer.size = dkc.vertices_size[0];
		break;
	case DK_VERTICES_MODVOL:
		state.stride = 3 * sizeof(float);
		buffer.addr = dkc.vertices[1];
		buffer.size = dkc.vertices_size[1];
		break;
	default:
		attribute(&attributes[1], 3 * sizeof(float), DkVtxAttribSize_2x32, DkVtxAttribType_Float);
		count = 2;
		state.stride = 5 * sizeof(float);
		buffer.addr = dkc.slots[dkc.slot].quads.gpu;
		buffer.size = QUADS * QUAD_BYTES;
		break;
	}
	dkCmdBufBindVtxAttribState(CMD, attributes, count);
	dkCmdBufBindVtxBufferState(CMD, &state, 1);
	dkCmdBufBindVtxBuffers(CMD, 0, &buffer, 1);
	SPENT(COST_VTX_STATE + COST_VTX_BUFFER);
	dkc.bound.vertices = kind;
}

void dkc_set_geometry(DkGpuAddr vertices, u32 vertex_bytes, DkGpuAddr modvols, u32 modvol_bytes, DkGpuAddr indices)
{
	if (!room(DRAW_ROOM))
		return;
	dkc.geometry = true;
	dkc.geometry_at = dkc.ring_last;
	dkc.vertices[0] = vertices;
	dkc.vertices[1] = modvols;
	dkc.vertices_size[0] = vertex_bytes;
	dkc.vertices_size[1] = modvol_bytes;
	dkCmdBufBindIdxBuffer(CMD, DkIdxFormat_Uint32, indices);
	SPENT(WORDS(4));
	dkc.bound.vertices = DK_VERTICES_NONE;
}

/* The ISP's culling mode 0 or 1: none; 2: faces that go round
 * counter-clockwise on the screen; 3: clockwise ones. A flat polygon has
 * its last vertex's colours, as on the console, which is where deko3d
 * takes them. */
void dkc_set_cull(int mode)
{
	DkRasterizerState state;
	if (mode < 2)
		mode = 0;
	if (dkc.bound.cull == mode)
		return;
	dkRasterizerStateDefaults(&state);
	state.cullMode = mode == 2 ? DkFace_Front : mode == 3 ? DkFace_Back : DkFace_None;
	state.frontFace = DkFrontFace_CCW;
	state.provokingVertex = DkProvokingVertex_Last;
	dkCmdBufBindRasterizerState(CMD, &state);
	SPENT(COST_RASTERIZER);
	dkc.bound.cull = mode;
}

/* The TSP's instructions as deko3d's factors, the same for the alpha
 * (which deko3d 0.5.0 takes the colour's destination factor for anyway) */
static DkBlendFactor blend_factor(u32 instruction, bool source)
{
	switch (instruction)
	{
	case 0:
		return DkBlendFactor_Zero;
	case 1:
		return DkBlendFactor_One;
	case 2:		/* the other colour */
		return source ? DkBlendFactor_DstColor : DkBlendFactor_SrcColor;
	case 3:
		return source ? DkBlendFactor_InvDstColor : DkBlendFactor_InvSrcColor;
	case 4:
		return DkBlendFactor_SrcAlpha;
	case 5:
		return DkBlendFactor_InvSrcAlpha;
	case 6:
		return DkBlendFactor_DstAlpha;
	default:
		return DkBlendFactor_InvDstAlpha;
	}
}

void dkc_set_blend(int blend)
{
	DkColorState color;
	DkBlendState state;
	const bool was_blended = dkc.bound.blend != -1 && dkc.bound.blend != DK_BLEND_OFF && dkc.bound.blend != DK_BLEND_DEPTH_ONLY;
	const bool blended = blend != DK_BLEND_OFF && blend != DK_BLEND_DEPTH_ONLY;
	if (dkc.bound.blend == blend)
		return;
	if (blend == DK_BLEND_DEPTH_ONLY || dkc.bound.blend == DK_BLEND_DEPTH_ONLY || dkc.bound.blend == -1)
	{
		DkColorWriteState writes;
		dkColorWriteStateDefaults(&writes);
		if (blend == DK_BLEND_DEPTH_ONLY)
			writes.masks = 0;
		dkCmdBufBindColorWriteState(CMD, &writes);
		SPENT(COST_WRITE);
	}
	if (blended != was_blended || dkc.bound.blend == -1)
	{
		dkColorStateDefaults(&color);
		dkColorStateSetBlendEnable(&color, 0, blended);
		dkCmdBufBindColorState(CMD, &color);
		SPENT(COST_COLOR);
	}
	if (blended)
	{
		dkBlendStateDefaults(&state);
		if (blend == DK_BLEND_ALPHA)
		{
			state.srcColorBlendFactor = DkBlendFactor_SrcAlpha;
			state.dstColorBlendFactor = DkBlendFactor_InvSrcAlpha;
		}
		else if (blend == DK_BLEND_CONSTANT)
		{
			state.srcColorBlendFactor = DkBlendFactor_ConstAlpha;
			state.dstColorBlendFactor = DkBlendFactor_InvConstAlpha;
		}
		else
		{
			state.srcColorBlendFactor = blend_factor(((u32)(blend - DK_BLEND_PVR) >> 3) & 7, true);
			state.dstColorBlendFactor = blend_factor((u32)(blend - DK_BLEND_PVR) & 7, false);
		}
		state.srcAlphaBlendFactor = state.srcColorBlendFactor;
		state.dstAlphaBlendFactor = state.dstColorBlendFactor;
		dkCmdBufBindBlendStates(CMD, 0, &state, 1);
		SPENT(COST_BLEND);
	}
	dkc.bound.blend = blend;
}

/* (the ISP's depth modes are deko3d's, one less) */
#define DEPTH_STATE(test, write, compare) (((u32)(test) << 4) | ((u32)(write) << 3) | ((compare) & 7))

void dkc_set_depth_stencil(bool test, bool write, u32 compare, int mode, u32 reference)
{
	/* The compare and what it reads, what is written, and the operations
	 * where the stencil test fails, where the depth test does, and where
	 * both pass (rend/shadows.h) */
	static const struct
	{
		u8 compare, read, write, fail, depth_fail, pass;
	} modes[] =
	{
		{ DkCompareOp_Always, 0, 0, DkStencilOp_Keep, DkStencilOp_Keep, DkStencilOp_Keep },
		{ DkCompareOp_Always, 0, 0x80, DkStencilOp_Keep, DkStencilOp_Keep, DkStencilOp_Replace },
		{ DkCompareOp_Always, 2, 2, DkStencilOp_Keep, DkStencilOp_Keep, DkStencilOp_Replace },
		{ DkCompareOp_Always, 0, 2, DkStencilOp_Keep, DkStencilOp_Keep, DkStencilOp_Invert },
		{ DkCompareOp_Lequal, 3, 3, DkStencilOp_Zero, DkStencilOp_Zero, DkStencilOp_Replace },
		{ DkCompareOp_Equal, 3, 3, DkStencilOp_Zero, DkStencilOp_Zero, DkStencilOp_Keep },
		{ DkCompareOp_Equal, 0xC1, 0x43, DkStencilOp_Zero, DkStencilOp_Zero, DkStencilOp_Zero },
		{ DkCompareOp_Equal, 0x81, 0x40, DkStencilOp_Keep, DkStencilOp_Keep, DkStencilOp_Replace },
		{ DkCompareOp_Equal, 0xC1, 0x40, DkStencilOp_Keep, DkStencilOp_Keep, DkStencilOp_Invert }
	};
	const u32 depth = DEPTH_STATE(test, write, compare);
	if (dkc.bound.depth != depth || dkc.bound.stencil != mode)
	{
		DkDepthStencilState state;
		dkDepthStencilStateDefaults(&state);
		state.depthTestEnable = test;
		state.depthWriteEnable = write;
		state.stencilTestEnable = mode != DK_STENCIL_NONE;
		state.depthCompareOp = (DkCompareOp)((compare & 7) + 1);
		state.stencilFrontFailOp = state.stencilBackFailOp = (DkStencilOp)modes[mode].fail;
		state.stencilFrontDepthFailOp = state.stencilBackDepthFailOp = (DkStencilOp)modes[mode].depth_fail;
		state.stencilFrontPassOp = state.stencilBackPassOp = (DkStencilOp)modes[mode].pass;
		state.stencilFrontCompareOp = state.stencilBackCompareOp = (DkCompareOp)modes[mode].compare;
		dkCmdBufBindDepthStencilState(CMD, &state);
		SPENT(COST_DEPTH);
	}
	if (mode != DK_STENCIL_NONE && (dkc.bound.stencil != mode || dkc.bound.stencil_ref != reference))
	{
		dkCmdBufSetStencil(CMD, DkFace_FrontAndBack, modes[mode].write, (u8)reference, modes[mode].read);
		SPENT(COST_STENCIL);
		dkc.bound.stencil_ref = reference;
	}
	dkc.bound.depth = depth;
	dkc.bound.stencil = mode;
}

/* A constant buffer written in the order of the draws: each reads what was
 * put there before it */
static void push(u32 where, const void *data, u32 bytes)
{
	dkCmdBufPushConstants(CMD, dkc.uniforms.gpu + where, 0x100, 0, bytes, data);
	SPENT(COST_PUSH(bytes));
}

void dkc_set_poly(const dk_poly_constants *constants)
{
	if (dkc.bound.poly_valid && !memcmp(constants, &dkc.bound.poly, sizeof(*constants)))
		return;
	push(UNIFORM_POLY, constants, sizeof(*constants));
	dkc.bound.poly = *constants;
	dkc.bound.poly_valid = true;
}

void dkc_set_vertex_constants(const dk_vertex_constants *constants)
{
	push(UNIFORM_VERTEX, constants, sizeof(*constants));
}

void dkc_set_fragment_constants(const dk_fragment_constants *constants)
{
	push(UNIFORM_FRAGMENT, constants, sizeof(*constants));
}

void dkc_set_texture(u32 slot, u32 descriptor, u32 sampler)
{
	const DkResHandle handle = dkMakeTextureHandle(descriptor, sampler);
	if (slot == 0)
	{
		if (dkc.bound.texture == handle)
			return;
		dkc.bound.texture = handle;
	}
	dkCmdBufBindTextures(CMD, DkStage_Fragment, slot, &handle, 1);
	SPENT(COST_TEXTURE);
}

void dkc_draw(bool strip, u32 first, u32 count)
{
	dkCmdBufDraw(CMD, strip ? DkPrimitive_TriangleStrip : DkPrimitive_Triangles, count, 1, first, 0);
	SPENT(COST_DRAW);
	dkc.drawn = true;
}

void dkc_draw_indexed(bool strip, u32 first, u32 count)
{
	dkCmdBufDrawIndexed(CMD, strip ? DkPrimitive_TriangleStrip : DkPrimitive_Triangles, count, 1, first, 0, 0);
	SPENT(COST_DRAW);
	dkc.drawn = true;
}

/* ---- Samplers ---- */

static const u8 anisotropies[5] = { 1, 2, 4, 8, 16 };

static u32 axis(u32 clamp, u32 flip)
{
	return clamp ? 0 : flip ? 1 : 2;
}

/* Every sampler there can be, at each anisotropy, before the first frame:
 * the Vulkan renderers' (vulkan/vk_image.c) */
static void make_samplers(void)
{
	static const DkWrapMode modes[3] = { DkWrapMode_ClampToEdge, DkWrapMode_MirroredRepeat, DkWrapMode_Repeat };
	u8 *to = dkc.descriptors.cpu + IMAGE_DESCRIPTORS * sizeof(DkImageDescriptor);
	DkSamplerDescriptor made;
	DkSampler sampler;
	u32 i, a;
	for (i = 0; i < 2; i++, to += sizeof(made))
	{
		dkSamplerDefaults(&sampler);
		sampler.minFilter = sampler.magFilter = i == DKC_SAMPLER_LINEAR ? DkFilter_Linear : DkFilter_Nearest;
		sampler.wrapMode[0] = sampler.wrapMode[1] = sampler.wrapMode[2] = DkWrapMode_ClampToEdge;
		dkSamplerDescriptorInitialize(&made, &sampler);
		memcpy(to, &made, sizeof(made));
	}
	for (a = 0; a < 5; a++)
		for (i = 0; i < 288; i++, to += sizeof(made))
		{
			const bool linear = i / 9 % 2 != 0;
			dkSamplerDefaults(&sampler);
			sampler.minFilter = sampler.magFilter = linear ? DkFilter_Linear : DkFilter_Nearest;
			sampler.mipFilter = DkMipFilter_Nearest;
			sampler.wrapMode[0] = modes[i / 3 % 3];
			sampler.wrapMode[1] = modes[i % 3];
			sampler.wrapMode[2] = DkWrapMode_ClampToEdge;
			sampler.lodBias = D_Adjust_LoD_Bias[i / 18];
			sampler.lodClampMax = 15.f;
			sampler.maxAnisotropy = linear ? (float)anisotropies[a] : 1.f;
			dkSamplerDescriptorInitialize(&made, &sampler);
			memcpy(to, &made, sizeof(made));
		}
}

u32 dkc_poly_sampler(u32 tsp)
{
	u32 a = 0;
	while (a < 4 && settings.rend.AnisotropicFiltering > anisotropies[a])
		a++;
	return 2 + a * 288 + ((TAW_GET(tsp, TSP_MipMapD) * 2 + (TAW_GET(tsp, TSP_FilterMode) != 0 ? 1 : 0)) * 3
			+ axis(TAW_GET(tsp, TSP_ClampU), TAW_GET(tsp, TSP_FlipU))) * 3 + axis(TAW_GET(tsp, TSP_ClampV), TAW_GET(tsp, TSP_FlipV));
}

/* ---- Quads ---- */

static void draw_quad(int fs, u32 descriptor, u32 sampler, int blend, float alpha, float x, float y, float w, float h,
		float u0, float v0, float u1, float v1)
{
	const float sx = 2.f / (float)dkc.view_width, sy = 2.f / (float)dkc.view_height;
	float vertices[4][5];
	dk_slot *s;
	int all[4], i;
	if (!dkc_draw_room())
		return;
	s = &dkc.slots[dkc.slot];
	if (s->quad_count >= QUADS)
	{
		dkc.waits++;
		dkc_finish();
	}
	for (i = 0; i < 4; i++)
	{
		vertices[i][0] = (i & 2 ? x + w : x) * sx - 1.f;
		vertices[i][1] = 1.f - (i & 1 ? y + h : y) * sy;
		vertices[i][2] = 0.f;
		vertices[i][3] = i & 2 ? u1 : u0;
		vertices[i][4] = i & 1 ? v1 : v0;
	}
	memcpy(s->quads.cpu + s->quad_count * QUAD_BYTES, vertices, sizeof(vertices));
	all[0] = all[1] = 0;
	all[2] = (int)dkc.view_width;
	all[3] = (int)dkc.view_height;
	dkc_set_scissor(all);
	dkc_set_shaders(DK_VS_QUAD, fs);
	dkc_set_vertices(DK_VERTICES_QUAD);
	dkc_set_cull(0);
	dkc_set_depth_stencil(false, false, 7, DK_STENCIL_NONE, 0);
	dkc_set_blend(blend);
	if (blend == DK_BLEND_CONSTANT)
	{
		dkCmdBufSetBlendConst(CMD, alpha, alpha, alpha, alpha);
		SPENT(COST_BLEND_CONST);
	}
	dkc_set_texture(0, descriptor, sampler);
	dkc_draw(true, s->quad_count * 4, 4);
	s->quad_count++;
}

void dkc_draw_quad(u32 descriptor, u32 sampler, int blend, float alpha, float x, float y, float w, float h,
		float u0, float v0, float u1, float v1)
{
	draw_quad(DK_FS_QUAD, descriptor, sampler, blend, alpha, x, y, w, h, u0, v0, u1, v1);
}

void dkc_draw_writeout(u32 descriptor, u32 flags)
{
	dk_poly_constants constants;
	if (!dkc_draw_room())
		return;
	memset(&constants, 0, sizeof(constants));
	constants.clip_test[0] = (float)dkc.view_width;
	constants.clip_test[1] = (float)dkc.view_height;
	constants.key = (s32)flags;
	dkc_set_poly(&constants);
	draw_quad(DK_FS_WRITEOUT, descriptor, DKC_SAMPLER_POINT, DK_BLEND_OFF, 1.f,
			0.f, 0.f, (float)dkc.view_width, (float)dkc.view_height, 0.f, 0.f, 1.f, 1.f);
}

/* ---- The pictures ---- */

static bool picture_make(dk_picture *p, u32 width, u32 height)
{
	if (p->width == width && p->height == height)
		return true;
	dkc_memory_retire(&p->memory);
	p->width = p->height = 0;
	/* (copied from by the frontend's 2D engine) */
	if (!image_make(&p->image, &p->memory, DkImageFormat_RGBA8_Unorm, width, height,
				DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine))
	{
		WARN_LOG(RENDERER, "deko3d: no memory for a picture of %u x %u\n", width, height);
		return false;
	}
	p->width = width;
	p->height = height;
	dkc_descriptor_write(p->descriptor, &p->image, DkImageFormat_None, NULL);
	return true;
}

/* What was given under the index the frontend has now is done with: it
 * waits for an index before the retro_run that has it. The last one is
 * shown again until it has another. */
static void pictures_free(void)
{
	const u32 given = dkc.iface->get_sync_index(dkc.iface->handle) + 1;
	u32 i;
	for (i = 0; i < dkc.target_count; i++)
		if (dkc.targets[i].given == given && &dkc.targets[i] != dkc.handed)
			dkc.targets[i].given = 0;
}

static bool picture_free(const dk_picture *p)
{
	return p->given == 0 && p != dkc.handed;
}

dk_picture *dkc_next_picture(u32 width, u32 height, const dk_picture *last)
{
	dk_picture *p = NULL;
	u32 i;
	pictures_free();
	/* (one drawn and not handed over is drawn over) */
	if (dkc.frame != NULL)
		p = dkc.frame;
	for (i = 0; p == NULL && i < dkc.target_count; i++)
		if (&dkc.targets[i] != last && picture_free(&dkc.targets[i]))
			p = &dkc.targets[i];
	if (p == NULL)
	{
		/* (it cannot be: there is one more than the indexes) */
		WARN_LOG(RENDERER, "deko3d: the frontend has every picture\n");
		return NULL;
	}
	dkc.frame = NULL;
	if (!picture_make(p, width, height))
		return NULL;
	p->given = 0;
	return p;
}

bool dkc_pictures_make(u32 width, u32 height)
{
	bool made = true;
	u32 i;
	pictures_free();
	for (i = 0; i < dkc.target_count; i++)
		if (picture_free(&dkc.targets[i]) && &dkc.targets[i] != dkc.frame)
			made = picture_make(&dkc.targets[i], width, height) && made;
	return made;
}

void dkc_set_frame(dk_picture *p)
{
	dkc.frame = p;
	dkc.frame_fence = dkc.slots[dkc.slot].fence;
}

bool lr_dk_present(void)
{
	struct retro_deko3d_image image;
	dk_picture *p = dkc.frame;
	if (dkc.device == NULL || p == NULL)
		return false;
	image.image = &p->image;
	image.x = image.y = 0;
	image.width = image.image_width = p->width;
	image.height = image.image_height = p->height;
	dkc.iface->set_image(dkc.iface->handle, &image, &dkc.frame_fence);
	p->given = dkc.iface->get_sync_index(dkc.iface->handle) + 1;
	/* The one before, given under this same index (the frontend skipped a
	 * frame, and the index stayed), is no longer read: the index was waited
	 * for since, and it will not be shown again. So there is one an index
	 * and the last, and always one to draw into. */
	if (dkc.handed != NULL && dkc.handed->given == p->given)
		dkc.handed->given = 0;
	dkc.handed = p;
	dkc.frame = NULL;
	return true;
}

/* ---- The context ---- */

static bool make_shaders(void)
{
	static const struct
	{
		const uint32_t *words;
		u32 bytes;
	} dksh[DK_PROGRAMS] =
	{
#define DKSH(name) { dksh_##name, sizeof(dksh_##name) }
		DKSH(tri_vs), DKSH(modvol_vs), DKSH(quad_vs),
		DKSH(flat_plain), DKSH(flat_texture), DKSH(flat_palette),
		DKSH(smooth_plain), DKSH(smooth_texture), DKSH(smooth_palette),
		DKSH(flat_plain_discard), DKSH(flat_texture_discard), DKSH(flat_palette_discard),
		DKSH(smooth_plain_discard), DKSH(smooth_texture_discard), DKSH(smooth_palette_discard),
		DKSH(flat_plain_prepass), DKSH(flat_texture_prepass),
		DKSH(smooth_plain_prepass), DKSH(smooth_texture_prepass),
		DKSH(modvol_fs), DKSH(quad_fs), DKSH(writeout_fs)
#undef DKSH
	};
	u32 size = 0, i;
	/* (a DKSH is its control section, which only deko3d reads, now, and
	 * then the code, which is the GPU's: words 2 and 3 say how large) */
	for (i = 0; i < DK_PROGRAMS; i++)
	{
		if (dksh[i].words[2] + dksh[i].words[3] > dksh[i].bytes)
			return false;
		size += DKC_ALIGN(dksh[i].words[3], (u32)DK_SHADER_CODE_ALIGNMENT);
	}
	/* (the end of code memory is not to be used: the GPU reads ahead) */
	if (!dkc_memory_make(&dkc.code, size + DK_SHADER_CODE_UNUSABLE_SIZE,
				DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code))
		return false;
	size = 0;
	for (i = 0; i < DK_PROGRAMS; i++)
	{
		DkShaderMaker maker;
		memcpy(dkc.code.cpu + size, (const u8 *)dksh[i].words + dksh[i].words[2], dksh[i].words[3]);
		dkShaderMakerDefaults(&maker, dkc.code.block, size);
		maker.control = dksh[i].words;
		dkShaderInitialize(&dkc.shaders[i], &maker);
		if (!dkShaderIsValid(&dkc.shaders[i]))
			return false;
		size += DKC_ALIGN(dksh[i].words[3], (u32)DK_SHADER_CODE_ALIGNMENT);
	}
	return true;
}

static bool slot_make(dk_slot *s)
{
	DkCmdBufMaker maker;
	s->garbage = (dk_memory *)calloc(DKC_GARBAGE, sizeof(dk_memory));
	if (s->garbage == NULL || !buffer_make(&s->commands, COMMAND_BYTES) || !buffer_make(&s->quads, QUADS * QUAD_BYTES))
		return false;
	dkCmdBufMakerDefaults(&maker, dkc.device);
	s->cmd = dkCmdBufCreate(&maker);
	return s->cmd != NULL;
}

bool lr_dk_init(const void *render_if)
{
	const struct retro_hw_render_interface_deko3d *iface = (const struct retro_hw_render_interface_deko3d *)render_if;
	DkQueueMaker maker;
	u32 i, indexes = 0;
	u32 bytes;

	lr_dk_term();
	memset(&dkc, 0, sizeof(dkc));
	dkc.iface = iface;
	dkc.device = iface->device;
	dkc.sync_mask = iface->get_sync_index_mask(iface->handle);
	for (i = 0; i < 32; i++)
		indexes += (dkc.sync_mask >> i) & 1;
	/* (one more than the frontend holds on to, so that there is always one
	 * to go on with) */
	dkc.slot_count = dkc.target_count = indexes == 0 ? 3 : indexes < DKC_MAX_SLOTS ? indexes + 1 : DKC_MAX_SLOTS;

	/* The console's memory is one, and the frontend and the machine have
	 * theirs of it: a fixed figure (rend/vram_budget.h) */
	dkc.vram_budget.budget_kib = 512u << 10;
	dkc.vram_budget.usage_kib = 0;
	dkc.vram_budget.exact = false;

	/* Two frames as large as the tile accelerator can make them, and
	 * their textures: what is in the ring is only ever a few */
	bytes = DKC_RING_BYTES;
	if (ta_data_size() / TA_DATA_SIZE > 1)
		bytes *= 2;
	dkQueueMakerDefaults(&maker, dkc.device);
	maker.flags = DkQueueFlags_Graphics;
	maker.commandMemorySize = 4 * DK_QUEUE_MIN_CMDMEM_SIZE;
	maker.flushThreshold = maker.commandMemorySize / 8;
	dkc.queue = dkQueueCreate(&maker);
	if (dkc.queue == NULL || !buffer_make(&dkc.ring, bytes) || !buffer_make(&dkc.uniforms, UNIFORM_BYTES)
			|| !buffer_make(&dkc.descriptors, IMAGE_DESCRIPTORS * sizeof(DkImageDescriptor)
				+ (2 + 5 * 288) * sizeof(DkSamplerDescriptor))
			|| !make_shaders())
	{
		WARN_LOG(RENDERER, "deko3d: the context could not be set up\n");
		lr_dk_term();
		return false;
	}
	for (i = 0; i < dkc.slot_count; i++)
		if (!slot_make(&dkc.slots[i]))
		{
			WARN_LOG(RENDERER, "deko3d: no memory for the frames\n");
			lr_dk_term();
			return false;
		}
	make_samplers();
	for (i = 0; i < dkc.target_count; i++)
		dkc.targets[i].descriptor = dkc_descriptors_take(1);
	dkc.descriptors_new = true;
	NOTICE_LOG(RENDERER, "deko3d: %u frames, a ring of %u MB\n", dkc.slot_count, bytes >> 20);
	return true;
}

void lr_dk_term(void)
{
	u32 i;
	if (dkc.device == NULL)
		return;
	if (dkc.handed != NULL)
	{
		/* the frontend shows it no longer, and has read what it was given */
		dkc.iface->set_image(dkc.iface->handle, NULL, NULL);
		dkc.iface->wait_sync_index(dkc.iface->handle);
	}
	if (dkc.queue != NULL)
	{
		dkc_submit(false);
		dkQueueWaitIdle(dkc.queue);
		for (i = 0; i < dkc.slot_count; i++)
			slot_done(&dkc.slots[i]);
	}
	for (i = 0; i < DKC_MAX_TARGETS; i++)
		dkc_memory_free(&dkc.targets[i].memory);
	for (i = 0; i < DKC_MAX_SLOTS; i++)
	{
		dk_slot *s = &dkc.slots[i];
		if (s->cmd != NULL)
			dkCmdBufDestroy(s->cmd);
		dkc_memory_free(&s->commands);
		dkc_memory_free(&s->quads);
		free(s->garbage);
	}
	if (dkc.queue != NULL)
		dkQueueDestroy(dkc.queue);
	dkc_memory_free(&dkc.large);
	dkc_memory_free(&dkc.ring);
	dkc_memory_free(&dkc.uniforms);
	dkc_memory_free(&dkc.descriptors);
	dkc_memory_free(&dkc.code);
	memset(&dkc, 0, sizeof(dkc));
}
