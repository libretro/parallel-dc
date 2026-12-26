/* See mtl_ta.h.
 *
 * The TA contexts' data are slices of one buffer of shared memory, which the
 * SH4 writes and the kernels read; a frame's tables and sorted indices are a
 * piece of two more. Both are written again when the commands that read them
 * are done, which is asked and not waited for: a frame that finds no piece is
 * parsed on the CPU. What the kernels make is one copy that only the GPU has:
 * its commands run in order.
 *
 * Every buffer, for the largest frame the machine has, and every kernel is
 * made in mtl_ta_setup(). */
#include <stddef.h>
#include <string.h>
#include "mtl_ta.h"
#include "types.h"
#include "hw/pvr/Renderer_if.h"
#include "hw/pvr/ta.h"
#include "rend/ta_gpu.h"

extern int screen_height;

/* The buffers in the kernels' order: the contexts' data, then set 1's
 * bindings (tools/rend/gen_air.py gives them these places) */
enum { B_DATA, B_TAB, B_VTX, B_MOD, B_IDX, B_WORK, B_REC, B_CMD, B_FRM, B_TRD, B_TRP, B_SRT, BUFFERS };

/* frames whose tables can be out at once, and contexts beside theirs: those
 * being written, and renders to textures' */
#define PIECES 6
#define MORE_SLICES 6
#define KERNEL_JOIN TAG_KERNELS		/* metal/ta_join.comp, after the others */

static struct
{
	bool ready, failed;
	void *kernels[TAG_KERNELS + 1];
	void *buffers[BUFFERS];
	void *joined, *joined_commands;
	u32 *tables;
	u8 *sorted;
	size_t table_bytes, sorted_bytes, shadow_commands;
	u32 slice;
	TaGpuLayout layout;
	u32 piece_serial[PIECES];		/* the commands that read each last */
	int piece;						/* the frame's */
	u32 decoded, parsed, why[TA_GPU_WHY_COUNT];
} ta;

typedef char mtl_ta_command_is_a_draw[TAG_C_WORDS == 5 && TAG_C_COUNT == 0 && TAG_C_FIRST == 2 && TAG_C_INSTANCE == 4 ? 1 : -1];
typedef char mtl_ta_zmax_is_first[TAG_O_ZMAX == 0 ? 1 : -1];

/* the threads of kernel @k + 1's workgroups */
static u32 threads_of(int k)
{
	switch (k + 1)
	{
		case TAG_K_COUNT:
		case TAG_K_COUNTSUM:
		case TAG_K_ENDS: return TAG_SCAN_WG;
		case TAG_K_GROUPS:
		case TAG_K_STATES: return TAG_CH_WG;
		default: break;
	}
	return 64;
}

static void release_all(void)
{
	int i;
	for (i = 0; i <= TAG_KERNELS; i++)
		mtlc_release(&ta.kernels[i]);
	for (i = 0; i < BUFFERS; i++)
		mtlc_release(&ta.buffers[i]);
	mtlc_release(&ta.joined);
	mtlc_release(&ta.joined_commands);
}

static bool make(void)
{
	TaGpuSizes sz;
	u32 work[9], strips, work_words, trd_slots;
	size_t private_bytes[BUFFERS];
	u8 *data, *tables;
	bool kernels = true;	/* (every one is tried: the log says all that are refused) */
	int i;
	ta_gpu_sizes(&sz);
	strips = sz.list[0] + sz.list[1] + sz.list[2];
	work_words = tag_work_layout(sz.verts, strips, sz.headers, work);
	/* (each translucent group's count, and room for a draw a vertex) */
	trd_slots = sz.verts + sz.headers;
	ta.slice = ta_data_size();
	ta.table_bytes = ((size_t)sz.table_words * 4 + 255) & ~(size_t)255;
	/* (three a triangle, for as many as a frame has indices, and again for the prepass and its checks) */
	ta.sorted_bytes = ((size_t)sz.idx * 2 * 3 * 4 + 255) & ~(size_t)255;
	ta.shadow_commands = (size_t)sz.headers * TAG_C_WORDS * 4;

	for (i = 0; i <= TAG_KERNELS; i++)
	{
		ta.kernels[i] = mtlc_kernel_new(MTL_KS_TA + i, threads_of(i));
		kernels = kernels && ta.kernels[i] != NULL;
	}
	if (!kernels)
		return false;
	memset(private_bytes, 0, sizeof(private_bytes));
	private_bytes[B_VTX] = (size_t)sz.verts * TAG_V_WORDS * 4;
	private_bytes[B_MOD] = (size_t)sz.modtrig * 9 * 4 + 4;
	private_bytes[B_IDX] = (size_t)sz.idx * 4;
	private_bytes[B_WORK] = (size_t)work_words * 4;
	private_bytes[B_REC] = (size_t)strips * TAG_C_WORDS * 4;
	private_bytes[B_CMD] = ta.shadow_commands * 2;
	private_bytes[B_FRM] = TAG_O_WORDS * 4;
	private_bytes[B_TRD] = (size_t)trd_slots * TAG_C_WORDS * 4;
	private_bytes[B_TRP] = (size_t)sz.list[2] * TAG_P_WORDS * 4;
	for (i = 0; i < BUFFERS; i++)
		if (private_bytes[i] != 0 && (ta.buffers[i] = mtlc_buffer_private(private_bytes[i])) == NULL)
			return false;
	ta.buffers[B_DATA] = mtlc_buffer_new((size_t)ta.slice * (PIECES + MORE_SLICES), &data);
	ta.buffers[B_TAB] = mtlc_buffer_new(ta.table_bytes * PIECES, &tables);
	ta.buffers[B_SRT] = mtlc_buffer_new(ta.sorted_bytes * PIECES, &ta.sorted);
	/* (an index further on for each record's place there can be) */
	ta.joined = mtlc_buffer_private(((size_t)sz.idx + trd_slots) * 4);
	ta.joined_commands = mtlc_buffer_private((size_t)sz.list[2] * TAG_C_WORDS * 4);
	if (ta.buffers[B_DATA] == NULL || ta.buffers[B_TAB] == NULL || ta.buffers[B_SRT] == NULL || ta.joined == NULL
			|| ta.joined_commands == NULL)
		return false;
	ta.tables = (u32 *)(void *)tables;

	ta.layout.words[0] = 0;
	for (i = 0; i < 9; i++)
		ta.layout.words[1 + i] = work[i];
	ta.layout.words[10] = 0;
	ta.layout.words[11] = sz.list[0] * TAG_C_WORDS;
	ta.layout.words[12] = (sz.list[0] + sz.list[1]) * TAG_C_WORDS;

	/* (ta.c stores its blocks as one aligned 32 byte piece each) */
	if (((uintptr_t)data & 31) != 0 || (ta.slice & 31) != 0)
		return false;
	if (!tactx_gpu_pool_attach(data, ta.slice, PIECES + MORE_SLICES))
		return false;
	ta_set_gpu_processing(true);
	if (ta_gpu_processing() && ta_gpu_sort_reserve(true))
		return true;
	ta_set_gpu_processing(false);
	tactx_gpu_pool_detach();
	return false;
}

void mtl_ta_term(void)
{
	if (ta.ready)
	{
		NOTICE_LOG(RENDERER, "Metal: TA processing: %u renders decoded on the GPU, %u parsed on the CPU (%u without a table or a piece, "
				"%u frame skipping, %u sorted on the CPU, %u the header pass leaves to the parse, %u might run out of room)\n",
				ta.decoded, ta.parsed, ta.why[TA_GPU_WHY_TABLE], ta.why[TA_GPU_WHY_PARSE], ta.why[TA_GPU_WHY_SORT],
				ta.why[TA_GPU_WHY_WALK], ta.why[TA_GPU_WHY_ROOM]);
		/* (every command that reads the contexts' data is done) */
		mtlc_finish();
		ta_set_gpu_processing(false);
		tactx_gpu_pool_detach();
		release_all();
	}
	memset(&ta, 0, sizeof(ta));
}

void mtl_ta_setup(bool wanted)
{
	if (ta.ready && !wanted)
		mtl_ta_term();
	if (!wanted)
		ta.failed = false;
	if (ta.ready || !wanted || ta.failed)
		return;
#ifndef MSB_FIRST	/* (the kernels read the blocks little-endian) */
	if (mtlc.stores && make())
	{
		ta.ready = true;
		NOTICE_LOG(RENDERER, "Metal: TA processing on the GPU (%u contexts of %u MB, %u KB of tables a frame)\n",
				PIECES + MORE_SLICES, ta.slice >> 20, (u32)(ta.table_bytes >> 10));
		return;
	}
#endif
	WARN_LOG(RENDERER, "Metal: TA processing stays on the CPU: %s\n", mtlc.stores ? "it could not be set up"
			: "this GPU has no indirect draws, or this system");
	release_all();
	memset(&ta, 0, sizeof(ta));
	ta.failed = true;
}

/* ---- The decode ---- */

static void bind(int at, void *buffer, size_t offset)
{
	mtl_span s;
	s.cpu = NULL;
	s.buffer = buffer;
	s.offset = offset;
	mtlc_set_kernel_buffer((u32)at, &s);
}

static void run(int kernel, u32 groups)
{
	if (groups != 0)
		mtlc_dispatch(ta.kernels[kernel - 1], groups, threads_of(kernel - 1));
}

/* as many workgroups as the frame's words at @at say */
static void run_counted(int kernel, u32 at)
{
	mtlc_dispatch_indirect(ta.kernels[kernel - 1], ta.buffers[B_FRM], (size_t)at * 4, threads_of(kernel - 1));
}

static bool record(TA_context *ctx, const TaGpuFrame *f)
{
	const u32 scan = (f->verts + TAG_SCAN_N - 1) / TAG_SCAN_N;
	const PolyParam *tr = TA_LIST_HEAD(ctx->rend.global_param_tr, PolyParam);
	const u32 trs = f->trd != 0 ? (u32)TA_LIST_USED(ctx->rend.global_param_tr, PolyParam) : 0;
	const float one = 1.f;
	mtl_span words, groups;
	u32 checks = 0, i;
	words = mtlc_ring_take(TAG_O_WORDS * 4);
	memset(&groups, 0, sizeof(groups));
	if (trs != 0)
		groups = mtlc_ring_take((size_t)trs * 4);
	if (words.cpu == NULL || (trs != 0 && groups.cpu == NULL))
		return false;
	/* fZ_max starts at 1, and the rest at nothing */
	memset(words.cpu, 0, TAG_O_WORDS * 4);
	memcpy(words.cpu, &one, 4);
	mtlc_copy_buffer(words.buffer, words.offset, ta.buffers[B_FRM], 0, TAG_O_WORDS * 4);
	if (f->slots != 0)
		mtlc_fill_buffer(ta.buffers[B_WORK], (size_t)ta.layout.words[9] * 4, (size_t)f->slots * 4, 0);
	if (f->trd != 0)
		mtlc_fill_buffer(ta.buffers[B_TRD], 0, (size_t)f->trd * TAG_C_WORDS * 4, 0);
	if (ta_gpu_sorted_indices() != 0)
	{
		checks = ta_gpu_prepass_checks();
		ta_gpu_sorted_write((u32 *)(void *)(ta.sorted + (size_t)ta.piece * ta.sorted_bytes));
	}
	for (i = 0; i < trs; i++)
		((u32 *)(void *)groups.cpu)[i] = tr[i].first;

	if (!mtlc_compute_begin())
		return false;
	bind(B_DATA, ta.buffers[B_DATA], (size_t)ctx->pool * ta.slice);
	bind(B_TAB, ta.buffers[B_TAB], (size_t)ta.piece * ta.table_bytes);
	for (i = B_VTX; i <= B_TRP; i++)
		bind((int)i, ta.buffers[i], 0);
	bind(B_SRT, ta.buffers[B_SRT], (size_t)ta.piece * ta.sorted_bytes);
	/* (each reads what the one before wrote: an encoder runs its dispatches in turn) */
	run(TAG_K_UNPACK, (f->verts + f->modtrig + 63) / 64);
	/* (before TAG_K_PROVOKE moves colours) */
	run(TAG_K_PREPASS, checks < 65535u ? checks : 65535u);
	run(TAG_K_COUNT, scan);
	run(TAG_K_COUNTSUM, 1);
	run(TAG_K_ENDS, scan);
	run_counted(TAG_K_SUMMARY, TAG_O_ARGS64);
	run_counted(TAG_K_GROUPS, TAG_O_ARGSCH);
	run(TAG_K_GROUPSUM, 1);
	run_counted(TAG_K_STATES, TAG_O_ARGSCH);
	run_counted(TAG_K_EMIT, TAG_O_ARGS64);
	run(TAG_K_FINISH, (f->slots + 63) / 64);
	run(TAG_K_SHADOW, f->shadows < 65535u ? f->shadows : 65535u);
	if (f->trd != 0)
		run_counted(TAG_K_TRDRAW, TAG_O_ARGS64);
	if (screen_height > 480)
		run_counted(TAG_K_BLEED, TAG_O_ARGS1);
	run_counted(TAG_K_PROVOKE, TAG_O_ARGS1);
	if (trs != 0)
	{
		mtlc_set_kernel_buffer(0, &groups);
		bind(1, ta.buffers[B_TRD], 0);
		bind(2, ta.buffers[B_IDX], 0);
		bind(3, ta.joined, 0);
		bind(4, ta.joined_commands, 0);
		run(KERNEL_JOIN + 1, trs);
	}
	return true;
}

static bool leave(u32 why)
{
	ta.parsed++;
	ta.why[why < TA_GPU_WHY_COUNT ? why : TA_GPU_WHY_WALK]++;
	return false;
}

bool mtl_ta_decode(TA_context *ctx, bool *drawn)
{
	TaGpuFrame f;
	int i;
	if (!ta.ready)
		return false;
	mtlc_look();
	tactx_gpu_done(mtlc.done);
	if (ctx->pool < 0 || ctx->rend.isRenderFramebuffer)
		return leave(TA_GPU_WHY_TABLE);
	for (i = 0; i < PIECES && (s32)(ta.piece_serial[i] - mtlc.done) > 0; i++)
		;
	if (i == PIECES)
		return leave(TA_GPU_WHY_TABLE);
	ta.piece = i;
	/* (sorted by strip, the polygons are sorted from the parse's vertices) */
	if (!ta_gpu_prepare(ctx, &ta.layout, ta.tables + (size_t)i * (ta.table_bytes / 4), (u32)(ta.table_bytes / 4), &f,
				TA_GPU_DRAW | TA_GPU_PROVOKE | TA_GPU_SHADOWS
				| (settings.pvr.Emulation.AlphaSortMode ? TA_GPU_NO_SORT : TA_GPU_SORT)))
		return leave(f.why);
	*drawn = f.rv;
	if (!f.rv)
		return true;
	if (!record(ctx, &f))
	{
		*drawn = false;
		return true;
	}
	ta.piece_serial[i] = mtlc.serial;
	ctx->gpu_serial = mtlc.serial;
	ta.decoded++;
	return true;
}

/* ---- The draws ---- */

bool mtl_ta_begin_render(mtl_span *constants)
{
	*constants = mtlc_ring_take(sizeof(mtl_vertex_constants));
	if (constants->cpu == NULL)
		return false;
	mtlc_copy_buffer(ta.buffers[B_FRM], TAG_O_ZSCALE * 4, constants->buffer,
			constants->offset + offsetof(mtl_vertex_constants, depth_scale), 4);
	return true;
}

void mtl_ta_geometry(mtl_span *vertices, mtl_span *indices, mtl_span *modvols, mtl_span *sorted)
{
	/* (these commands can be others than the decode's, and read its sorted indices) */
	ta.piece_serial[ta.piece] = mtlc.serial;
	memset(vertices, 0, sizeof(*vertices));
	*indices = *modvols = *sorted = *vertices;
	vertices->buffer = ta.buffers[B_VTX];
	indices->buffer = ta.buffers[B_IDX];
	modvols->buffer = ta.buffers[B_MOD];
	sorted->buffer = ta.buffers[B_SRT];
	sorted->offset = (size_t)ta.piece * ta.sorted_bytes;
}

void mtl_ta_draw(u32 first, bool again)
{
	mtlc_draw_indirect(ta.buffers[B_IDX], ta.buffers[B_CMD], (again ? ta.shadow_commands : 0) + (size_t)first * TAG_C_WORDS * 4);
}

void mtl_ta_draw_translucent(u32 poly)
{
	mtlc_draw_indirect(ta.joined, ta.joined_commands, (size_t)poly * TAG_C_WORDS * 4);
}
