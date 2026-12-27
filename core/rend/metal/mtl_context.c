/* See mtl_context.h.
 *
 * Metal has no C interface: this sends its objects their messages through
 * the Objective-C runtime, and links to that alone. The shaders are the AIR
 * in mtl_air.inc: there is no Metal source, and nothing is compiled from
 * any. Every pipeline state is made with the context, never at a draw.
 *
 * Command buffers keep what they use until they are done, so what is let go
 * of is let go of at once; but what the processor writes is written again
 * only once the commands that read it are done, which is asked of them and
 * not waited for. The three waits there are: mtlc_commands_wait(), for what the
 * game reads back; mtlc_render_room(), before a render the game may read, with
 * the GPU behind by all there is; and mtlc_finish(), as the renderer goes. */
/* (snprintf(), which a C89 compile of the C library's headers leaves out) */
#if !defined(_MSC_VER) && !defined(_DEFAULT_SOURCE)
#define _DEFAULT_SOURCE
#endif
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <TargetConditionals.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <libretro.h>
#include <libretro_metal.h>
#include "mtl_context.h"
#include "lr_contexts.h"
#include "mtl_hdr.h"
#include "rend/hdr/hdr_output.h"
#include "rend/TexCache.h"
#include "hw/pvr/Renderer_if.h"
#include "mtl_air.inc"

struct mtlc_context mtlc;

/* Of libdispatch, whose header has this only where the compiler has
 * blocks. Without a destructor the data is copied. */
extern id dispatch_data_create(const void *buffer, size_t size, void *queue, void *destructor);

typedef unsigned long mtl_uint;	/* NSUInteger */

/* From Metal's headers */
#define MTL_STORAGE_SHARED 0
#define MTL_STORAGE_PRIVATE 2
#define MTL_STORAGE_MEMORYLESS 3
#define MTL_USAGE_READ 1
#define MTL_USAGE_TARGET 4
#define MTL_TYPE_2D_MULTISAMPLE 4
#define MTL_TYPE_3D 7
#define MTL_VERTEX_FORMAT_UCHAR4 3
#define MTL_VERTEX_FORMAT_FLOAT2 29
#define MTL_VERTEX_FORMAT_FLOAT3 30
#define MTL_FACTOR_ONE 1
#define MTL_FACTOR_SOURCE_ALPHA 4
#define MTL_FACTOR_INV_SOURCE_ALPHA 5
#define MTL_FACTOR_BLEND_ALPHA 13
#define MTL_FACTOR_INV_BLEND_ALPHA 14
#define MTL_COMPARE_LESS_EQUAL 3
#define MTL_COMPARE_EQUAL 2
#define MTL_COMPARE_NOT_EQUAL 5
#define MTL_COMPARE_ALWAYS 7
#define MTL_OP_KEEP 0
#define MTL_OP_ZERO 1
#define MTL_OP_REPLACE 2
#define MTL_OP_INVERT 5
#define MTL_PRIMITIVE_TRIANGLE 3
#define MTL_PRIMITIVE_STRIP 4
#define MTL_INDEX_UINT32 1
#define MTL_LOAD_DONT_CARE 0
#define MTL_LOAD_LOAD 1
#define MTL_LOAD_CLEAR 2
#define MTL_STORE_DONT_CARE 0
#define MTL_STORE_STORE 1
#define MTL_STORE_RESOLVE 2
#define MTL_STATUS_COMPLETED 4
#define MTL_GPU_FAMILY_APPLE1 1001
/* The feature sets whose fragment functions write to buffers: iOS 10 on an
 * A9, tvOS 11 on an A10X, macOS 10.12 */
#define MTL_FEATURE_SET_IOS3_V2 7
#define MTL_FEATURE_SET_TVOS2_V1 30003
#define MTL_FEATURE_SET_MACOS1_V2 10001

typedef struct { mtl_uint width, height, depth; } mtl_size;
typedef struct { mtl_uint x, y, z; } mtl_origin;
typedef struct { mtl_uint x, y, width, height; } mtl_scissor;
typedef struct { mtl_uint location, length; } mtl_range;
typedef struct { double red, green, blue, alpha; } mtl_color;
typedef struct { double x, y, width, height, znear, zfar; } mtl_viewport;

/* where the shaders have them (tools/rend/gen_air.py) */
#define VERTEX_BUFFER_VERTICES 0
#define VERTEX_BUFFER_CONSTANTS 1
/* The same vertices again, for a polygon's colours and its texture's
 * coordinates: 16 bytes on it has its second volume's */
#define VERTEX_BUFFER_SHADING 2
#define SECOND_VOLUME (offsetof(Vertex, col1) - offsetof(Vertex, col))
#define FRAGMENT_BUFFER_CONSTANTS 0
#define FRAGMENT_BUFFER_POLY 1
#define TEXTURE_POLY 0
#define TEXTURE_FOG 2
#define TEXTURE_PALETTE 3

/* The vertices, indices and texels of three frames as large as they come */
#ifndef MTLC_RING_BYTES		/* (smaller in a build for tools/metal/mtl_small.sh) */
#define MTLC_RING_BYTES (24u << 20)
#endif
/* A frame of the screen is begun with this much of it free */
#define RING_LEAST(size) ((size) / 8)

/* ---- Messages, by what they take and return ---- */

/* What a frame sends, looked up once */
#define SELECTORS(S) \
	S(command_buffer, "commandBuffer") \
	S(render_encoder, "renderCommandEncoderWithDescriptor:") \
	S(blit_encoder, "blitCommandEncoder") \
	S(end_encoding, "endEncoding") \
	S(commit, "commit") \
	S(status, "status") \
	S(retain, "retain") \
	S(release, "release") \
	S(set_pipeline, "setRenderPipelineState:") \
	S(set_depth_state, "setDepthStencilState:") \
	S(set_stencil_ref, "setStencilReferenceValue:") \
	S(set_cull, "setCullMode:") \
	S(set_viewport, "setViewport:") \
	S(set_scissor, "setScissorRect:") \
	S(set_blend_color, "setBlendColorRed:green:blue:alpha:") \
	S(set_vertex_buffer, "setVertexBuffer:offset:atIndex:") \
	S(set_vertex_offset, "setVertexBufferOffset:atIndex:") \
	S(set_vertex_bytes, "setVertexBytes:length:atIndex:") \
	S(set_fragment_bytes, "setFragmentBytes:length:atIndex:") \
	S(set_fragment_buffer, "setFragmentBuffer:offset:atIndex:") \
	S(set_fragment_texture, "setFragmentTexture:atIndex:") \
	S(set_fragment_sampler, "setFragmentSamplerState:atIndex:") \
	S(draw, "drawPrimitives:vertexStart:vertexCount:") \
	S(draw_indexed, "drawIndexedPrimitives:indexCount:indexType:indexBuffer:indexBufferOffset:") \
	S(copy_to_texture, "copyFromBuffer:sourceOffset:sourceBytesPerRow:sourceBytesPerImage:sourceSize:" \
			"toTexture:destinationSlice:destinationLevel:destinationOrigin:") \
	S(copy_buffer, "copyFromBuffer:sourceOffset:toBuffer:destinationOffset:size:") \
	S(compute_encoder, "computeCommandEncoder") \
	S(set_kernel, "setComputePipelineState:") \
	S(set_kernel_buffer, "setBuffer:offset:atIndex:") \
	S(dispatch, "dispatchThreadgroups:threadsPerThreadgroup:") \
	S(dispatch_indirect, "dispatchThreadgroupsWithIndirectBuffer:indirectBufferOffset:threadsPerThreadgroup:") \
	S(draw_indirect, "drawIndexedPrimitives:indexType:indexBuffer:indexBufferOffset:indirectBuffer:indirectBufferOffset:") \
	S(fill_buffer, "fillBuffer:range:value:") \
	S(copy_to_buffer, "copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:" \
			"toBuffer:destinationOffset:destinationBytesPerRow:destinationBytesPerImage:")
#define SELECTOR(name, text) SEL name;
static struct { SELECTORS(SELECTOR) } sel;
#undef SELECTOR

/* objc_msgSend() goes on to the method with the arguments as they are: it
 * has to be called as what the method is, never as what it is declared. */
static void (*mtl_message)(void) = (void (*)(void))objc_msgSend;

static id tell(id object, SEL what)
{
	return ((id (*)(id, SEL))mtl_message)(object, what);
}

static id tell_id(id object, SEL what, id value)
{
	return ((id (*)(id, SEL, id))mtl_message)(object, what, value);
}

static void tell_uint(id object, SEL what, mtl_uint value)
{
	((void (*)(id, SEL, mtl_uint))mtl_message)(object, what, value);
}

static void tell_id_at(id object, SEL what, id value, mtl_uint index)
{
	((void (*)(id, SEL, id, mtl_uint))mtl_message)(object, what, value, index);
}

static void tell_bytes(id object, SEL what, const void *bytes, mtl_uint length, mtl_uint index)
{
	((void (*)(id, SEL, const void *, mtl_uint, mtl_uint))mtl_message)(object, what, bytes, length, index);
}

/* ...and by name, what is sent as things are made */
static id ask(id object, const char *name)
{
	return tell(object, sel_registerName(name));
}

static id ask_id(id object, const char *name, id value)
{
	return tell_id(object, sel_registerName(name), value);
}

static id ask_uint(id object, const char *name, mtl_uint value)
{
	return ((id (*)(id, SEL, mtl_uint))mtl_message)(object, sel_registerName(name), value);
}

static void set_uint(id object, const char *name, mtl_uint value)
{
	tell_uint(object, sel_registerName(name), value);
}

static void set_u32(id object, const char *name, uint32_t value)
{
	((void (*)(id, SEL, uint32_t))mtl_message)(object, sel_registerName(name), value);
}

static void set_bool(id object, const char *name, bool value)
{
	((void (*)(id, SEL, BOOL))mtl_message)(object, sel_registerName(name), value ? 1 : 0);
}

static void set_id(id object, const char *name, id value)
{
	((void (*)(id, SEL, id))mtl_message)(object, sel_registerName(name), value);
}

/* the caller's to release */
static id make(const char *name)
{
	return ask((id)objc_getClass(name), "new");
}

static bool answers(id object, const char *name)
{
	return ((BOOL (*)(id, SEL, SEL))mtl_message)(object, sel_registerName("respondsToSelector:"),
			sel_registerName(name)) != 0;
}

void mtlc_release(void **object)
{
	if (*object != NULL)
		tell((id)*object, sel_registerName("release"));
	*object = NULL;
}

static void let_go(id object)
{
	void *o = object;
	mtlc_release(&o);
}

static id pool;
static int pool_depth;

void mtlc_pool_begin(void)
{
	if (pool_depth++ == 0)
		pool = make("NSAutoreleasePool");
}

void mtlc_pool_end(void)
{
	if (--pool_depth == 0)
	{
		ask(pool, "drain");
		pool = NULL;
	}
}

static void say_error(const char *what, id error)
{
	id text = error != NULL ? ask(error, "localizedDescription") : NULL;
	const char *said = text != NULL ? (const char *)ask(text, "UTF8String") : NULL;
	WARN_LOG(RENDERER, "Metal: %s: %s\n", what, said != NULL ? said : "no reason given");
}

/* ---- Objects ---- */

static void *texture_make(u32 format, u32 width, u32 height, u32 levels, u32 samples, u32 storage, u32 usage)
{
	id desc;
	void *texture;
	/* (Metal ends the process on a size the GPU does not have) */
	if (width == 0 || height == 0 || width > mtlc.side_most || height > mtlc.side_most)
		return NULL;
	desc = make("MTLTextureDescriptor");
	set_uint(desc, "setPixelFormat:", format);
	set_uint(desc, "setWidth:", width);
	set_uint(desc, "setHeight:", height);
	set_uint(desc, "setMipmapLevelCount:", levels);
	if (samples > 1)
	{
		set_uint(desc, "setTextureType:", MTL_TYPE_2D_MULTISAMPLE);
		set_uint(desc, "setSampleCount:", samples);
	}
	set_uint(desc, "setStorageMode:", storage);
	set_uint(desc, "setUsage:", usage);
	texture = ask_id((id)mtlc.device, "newTextureWithDescriptor:", desc);
	let_go(desc);
	return texture;
}

void *mtlc_texture_new(u32 format, u32 width, u32 height, u32 levels, bool target)
{
	return texture_make(format, width, height, levels, 1, MTL_STORAGE_PRIVATE, MTL_USAGE_READ | (target ? MTL_USAGE_TARGET : 0));
}

void *mtlc_texture_cube_new(u32 format, u32 side)
{
	id desc = make("MTLTextureDescriptor");
	void *texture;
	set_uint(desc, "setTextureType:", MTL_TYPE_3D);
	set_uint(desc, "setPixelFormat:", format);
	set_uint(desc, "setWidth:", side);
	set_uint(desc, "setHeight:", side);
	set_uint(desc, "setDepth:", side);
	set_uint(desc, "setStorageMode:", MTL_STORAGE_PRIVATE);
	set_uint(desc, "setUsage:", MTL_USAGE_READ);
	texture = ask_id((id)mtlc.device, "newTextureWithDescriptor:", desc);
	let_go(desc);
	return texture;
}

void *mtlc_attachment_new(u32 format, u32 width, u32 height, u32 samples)
{
	return texture_make(format, width, height, 1, samples, mtlc.tiled ? MTL_STORAGE_MEMORYLESS : MTL_STORAGE_PRIVATE,
			MTL_USAGE_TARGET);
}

void *mtlc_attachment_kept_new(u32 format, u32 width, u32 height, u32 samples)
{
	return texture_make(format, width, height, 1, samples, MTL_STORAGE_PRIVATE, MTL_USAGE_TARGET | MTL_USAGE_READ);
}

void *mtlc_buffer_new(size_t bytes, u8 **cpu)
{
	void *buffer = ((id (*)(id, SEL, mtl_uint, mtl_uint))mtl_message)((id)mtlc.device,
			sel_registerName("newBufferWithLength:options:"), bytes, (mtl_uint)MTL_STORAGE_SHARED << 4);
	*cpu = buffer != NULL ? (u8 *)ask((id)buffer, "contents") : NULL;
	if (*cpu == NULL)
		mtlc_release(&buffer);
	return buffer;
}

void *mtlc_buffer_private(size_t bytes)
{
	return ((id (*)(id, SEL, mtl_uint, mtl_uint))mtl_message)((id)mtlc.device,
			sel_registerName("newBufferWithLength:options:"), bytes, (mtl_uint)MTL_STORAGE_PRIVATE << 4);
}

/* ---- Pipeline states ---- */

static void *function_make(const uint32_t *air, size_t bytes, const char *name)
{
	id error = NULL, function;
	id data = dispatch_data_create(air, bytes, NULL, NULL);
	id library = ((id (*)(id, SEL, id, id *))mtl_message)((id)mtlc.device, sel_registerName("newLibraryWithData:error:"),
			data, &error);
	let_go(data);
	if (library == NULL)
	{
		say_error(name, error);
		return NULL;
	}
	/* (every library has its one function under this name) */
	function = ask_id(library, "newFunctionWithName:", ((id (*)(id, SEL, const char *))mtl_message)(
				(id)objc_getClass("NSString"), sel_registerName("stringWithUTF8String:"), "main0"));
	let_go(library);
	if (function == NULL)
		WARN_LOG(RENDERER, "Metal: %s: no function in its library\n", name);
	return function;
}

static const struct
{
	const uint32_t *air;
	size_t bytes;
	const char *name;
	/* one with atomics again, as Metal 2.0 has it: Apple's compiler of today
	 * ends on those of Metal 1's AIR */
	const uint32_t *later;
	size_t later_bytes;
} air[MTL_FUNCTIONS] =
{
#define AIR(name) { air_##name, sizeof(air_##name), #name, NULL, 0 }
#define AIR_ATOMIC(name) { air_##name, sizeof(air_##name), #name, air_##name##_later, sizeof(air_##name##_later) }
		AIR(tri_vs), AIR(modvol_vs), AIR(quad_vs),
		AIR(flat_plain), AIR(flat_texture), AIR(flat_palette),
		AIR(smooth_plain), AIR(smooth_texture), AIR(smooth_palette),
		AIR(flat_plain_discard), AIR(flat_texture_discard), AIR(flat_palette_discard),
		AIR(smooth_plain_discard), AIR(smooth_texture_discard), AIR(smooth_palette_discard),
		AIR(any), AIR(any_discard), AIR(any_each), AIR(any_each_discard), AIR(any_once), AIR(any_once_discard),
		AIR(plain_prepass), AIR(texture_prepass), AIR(plain_prepass_each), AIR(texture_prepass_each),
		AIR(plain_prepass_once), AIR(texture_prepass_once),
		AIR(modvol_fs), AIR(quad_fs), AIR(writeout_fs),
		AIR(screen_vs), AIR(hdr_encode), AIR(hdr_linear), AIR(hdr_post),
		AIR(bloom_bright), AIR(bloom_blur), AIR(bloom_down), AIR(bloom_down_karis), AIR(bloom_up),
		AIR_ATOMIC(oit_keep), AIR_ATOMIC(oit_keep_each), AIR_ATOMIC(oit_xor), AIR_ATOMIC(oit_or),
		AIR_ATOMIC(oit_inclusion), AIR_ATOMIC(oit_exclusion),
		AIR(oit_blend), AIR(oit_blend_samples), AIR(oit_blend_each),
		AIR(texdec_fs),
		AIR_ATOMIC(ta_1_cs), AIR(ta_2_cs), AIR_ATOMIC(ta_3_cs), AIR(ta_4_cs), AIR(ta_5_cs), AIR(ta_6_cs),
		AIR_ATOMIC(ta_7_cs), AIR_ATOMIC(ta_8_cs),
		AIR_ATOMIC(ta_9_cs), AIR(ta_10_cs), AIR(ta_11_cs), AIR(ta_12_cs), AIR(ta_13_cs), AIR(ta_14_cs),
		AIR_ATOMIC(ta_15_cs), AIR(ta_join_cs)
#undef AIR_ATOMIC
#undef AIR
};

/* a function as this system is given it: macOS 10.13 and iOS 11 have Metal
 * 2.0, and with it what is asked for here */
static void *function_of(int i)
{
	if (air[i].later != NULL && answers((id)mtlc.device, "argumentBuffersSupport"))
		return function_make(air[i].later, air[i].later_bytes, air[i].name);
	return function_make(air[i].air, air[i].bytes, air[i].name);
}

static bool functions_make(void)
{
	bool made = true;	/* (every one is tried: the log says all that are refused) */
	int i;
	/* (the kernels are mtlc_kernel_new()'s) */
	for (i = 0; i < MTL_KS_TA; i++)
	{
		/* (SSAA's are only wanted with SSAA) */
		if ((i >= MTL_FS_ANY + 2 && i < MTL_FS_PREPASS) || (i >= MTL_FS_PREPASS + 2 && i < MTL_FS_MODVOL))
		{
			if (mtlc.samples == 1)
				continue;
		}
		/* (...and the HDR output's with that) */
		if (i > MTL_VS_SCREEN && i < MTL_FS_LISTS && mtlc.hdr_format == 0)
			continue;
		/* (...and the lists' with those: a system before them does not take them) */
		if (i >= MTL_FS_LISTS && i < MTL_FS_TEXDEC && (!mtlc.lists_on || ((i == MTL_FS_LISTS + MTL_LISTS_KEEP_EACH
							|| i >= MTL_FS_LISTS + MTL_LISTS_BLEND_SAMPLES) && mtlc.samples == 1)))
			continue;
		if (mtlc.functions[i] == NULL)
			mtlc.functions[i] = function_of(i);
		made = made && mtlc.functions[i] != NULL;
	}
	return made;
}

static void attribute(id layout, u32 location, u32 format, u32 offset, u32 buffer)
{
	id a = ask_uint(ask(layout, "attributes"), "objectAtIndexedSubscript:", location);
	set_uint(a, "setFormat:", format);
	set_uint(a, "setOffset:", offset);
	set_uint(a, "setBufferIndex:", buffer);
}

/* The vertices there are: polygons', their positions, the volumes', quads' */
enum { LAYOUT_POLY, LAYOUT_POSITION, LAYOUT_MODVOL, LAYOUT_QUAD, LAYOUT_NONE, LAYOUTS };

static id layout_of(int kind)
{
	static const u32 strides[LAYOUTS] = { sizeof(Vertex), sizeof(Vertex), 3 * sizeof(float), 5 * sizeof(float), 0 };
	id layout = ask((id)objc_getClass("MTLVertexDescriptor"), "vertexDescriptor");
	attribute(layout, 0, MTL_VERTEX_FORMAT_FLOAT3, 0, VERTEX_BUFFER_VERTICES);
	if (kind == LAYOUT_POLY)
	{
		attribute(layout, 1, MTL_VERTEX_FORMAT_UCHAR4, (u32)offsetof(Vertex, col), VERTEX_BUFFER_SHADING);
		attribute(layout, 2, MTL_VERTEX_FORMAT_UCHAR4, (u32)offsetof(Vertex, vtx_spc), VERTEX_BUFFER_SHADING);
		attribute(layout, 3, MTL_VERTEX_FORMAT_FLOAT2, (u32)offsetof(Vertex, u), VERTEX_BUFFER_SHADING);
	}
	else if (kind == LAYOUT_QUAD)
		attribute(layout, 1, MTL_VERTEX_FORMAT_FLOAT2, 3 * sizeof(float), VERTEX_BUFFER_VERTICES);
	set_uint(ask_uint(ask(layout, "layouts"), "objectAtIndexedSubscript:", VERTEX_BUFFER_VERTICES), "setStride:", strides[kind]);
	if (kind == LAYOUT_POLY)
		set_uint(ask_uint(ask(layout, "layouts"), "objectAtIndexedSubscript:", VERTEX_BUFFER_SHADING), "setStride:", strides[kind]);
	return layout;
}

/* The TSP's instructions as Metal's factors; the alpha's are the same, of
 * the alphas */
static u32 blend_factor(u32 instruction, bool source, bool alpha)
{
	switch (instruction)
	{
	case 0:
	case 1:
		return instruction;
	case 2:		/* the other colour */
	case 3:
		return (source ? 6 : 2) + (instruction & 1) + (alpha ? 2 : 0);
	case 4:
	case 5:
		return MTL_FACTOR_SOURCE_ALPHA + (instruction & 1);
	default:
		return 8 + (instruction & 1);
	}
}

/* What a pipeline state blends by: none, a polygon's instructions, or a
 * quad's; or draws no colour */
enum { STATE_DEPTH_ONLY = MTL_BLENDS, STATE_ALPHA, STATE_CONSTANT };

static bool pipeline_make(void **out, int vs, int fs, int layout, int blend, bool depth, u32 samples)
{
	id error = NULL, desc, color;
	if (*out != NULL)
		return true;
	desc = make("MTLRenderPipelineDescriptor");
	set_id(desc, "setVertexFunction:", (id)mtlc.functions[vs]);
	set_id(desc, "setFragmentFunction:", (id)mtlc.functions[fs]);
	if (layout != LAYOUT_NONE)
		set_id(desc, "setVertexDescriptor:", layout_of(layout));
	color = ask_uint(ask(desc, "colorAttachments"), "objectAtIndexedSubscript:", 0);
	set_uint(color, "setPixelFormat:", MTLC_RGBA8);
	if (depth)
	{
		set_uint(desc, "setDepthAttachmentPixelFormat:", MTLC_DEPTH_STENCIL);
		set_uint(desc, "setStencilAttachmentPixelFormat:", MTLC_DEPTH_STENCIL);
	}
	if (samples > 1)
		set_uint(desc, "setSampleCount:", samples);
	if (blend == STATE_DEPTH_ONLY)
		set_uint(color, "setWriteMask:", 0);
	else if (blend != MTL_BLEND_NONE)
	{
		u32 factors[2][2], i;	/* source and destination, colour and alpha */
		for (i = 0; i < 2; i++)
		{
			factors[0][i] = blend == STATE_ALPHA ? MTL_FACTOR_SOURCE_ALPHA : blend == STATE_CONSTANT ? MTL_FACTOR_BLEND_ALPHA
					: blend_factor((u32)blend >> 3, true, i != 0);
			factors[1][i] = blend == STATE_ALPHA ? MTL_FACTOR_INV_SOURCE_ALPHA : blend == STATE_CONSTANT ? MTL_FACTOR_INV_BLEND_ALPHA
					: blend_factor((u32)blend & 7, false, i != 0);
		}
		set_bool(color, "setBlendingEnabled:", true);
		set_uint(color, "setSourceRGBBlendFactor:", factors[0][0]);
		set_uint(color, "setSourceAlphaBlendFactor:", factors[0][1]);
		set_uint(color, "setDestinationRGBBlendFactor:", factors[1][0]);
		set_uint(color, "setDestinationAlphaBlendFactor:", factors[1][1]);
	}
	*out = ((id (*)(id, SEL, id, id *))mtl_message)((id)mtlc.device,
			sel_registerName("newRenderPipelineStateWithDescriptor:error:"), desc, &error);
	let_go(desc);
	if (*out == NULL)
	{
		char what[96];
		snprintf(what, sizeof(what), "a pipeline state (%s, %s, blend %d, %s depth, %u samples)", air[vs].name, air[fs].name,
				blend, depth ? "with" : "no", samples);
		say_error(what, error);
		return false;
	}
	mtlc.pipelines++;
	if (mtlc.commands != NULL)
		mtlc.pipelines_late++;
	return true;
}

void *mtlc_screen_pipeline(int fs, u32 format, bool added)
{
	id error = NULL, desc, color, state;
	desc = make("MTLRenderPipelineDescriptor");
	set_id(desc, "setVertexFunction:", (id)mtlc.functions[MTL_VS_SCREEN]);
	set_id(desc, "setFragmentFunction:", (id)mtlc.functions[fs]);
	color = ask_uint(ask(desc, "colorAttachments"), "objectAtIndexedSubscript:", 0);
	set_uint(color, "setPixelFormat:", format);
	if (added)
	{
		set_bool(color, "setBlendingEnabled:", true);
		set_uint(color, "setSourceRGBBlendFactor:", MTL_FACTOR_ONE);
		set_uint(color, "setSourceAlphaBlendFactor:", MTL_FACTOR_ONE);
		set_uint(color, "setDestinationRGBBlendFactor:", MTL_FACTOR_ONE);
		set_uint(color, "setDestinationAlphaBlendFactor:", MTL_FACTOR_ONE);
	}
	state = ((id (*)(id, SEL, id, id *))mtl_message)((id)mtlc.device,
			sel_registerName("newRenderPipelineStateWithDescriptor:error:"), desc, &error);
	let_go(desc);
	if (state == NULL)
	{
		char what[96];
		snprintf(what, sizeof(what), "a pipeline state (screen_vs, %s, format %u)", air[fs].name, format);
		say_error(what, error);
	}
	else
		mtlc.pipelines++;
	return state;
}

static bool fixed_make(u32 set, u32 samples)
{
	static const struct
	{
		u8 vs, fs, layout, blend, depth, ssaa;
	} fixed[MTL_FIXED_COUNT] =
	{
		{ MTL_VS_MODVOL, MTL_FS_MODVOL, LAYOUT_MODVOL, STATE_DEPTH_ONLY, 1, 1 },
		{ MTL_VS_MODVOL, MTL_FS_MODVOL, LAYOUT_POSITION, STATE_DEPTH_ONLY, 1, 1 },
		{ MTL_VS_MODVOL, MTL_FS_MODVOL, LAYOUT_POSITION, STATE_ALPHA, 1, 1 },
		{ MTL_VS_QUAD, MTL_FS_QUAD, LAYOUT_QUAD, MTL_BLEND_NONE, 1, 1 },
		{ MTL_VS_QUAD, MTL_FS_QUAD, LAYOUT_QUAD, STATE_ALPHA, 1, 0 },
		{ MTL_VS_QUAD, MTL_FS_QUAD, LAYOUT_QUAD, STATE_CONSTANT, 1, 0 },
		{ MTL_VS_QUAD, MTL_FS_QUAD, LAYOUT_QUAD, MTL_BLEND_NONE, 0, 0 },
		{ MTL_VS_QUAD, MTL_FS_QUAD, LAYOUT_QUAD, STATE_ALPHA, 0, 0 },
		{ MTL_VS_QUAD, MTL_FS_QUAD, LAYOUT_QUAD, STATE_CONSTANT, 0, 0 },
		{ MTL_VS_QUAD, MTL_FS_WRITEOUT, LAYOUT_QUAD, MTL_BLEND_NONE, 0, 0 }
	};
	bool made = true;
	int i;
	for (i = 0; i < MTL_FIXED_COUNT; i++)
		if ((set == 0 || fixed[i].ssaa) && !pipeline_make(&mtlc.fixed[set][i], fixed[i].vs, fixed[i].fs, fixed[i].layout,
					fixed[i].blend, fixed[i].depth != 0, samples))
			made = false;
	return made;
}

/* Every polygon there can be, at one rate */
static bool polys_make(int rate, u32 samples)
{
	bool made = true;
	int i, d;
	for (d = 0; d < 2; d++)
	{
		for (i = 0; i < MTL_BLENDS; i++)
			/* (not blended, and one sample a pixel, they have functions of their own) */
			if ((rate != MTL_RATE_SINGLE || i != MTL_BLEND_NONE) && !pipeline_make(&mtlc.polys[rate][d][i], MTL_VS_TRI,
						MTL_FS_ANY + d + 2 * rate, LAYOUT_POLY, i, true, samples))
				made = false;
		if (!pipeline_make(&mtlc.prepass[rate][d], MTL_VS_TRI, MTL_FS_PREPASS + d + 2 * rate, LAYOUT_POLY, STATE_DEPTH_ONLY,
					true, samples))
			made = false;
	}
	return made;
}

static bool pipelines_make(void)
{
	bool made = true;
	int i;
	for (i = 0; i < 12; i++)
		if (!pipeline_make(&mtlc.opaque[i], MTL_VS_TRI, MTL_FS_POLY + i, LAYOUT_POLY, MTL_BLEND_NONE, true, 1))
			made = false;
	made = polys_make(MTL_RATE_SINGLE, 1) && made;
	return fixed_make(0, 1) && made;
}

static void lists_drop(void)
{
	int i;
	for (i = 0; i < MTL_LISTS_COUNT; i++)
		mtlc_release(&mtlc.lists[i]);
	for (i = 0; i < 6; i++)
		mtlc_release(&mtlc.depth_only[i / 2][i % 2]);
}

static bool lists_make(void)
{
	const u32 samples = mtlc.samples;
	bool made = true;
	int i, d, rate;
	if (!functions_make())
		return false;
	/* (one sample a pixel with SSAA too: renders to textures have that) */
	for (rate = 0; rate < (samples > 1 ? 3 : 1); rate++)
		for (d = 0; d < 2; d++)
			made = pipeline_make(&mtlc.depth_only[rate][d], MTL_VS_TRI, MTL_FS_ANY + d + 2 * rate, LAYOUT_POLY, STATE_DEPTH_ONLY, true,
						rate == MTL_RATE_SINGLE ? 1 : samples) && made;
	if (samples > 1)
	{
		made = pipeline_make(&mtlc.lists[MTL_LISTS_KEEP_EACH], MTL_VS_TRI, MTL_FS_LISTS + MTL_LISTS_KEEP_EACH, LAYOUT_POLY,
					STATE_DEPTH_ONLY, true, samples) && made;
		made = pipeline_make(&mtlc.lists[MTL_LISTS_BLEND_SAMPLES], MTL_VS_SCREEN, MTL_FS_LISTS + MTL_LISTS_BLEND_SAMPLES,
					LAYOUT_NONE, MTL_BLEND_NONE, false, 1) && made;
		made = pipeline_make(&mtlc.lists[MTL_LISTS_BLEND_EACH], MTL_VS_SCREEN, MTL_FS_LISTS + MTL_LISTS_BLEND_EACH,
					LAYOUT_NONE, MTL_BLEND_NONE, false, samples) && made;
	}
	for (i = MTL_LISTS_XOR; i <= MTL_LISTS_EXCLUSION; i++)
		made = pipeline_make(&mtlc.lists[i], MTL_VS_MODVOL, MTL_FS_LISTS + i, LAYOUT_MODVOL, STATE_DEPTH_ONLY, false, 1) && made;
	made = pipeline_make(&mtlc.lists[MTL_LISTS_KEEP], MTL_VS_TRI, MTL_FS_LISTS + MTL_LISTS_KEEP, LAYOUT_POLY, STATE_DEPTH_ONLY,
				true, 1) && made;
	return pipeline_make(&mtlc.lists[MTL_LISTS_BLEND], MTL_VS_SCREEN, MTL_FS_LISTS + MTL_LISTS_BLEND, LAYOUT_NONE, MTL_BLEND_NONE,
				false, 1) && made;
}

bool mtlc_lists_set(bool on)
{
	mtlc.lists_on = on && mtlc.stores;
	if (mtlc.lists_on && lists_make())
		return true;
	lists_drop();
	mtlc.lists_on = false;
	return !on;
}

static void samples_drop(void)
{
	int r, d, i;
	for (r = MTL_RATE_EACH; r <= MTL_RATE_ONCE; r++)
		for (d = 0; d < 2; d++)
		{
			for (i = 0; i < MTL_BLENDS; i++)
				mtlc_release(&mtlc.polys[r][d][i]);
			mtlc_release(&mtlc.prepass[r][d]);
		}
	for (i = 0; i < MTL_FIXED_COUNT; i++)
		mtlc_release(&mtlc.fixed[1][i]);
	lists_drop();	/* (made again for what there is then: mtlc_lists_set()) */
}

bool mtlc_samples_set(u32 samples)
{
	if (mtlc.samples == samples)
		return true;
	samples_drop();
	mtlc.samples = samples;
	if (samples == 1 || (functions_make() && polys_make(MTL_RATE_EACH, samples) && polys_make(MTL_RATE_ONCE, samples)
				&& fixed_make(1, samples)))
		return true;
	samples_drop();
	mtlc.samples = 1;
	return false;
}

/* ---- Depth, stencil and samplers ---- */

/* The compare and what it reads, what is written, and the operations where
 * the stencil test fails, where the depth test does, and where both pass
 * (rend/shadows.h) */
static const struct
{
	u8 compare, read, write, fail, depth_fail, pass;
} stencils[MTL_STENCILS] =
{
	{ MTL_COMPARE_ALWAYS, 0, 0, MTL_OP_KEEP, MTL_OP_KEEP, MTL_OP_KEEP },
	{ MTL_COMPARE_ALWAYS, 0, 0x80, MTL_OP_KEEP, MTL_OP_KEEP, MTL_OP_REPLACE },
	{ MTL_COMPARE_ALWAYS, 2, 2, MTL_OP_KEEP, MTL_OP_KEEP, MTL_OP_REPLACE },
	{ MTL_COMPARE_ALWAYS, 0, 2, MTL_OP_KEEP, MTL_OP_KEEP, MTL_OP_INVERT },
	{ MTL_COMPARE_LESS_EQUAL, 3, 3, MTL_OP_ZERO, MTL_OP_ZERO, MTL_OP_REPLACE },
	{ MTL_COMPARE_EQUAL, 3, 3, MTL_OP_ZERO, MTL_OP_ZERO, MTL_OP_KEEP },
	{ MTL_COMPARE_EQUAL, 0xC1, 0x43, MTL_OP_ZERO, MTL_OP_ZERO, MTL_OP_ZERO },
	{ MTL_COMPARE_EQUAL, 0x81, 0x40, MTL_OP_KEEP, MTL_OP_KEEP, MTL_OP_REPLACE },
	{ MTL_COMPARE_EQUAL, 0xC1, 0x40, MTL_OP_KEEP, MTL_OP_KEEP, MTL_OP_INVERT },
	{ MTL_COMPARE_NOT_EQUAL, 0xff, 0, MTL_OP_KEEP, MTL_OP_KEEP, MTL_OP_KEEP },
	{ MTL_COMPARE_EQUAL, 0xff, 0, MTL_OP_KEEP, MTL_OP_KEEP, MTL_OP_KEEP }
};

/* (the ISP's depth modes are Metal's compare functions, by their numbers) */
static bool depth_states_make(void)
{
	u32 compare, write, stencil;
	for (stencil = 0; stencil < MTL_STENCILS; stencil++)
	{
		id face = make("MTLStencilDescriptor");
		bool made = true;
		set_uint(face, "setStencilCompareFunction:", stencils[stencil].compare);
		set_uint(face, "setStencilFailureOperation:", stencils[stencil].fail);
		set_uint(face, "setDepthFailureOperation:", stencils[stencil].depth_fail);
		set_uint(face, "setDepthStencilPassOperation:", stencils[stencil].pass);
		set_u32(face, "setReadMask:", stencils[stencil].read);
		set_u32(face, "setWriteMask:", stencils[stencil].write);
		for (compare = 0; made && compare < 8; compare++)
			for (write = 0; made && write < 2; write++)
			{
				id desc = make("MTLDepthStencilDescriptor");
				set_uint(desc, "setDepthCompareFunction:", compare);
				set_bool(desc, "setDepthWriteEnabled:", write != 0);
				if (stencil != MTL_STENCIL_NONE)
				{
					set_id(desc, "setFrontFaceStencil:", face);
					set_id(desc, "setBackFaceStencil:", face);
				}
				mtlc.depth_states[compare][write][stencil] = ask_id((id)mtlc.device, "newDepthStencilStateWithDescriptor:", desc);
				let_go(desc);
				made = mtlc.depth_states[compare][write][stencil] != NULL;
			}
		let_go(face);
		if (!made)
			return false;
	}
	return true;
}

static bool samplers_make(void)
{
	/* a texture's axis clamped, flipped, repeated */
	static const u8 modes[3] = { 0, 3, 2 };
	int i;
	for (i = 0; i < MTLC_SAMPLERS; i++)
	{
		const int filter = i / 9;	/* nearest, or linear at 1 to 16 */
		id desc = make("MTLSamplerDescriptor");
		if (i < MTLC_POLY_SAMPLERS)
		{
			set_uint(desc, "setMinFilter:", filter != 0);
			set_uint(desc, "setMagFilter:", filter != 0);
			set_uint(desc, "setMipFilter:", 1);		/* nearest */
			set_uint(desc, "setSAddressMode:", modes[i % 9 / 3]);
			set_uint(desc, "setTAddressMode:", modes[i % 3]);
			if (filter > 1)
				set_uint(desc, "setMaxAnisotropy:", (mtl_uint)1 << (filter - 1));
		}
		else
		{
			set_uint(desc, "setMinFilter:", i != MTLC_SAMPLER_POINT);
			set_uint(desc, "setMagFilter:", i != MTLC_SAMPLER_POINT);
			if (i == MTLC_SAMPLER_WRAP)
			{
				set_uint(desc, "setSAddressMode:", modes[2]);
				set_uint(desc, "setTAddressMode:", modes[2]);
			}
		}
		mtlc.samplers[i] = ask_id((id)mtlc.device, "newSamplerStateWithDescriptor:", desc);
		let_go(desc);
		if (mtlc.samplers[i] == NULL)
			return false;
	}
	return true;
}

static u32 axis(u32 clamp, u32 flip)
{
	return clamp ? 0 : flip ? 1 : 2;
}

u32 mtlc_poly_sampler(u32 tsp)
{
	u32 filter = 0;
	if (TAW_GET(tsp, TSP_FilterMode) != 0)
		for (filter = 1; filter < 5 && settings.rend.AnisotropicFiltering > (1 << (filter - 1)); filter++)
			;
	return (filter * 3 + axis(TAW_GET(tsp, TSP_ClampU), TAW_GET(tsp, TSP_FlipU))) * 3
			+ axis(TAW_GET(tsp, TSP_ClampV), TAW_GET(tsp, TSP_FlipV));
}

float mtlc_poly_bias(u32 tsp)
{
	return D_Adjust_LoD_Bias[TAW_GET(tsp, TSP_MipMapD)];
}

/* ---- Commands ---- */

/* What is done, in the order it was submitted */
static void flights_look(void)
{
	while (mtlc.flight_count != 0)
	{
		mtl_flight *f = &mtlc.flights[mtlc.flight_first];
		if (((mtl_uint (*)(id, SEL))mtl_message)((id)f->commands, sel.status) < MTL_STATUS_COMPLETED)
			break;
		mtlc_release(&f->commands);
		mtlc.ring_tail = f->ring_end;
		mtlc.done = f->serial;
		mtlc.flight_first = (mtlc.flight_first + 1) % MTLC_FLIGHTS;
		mtlc.flight_count--;
	}
}

static void commands_wait(void *commands)
{
	ask((id)commands, "waitUntilCompleted");
}

bool mtlc_frame_room(void)
{
	u32 i, frames = 0;
	flights_look();
	for (i = 0; i < mtlc.flight_count; i++)
		frames += mtlc.flights[(mtlc.flight_first + i) % MTLC_FLIGHTS].screen;
	if (frames <= mtlc.indexes && mtlc.flight_count < MTLC_FLIGHTS - 4
			&& mtlc.ring_size - (mtlc.ring_head - mtlc.ring_tail) >= RING_LEAST(mtlc.ring_size))
		return true;
	mtlc.frames_left++;
	return false;
}

void mtlc_render_room(void)
{
	flights_look();
	while (mtlc.flight_count >= MTLC_FLIGHTS - 4)
	{
		mtlc.waits++;
		commands_wait(mtlc.flights[mtlc.flight_first].commands);
		flights_look();
	}
}

bool mtlc_begin(void)
{
	id commands;
	if (mtlc.commands != NULL)
		return true;
	if (mtlc.device == NULL)
		return false;
	commands = tell((id)mtlc.queue, sel.command_buffer);
	if (commands == NULL)
		return false;
	mtlc.commands = tell(commands, sel.retain);
	mtlc.slice = -1;
	return true;
}

static void encoders_end(void)
{
	void **encoder = mtlc.render != NULL ? &mtlc.render : mtlc.compute != NULL ? &mtlc.compute : &mtlc.blit;
	if (*encoder == NULL)
		return;
	tell((id)*encoder, sel.end_encoding);
	mtlc_release(encoder);
}

static void submit(bool screen, bool read)
{
	mtl_flight *f;
	if (mtlc.commands == NULL)
		return;
	encoders_end();
	tell((id)mtlc.commands, sel.commit);
	/* (room for it was seen to: mtlc_frame_room(), mtlc_render_room(). A
	 * reading back or two may come between.) */
	if (mtlc.flight_count == MTLC_FLIGHTS)
	{
		mtlc.waits++;
		commands_wait(mtlc.flights[mtlc.flight_first].commands);
		flights_look();
	}
	f = &mtlc.flights[(mtlc.flight_first + mtlc.flight_count++) % MTLC_FLIGHTS];
	f->commands = mtlc.commands;
	/* (a read back can come between memory being taken and its use being
	 * recorded: it lets go of no more than the commands before it did) */
	if (!read)
		mtlc.ring_submitted = mtlc.ring_head;
	f->ring_end = mtlc.ring_submitted;
	f->serial = mtlc.serial++;
	f->slice = mtlc.slice;
	f->screen = screen;
	mtlc.commands = NULL;
	mtlc.slice = -1;
}

void mtlc_submit(bool screen)
{
	submit(screen, false);
}

void mtlc_submit_read(void)
{
	submit(false, true);
}

void mtlc_finish(void)
{
	mtlc_submit(false);
	if (mtlc.flight_count != 0)
		commands_wait(mtlc.flights[(mtlc.flight_first + mtlc.flight_count - 1) % MTLC_FLIGHTS].commands);
	while (mtlc.flight_count != 0)
	{
		commands_wait(mtlc.flights[mtlc.flight_first].commands);
		flights_look();
	}
}

void *mtlc_commands_keep(void)
{
	if (mtlc.flight_count == 0)
		return NULL;
	return tell((id)mtlc.flights[(mtlc.flight_first + mtlc.flight_count - 1) % MTLC_FLIGHTS].commands, sel.retain);
}

bool mtlc_commands_wait(void **commands)
{
	bool done;
	if (*commands == NULL)
		return false;
	commands_wait(*commands);
	done = ((mtl_uint (*)(id, SEL))mtl_message)((id)*commands, sel.status) == MTL_STATUS_COMPLETED;
	mtlc_release(commands);
	return done;
}

/* (at a constant buffer's alignment on every system, and a texel's of any size) */
#define RING_ALIGN 256u

mtl_span mtlc_ring_take(size_t bytes)
{
	mtl_span s;
	u64 at = (mtlc.ring_head + RING_ALIGN - 1) & ~(u64)(RING_ALIGN - 1);
	memset(&s, 0, sizeof(s));
	if (!mtlc_begin() || bytes == 0)
		return s;
	if (at % mtlc.ring_size + bytes > mtlc.ring_size)
		at = (at / mtlc.ring_size + 1) * mtlc.ring_size;
	if (bytes <= mtlc.ring_size && at + bytes - mtlc.ring_tail > mtlc.ring_size)
		flights_look();
	if (bytes > mtlc.ring_size || at + bytes - mtlc.ring_tail > mtlc.ring_size)
	{
		/* A frame with more textures new to it than the ring has room for,
		 * or one larger than any of the console's (a replaced one). It is
		 * drawn all the same: memory for these alone, which goes with the
		 * commands that read it. */
		s.buffer = mtlc_buffer_new(bytes, &s.cpu);
		if (s.buffer == NULL)
		{
			WARN_LOG(RENDERER, "Metal: no memory for %u bytes of a frame's\n", (u32)bytes);
			return s;
		}
		mtlc.buffers_late++;
		/* (the outermost pool's to release: the commands have it by then) */
		ask((id)s.buffer, "autorelease");
		return s;
	}
	mtlc.ring_head = at + bytes;
	at %= mtlc.ring_size;
	s.cpu = mtlc.ring_cpu + at;
	s.buffer = mtlc.ring;
	s.offset = (size_t)at;
	return s;
}

int mtlc_slice_free(u32 slices)
{
	u32 used = 0, i;
	flights_look();
	for (i = 0; i < mtlc.flight_count; i++)
	{
		const int slice = mtlc.flights[(mtlc.flight_first + i) % MTLC_FLIGHTS].slice;
		if (slice >= 0)
			used |= 1u << slice;
	}
	for (i = 0; i < slices; i++)
		if (!(used & (1u << i)))
			return (int)i;
	return -1;
}

void mtlc_slice_use(int slice)
{
	mtlc.slice = slice;
}

static id blit_encoder(void)
{
	if (!mtlc_begin())
		return NULL;
	if (mtlc.blit == NULL)
	{
		encoders_end();
		mtlc.blit = tell(tell((id)mtlc.commands, sel.blit_encoder), sel.retain);
	}
	return (id)mtlc.blit;
}

static mtl_size size_of(u32 width, u32 height)
{
	mtl_size s;
	s.width = width;
	s.height = height;
	s.depth = 1;
	return s;
}

static mtl_origin origin_of(u32 x, u32 y)
{
	mtl_origin o;
	o.x = x;
	o.y = y;
	o.z = 0;
	return o;
}

void mtlc_copy_to_texture(void *texture, u32 level, u32 x, u32 y, u32 width, u32 height,
		const mtl_span *from, size_t at, u32 pitch, u32 rows)
{
	id blit = blit_encoder();
	if (blit == NULL)
		return;
	((void (*)(id, SEL, id, mtl_uint, mtl_uint, mtl_uint, mtl_size, id, mtl_uint, mtl_uint, mtl_origin))mtl_message)(
			blit, sel.copy_to_texture, (id)from->buffer, from->offset + at, pitch, (mtl_uint)pitch * rows,
			size_of(width, height), (id)texture, 0, level, origin_of(x, y));
}

void mtlc_copy_to_cube(void *texture, u32 side, const mtl_span *from, u32 pitch)
{
	id blit = blit_encoder();
	mtl_size size = size_of(side, side);
	if (blit == NULL)
		return;
	size.depth = side;
	((void (*)(id, SEL, id, mtl_uint, mtl_uint, mtl_uint, mtl_size, id, mtl_uint, mtl_uint, mtl_origin))mtl_message)(
			blit, sel.copy_to_texture, (id)from->buffer, from->offset, pitch, (mtl_uint)pitch * side,
			size, (id)texture, 0, 0, origin_of(0, 0));
}

void mtlc_copy_to_buffer(void *texture, u32 x, u32 y, u32 width, u32 height, void *buffer)
{
	id blit = blit_encoder();
	if (blit == NULL)
		return;
	((void (*)(id, SEL, id, mtl_uint, mtl_uint, mtl_origin, mtl_size, id, mtl_uint, mtl_uint, mtl_uint))mtl_message)(
			blit, sel.copy_to_buffer, (id)texture, 0, 0, origin_of(x, y), size_of(width, height),
			(id)buffer, 0, (mtl_uint)width * 4, (mtl_uint)width * height * 4);
}

void mtlc_copy_buffer(void *from, size_t at, void *to, size_t to_at, size_t bytes)
{
	id blit = blit_encoder();
	if (blit != NULL)
		((void (*)(id, SEL, id, mtl_uint, id, mtl_uint, mtl_uint))mtl_message)(blit, sel.copy_buffer, (id)from, at, (id)to, to_at, bytes);
}

void mtlc_fill_buffer(void *buffer, size_t at, size_t bytes, u8 value)
{
	id blit = blit_encoder();
	mtl_range all;
	all.location = at;
	all.length = bytes;
	if (blit != NULL)
		((void (*)(id, SEL, id, mtl_range, uint8_t))mtl_message)(blit, sel.fill_buffer, (id)buffer, all, value);
}

void mtlc_look(void)
{
	flights_look();
}

u32 mtlc_flight_slot(void)
{
	return (mtlc.flight_first + mtlc.flight_count) % MTLC_FLIGHTS;
}

/* ---- Kernels ---- */

void *mtlc_kernel_new(int function, u32 threads)
{
	id error = NULL, state;
	void *f = function_of(function);
	if (f == NULL)
		return NULL;
	state = ((id (*)(id, SEL, id, id *))mtl_message)((id)mtlc.device,
			sel_registerName("newComputePipelineStateWithFunction:error:"), (id)f, &error);
	mtlc_release(&f);
	if (state == NULL)
	{
		say_error(air[function].name, error);
		return NULL;
	}
	mtlc.pipelines++;
	if (((mtl_uint (*)(id, SEL))mtl_message)(state, sel_registerName("maxTotalThreadsPerThreadgroup")) < threads)
	{
		WARN_LOG(RENDERER, "Metal: %s: no workgroups of %u threads\n", air[function].name, threads);
		let_go(state);
		return NULL;
	}
	return state;
}

bool mtlc_compute_begin(void)
{
	if (!mtlc_begin())
		return false;
	encoders_end();
	mtlc.compute = tell((id)mtlc.commands, sel.compute_encoder);
	if (mtlc.compute == NULL)
		return false;
	tell((id)mtlc.compute, sel.retain);
	return true;
}

void mtlc_set_kernel_buffer(u32 index, const mtl_span *span)
{
	((void (*)(id, SEL, id, mtl_uint, mtl_uint))mtl_message)((id)mtlc.compute, sel.set_kernel_buffer,
			(id)span->buffer, span->offset, index);
}

static mtl_size row_of(u32 width)
{
	mtl_size s;
	s.width = width;
	s.height = s.depth = 1;
	return s;
}

void mtlc_dispatch(const void *kernel, u32 groups, u32 threads)
{
	tell_id((id)mtlc.compute, sel.set_kernel, (id)kernel);
	((void (*)(id, SEL, mtl_size, mtl_size))mtl_message)((id)mtlc.compute, sel.dispatch, row_of(groups), row_of(threads));
}

void mtlc_dispatch_indirect(const void *kernel, void *buffer, size_t at, u32 threads)
{
	tell_id((id)mtlc.compute, sel.set_kernel, (id)kernel);
	((void (*)(id, SEL, id, mtl_uint, mtl_size))mtl_message)((id)mtlc.compute, sel.dispatch_indirect, (id)buffer, at, row_of(threads));
}

/* ---- A pass ---- */

static id attachment_of(id desc, const char *which, void *texture, mtl_uint load, mtl_uint store)
{
	id a = ask(desc, which);
	set_id(a, "setTexture:", (id)texture);
	set_uint(a, "setLoadAction:", load);
	set_uint(a, "setStoreAction:", store);
	return a;
}

bool mtlc_pass_begin(const mtl_target *t)
{
	id desc, color;
	int all[4];
	if (!mtlc_begin())
		return false;
	encoders_end();
	desc = ask((id)objc_getClass("MTLRenderPassDescriptor"), "renderPassDescriptor");
	color = ask_uint(ask(desc, "colorAttachments"), "objectAtIndexedSubscript:", 0);
	set_id(color, "setTexture:", (id)t->color);
	if (t->level != 0)
		set_uint(color, "setLevel:", t->level);
	set_uint(color, "setLoadAction:", t->load == MTLC_LOAD_CLEAR ? MTL_LOAD_CLEAR : t->load == MTLC_LOAD_KEEP
			? MTL_LOAD_LOAD : MTL_LOAD_DONT_CARE);
	if (t->load == MTLC_LOAD_CLEAR)
	{
		mtl_color c;
		c.red = t->clear[0];
		c.green = t->clear[1];
		c.blue = t->clear[2];
		c.alpha = t->clear[3];
		((void (*)(id, SEL, mtl_color))mtl_message)(color, sel_registerName("setClearColor:"), c);
	}
	if (t->resolve != NULL)
		set_id(color, "setResolveTexture:", (id)t->resolve);
	set_uint(color, "setStoreAction:", t->resolve != NULL ? MTL_STORE_RESOLVE : MTL_STORE_STORE);
	if (t->depth != NULL)
	{
		const mtl_uint load = t->depth_kept ? MTL_LOAD_LOAD : MTL_LOAD_CLEAR;
		const mtl_uint store = t->depth_leave ? MTL_STORE_STORE : MTL_STORE_DONT_CARE;
		id a = attachment_of(desc, "depthAttachment", t->depth, load, store);
		((void (*)(id, SEL, double))mtl_message)(a, sel_registerName("setClearDepth:"), 0.0);
		a = attachment_of(desc, "stencilAttachment", t->depth, load, store);
		set_u32(a, "setClearStencil:", 0);
	}
	mtlc.render = tell_id((id)mtlc.commands, sel.render_encoder, desc);
	if (mtlc.render == NULL)
		return false;
	tell((id)mtlc.render, sel.retain);
	mtlc.pass_depth = t->depth != NULL;
	mtlc.pass_samples = t->resolve != NULL || t->samples_leave;
	/* (an encoder begins with nothing bound) */
	memset(&mtlc.bound, 0, sizeof(mtlc.bound));
	mtlc.bound.vertices = MTL_VERTICES_NONE;
	mtlc.view_width = t->width;
	mtlc.view_height = t->height;
	all[0] = all[1] = 0;
	all[2] = (int)t->width;
	all[3] = (int)t->height;
	mtlc_set_view(t->width, t->height);
	mtlc_set_scissor(all);
	/* The ISP culls by the way round on the screen */
	set_uint((id)mtlc.render, "setFrontFacingWinding:", 1);	/* counter-clockwise */
	return true;
}

void mtlc_pass_end(void)
{
	if (mtlc.render != NULL)
		encoders_end();
}

void mtlc_set_view(u32 width, u32 height)
{
	mtl_viewport v;
	v.x = v.y = v.znear = 0.0;
	v.width = width;
	v.height = height;
	v.zfar = 1.0;
	((void (*)(id, SEL, mtl_viewport))mtl_message)((id)mtlc.render, sel.set_viewport, v);
	mtlc.view_width = width;
	mtlc.view_height = height;
}

bool mtlc_set_scissor(const int *rect)
{
	int r[4];
	r[0] = rect[0] > 0 ? rect[0] : 0;
	r[1] = rect[1] > 0 ? rect[1] : 0;
	r[2] = rect[2] < (int)mtlc.view_width ? rect[2] : (int)mtlc.view_width;
	r[3] = rect[3] < (int)mtlc.view_height ? rect[3] : (int)mtlc.view_height;
	if (r[2] <= r[0] || r[3] <= r[1])
		return false;
	if (memcmp(r, mtlc.bound.scissor, sizeof(r)))
	{
		mtl_scissor s;
		s.x = (mtl_uint)r[0];
		s.y = (mtl_uint)r[1];
		s.width = (mtl_uint)(r[2] - r[0]);
		s.height = (mtl_uint)(r[3] - r[1]);
		((void (*)(id, SEL, mtl_scissor))mtl_message)((id)mtlc.render, sel.set_scissor, s);
		memcpy(mtlc.bound.scissor, r, sizeof(r));
	}
	return true;
}

void mtlc_set_geometry(const mtl_span *vertices, const mtl_span *modvols, const mtl_span *indices)
{
	mtlc.vertices[MTL_VERTICES_MAIN] = *vertices;
	mtlc.vertices[MTL_VERTICES_MODVOL] = *modvols;
	mtlc.indices = *indices;
	mtlc.bound.vertices = MTL_VERTICES_NONE;
	mtlc.bound.shading = false;
}

void mtlc_set_frame(const mtl_vertex_constants *vertex, const mtl_fragment_constants *fragment, void *fog, void *palette)
{
	id e = (id)mtlc.render;
	id point = (id)mtlc.samplers[MTLC_SAMPLER_POINT];
	tell_bytes(e, sel.set_vertex_bytes, vertex, sizeof(*vertex), VERTEX_BUFFER_CONSTANTS);
	tell_bytes(e, sel.set_fragment_bytes, fragment, sizeof(*fragment), FRAGMENT_BUFFER_CONSTANTS);
	tell_id_at(e, sel.set_fragment_texture, (id)fog, TEXTURE_FOG);
	tell_id_at(e, sel.set_fragment_sampler, point, TEXTURE_FOG);
	tell_id_at(e, sel.set_fragment_texture, (id)palette, TEXTURE_PALETTE);
	tell_id_at(e, sel.set_fragment_sampler, point, TEXTURE_PALETTE);
}

void mtlc_set_pipeline(const void *pipeline)
{
	if (mtlc.bound.pipeline == pipeline)
		return;
	tell_id((id)mtlc.render, sel.set_pipeline, (id)pipeline);
	mtlc.bound.pipeline = pipeline;
}

void mtlc_set_vertices(int kind)
{
	const mtl_span *v = &mtlc.vertices[kind];
	if (mtlc.bound.vertices == kind)
		return;
	((void (*)(id, SEL, id, mtl_uint, mtl_uint))mtl_message)((id)mtlc.render, sel.set_vertex_buffer,
			(id)v->buffer, v->offset, VERTEX_BUFFER_VERTICES);
	if (kind == MTL_VERTICES_MAIN && !mtlc.bound.shading)
	{
		((void (*)(id, SEL, id, mtl_uint, mtl_uint))mtl_message)((id)mtlc.render, sel.set_vertex_buffer,
				(id)v->buffer, v->offset, VERTEX_BUFFER_SHADING);
		mtlc.bound.shading = true;
		mtlc.bound.second = false;
	}
	mtlc.bound.vertices = kind;
}

typedef char mtl_second_volume_is_as_the_first[offsetof(Vertex, spc1) - offsetof(Vertex, vtx_spc) == SECOND_VOLUME
		&& offsetof(Vertex, u1) - offsetof(Vertex, u) == SECOND_VOLUME ? 1 : -1];

void mtlc_set_second(bool second)
{
	if (mtlc.bound.second == second)
		return;
	((void (*)(id, SEL, mtl_uint, mtl_uint))mtl_message)((id)mtlc.render, sel.set_vertex_offset,
			mtlc.vertices[MTL_VERTICES_MAIN].offset + (second ? SECOND_VOLUME : 0), VERTEX_BUFFER_SHADING);
	mtlc.bound.second = second;
}

/* The ISP's culling mode 0 or 1: none; 2: faces that go round
 * counter-clockwise on the screen; 3: clockwise ones */
void mtlc_set_cull(int mode)
{
	const int cull = mode < 2 ? 0 : mode - 1;	/* none, front, back */
	if (mtlc.bound.cull == cull)
		return;
	tell_uint((id)mtlc.render, sel.set_cull, (mtl_uint)cull);
	mtlc.bound.cull = cull;
}

void mtlc_set_depth_stencil(bool write, u32 compare, int stencil, u32 reference)
{
	const void *state = mtlc.depth_states[compare & 7][write ? 1 : 0][stencil];
	if (mtlc.bound.depth_state != state)
	{
		tell_id((id)mtlc.render, sel.set_depth_state, (id)state);
		mtlc.bound.depth_state = state;
	}
	if (stencil != MTL_STENCIL_NONE && mtlc.bound.stencil_ref != reference)
	{
		((void (*)(id, SEL, uint32_t))mtl_message)((id)mtlc.render, sel.set_stencil_ref, reference);
		mtlc.bound.stencil_ref = reference;
	}
}

void mtlc_set_poly(const mtl_poly_constants *constants)
{
	if (mtlc.bound.poly_valid && !memcmp(constants, &mtlc.bound.poly, sizeof(*constants)))
		return;
	tell_bytes((id)mtlc.render, sel.set_fragment_bytes, constants, sizeof(*constants), FRAGMENT_BUFFER_POLY);
	mtlc.bound.poly = *constants;
	mtlc.bound.poly_valid = true;
}

void mtlc_set_texture(void *texture, u32 sampler)
{
	if (mtlc.bound.texture != texture)
	{
		tell_id_at((id)mtlc.render, sel.set_fragment_texture, (id)texture, TEXTURE_POLY);
		mtlc.bound.texture = texture;
	}
	if (mtlc.bound.sampler != mtlc.samplers[sampler])
	{
		tell_id_at((id)mtlc.render, sel.set_fragment_sampler, (id)mtlc.samplers[sampler], TEXTURE_POLY);
		mtlc.bound.sampler = mtlc.samplers[sampler];
	}
}

void mtlc_draw(u32 first, u32 count)
{
	((void (*)(id, SEL, mtl_uint, mtl_uint, mtl_uint))mtl_message)((id)mtlc.render, sel.draw,
			MTL_PRIMITIVE_TRIANGLE, first, count);
}

void mtlc_draw_indexed(bool strip, u32 first, u32 count)
{
	((void (*)(id, SEL, mtl_uint, mtl_uint, mtl_uint, id, mtl_uint))mtl_message)((id)mtlc.render, sel.draw_indexed,
			strip ? MTL_PRIMITIVE_STRIP : MTL_PRIMITIVE_TRIANGLE, count, MTL_INDEX_UINT32,
			(id)mtlc.indices.buffer, mtlc.indices.offset + (mtl_uint)first * sizeof(u32));
}

void mtlc_draw_indirect(void *indices, void *commands, size_t at)
{
	((void (*)(id, SEL, mtl_uint, mtl_uint, id, mtl_uint, id, mtl_uint))mtl_message)((id)mtlc.render, sel.draw_indirect,
			MTL_PRIMITIVE_STRIP, MTL_INDEX_UINT32, (id)indices, 0, (id)commands, at);
}

void mtlc_set_vertex_constants(const mtl_span *span)
{
	((void (*)(id, SEL, id, mtl_uint, mtl_uint))mtl_message)((id)mtlc.render, sel.set_vertex_buffer,
			(id)span->buffer, span->offset, VERTEX_BUFFER_CONSTANTS);
}

void mtlc_set_uniforms(const void *data, size_t bytes)
{
	tell_bytes((id)mtlc.render, sel.set_fragment_bytes, data, bytes, FRAGMENT_BUFFER_CONSTANTS);
}

void mtlc_set_push(const void *data, size_t bytes)
{
	tell_bytes((id)mtlc.render, sel.set_fragment_bytes, data, bytes, FRAGMENT_BUFFER_POLY);
	mtlc.bound.poly_valid = false;
}

void mtlc_set_texture_at(u32 binding, void *texture, u32 sampler)
{
	tell_id_at((id)mtlc.render, sel.set_fragment_texture, (id)texture, binding);
	tell_id_at((id)mtlc.render, sel.set_fragment_sampler, (id)mtlc.samplers[sampler], binding);
	if (binding == TEXTURE_POLY)
		mtlc.bound.texture = mtlc.bound.sampler = NULL;
}

void mtlc_set_fragment_buffer(u32 index, const mtl_span *span)
{
	((void (*)(id, SEL, id, mtl_uint, mtl_uint))mtl_message)((id)mtlc.render, sel.set_fragment_buffer,
			(id)span->buffer, span->offset, index);
}

void mtlc_draw_screen(const void *pipeline)
{
	mtlc_set_pipeline(pipeline);
	mtlc_draw(0, 3);
}

/* ---- Quads ---- */

static void draw_quad(int fixed, void *texture, u32 sampler, float x, float y, float w, float h,
		float u0, float v0, float u1, float v1)
{
	/* (the vertex functions have Vulkan's clip space, whose y goes down) */
	const float sx = 2.f / (float)mtlc.view_width, sy = 2.f / (float)mtlc.view_height;
	float vertices[4][5];
	int all[4], i;
	for (i = 0; i < 4; i++)
	{
		vertices[i][0] = (i & 2 ? x + w : x) * sx - 1.f;
		vertices[i][1] = (i & 1 ? y + h : y) * sy - 1.f;
		vertices[i][2] = 0.f;
		vertices[i][3] = i & 2 ? u1 : u0;
		vertices[i][4] = i & 1 ? v1 : v0;
	}
	all[0] = all[1] = 0;
	all[2] = (int)mtlc.view_width;
	all[3] = (int)mtlc.view_height;
	mtlc_set_scissor(all);
	mtlc_set_pipeline(mtlc.fixed[mtlc.pass_samples][fixed]);
	mtlc_set_cull(0);
	if (mtlc.pass_depth)
		mtlc_set_depth_stencil(false, MTL_DEPTH_ALWAYS, MTL_STENCIL_NONE, 0);
	mtlc_set_texture(texture, sampler);
	/* (few, and small: with the commands) */
	tell_bytes((id)mtlc.render, sel.set_vertex_bytes, vertices, sizeof(vertices), VERTEX_BUFFER_VERTICES);
	mtlc.bound.vertices = MTL_VERTICES_NONE;
	((void (*)(id, SEL, mtl_uint, mtl_uint, mtl_uint))mtl_message)((id)mtlc.render, sel.draw, MTL_PRIMITIVE_STRIP, 0, 4);
}

void mtlc_draw_quad(void *texture, u32 sampler, int kind, float alpha, float x, float y, float w, float h,
		float u0, float v0, float u1, float v1)
{
	if (kind == MTL_QUAD_CONSTANT)
		((void (*)(id, SEL, float, float, float, float))mtl_message)((id)mtlc.render, sel.set_blend_color,
				alpha, alpha, alpha, alpha);
	draw_quad((mtlc.pass_depth ? MTL_FIXED_QUAD_DEPTH : MTL_FIXED_QUAD) + kind, texture, sampler, x, y, w, h, u0, v0, u1, v1);
}

void mtlc_draw_writeout(void *texture, u32 flags)
{
	mtl_poly_constants constants;
	memset(&constants, 0, sizeof(constants));
	constants.clip_test[0] = (float)mtlc.view_width;
	constants.clip_test[1] = (float)mtlc.view_height;
	constants.key = (s32)flags;
	mtlc_set_poly(&constants);
	draw_quad(MTL_FIXED_WRITEOUT, texture, MTLC_SAMPLER_POINT, 0.f, 0.f, (float)mtlc.view_width, (float)mtlc.view_height,
			0.f, 0.f, 1.f, 1.f);
}

/* ---- The pictures ---- */

static bool picture_make(mtl_picture *p, u32 width, u32 height)
{
	if (p->width == width && p->height == height)
		return true;
	mtlc_release(&p->texture);
	mtlc_release(&p->hdr);
	p->width = p->height = 0;
	p->texture = mtlc_texture_new(MTLC_RGBA8, width, height, 1, true);
	if (p->texture != NULL && mtlc.hdr_format != 0)
		p->hdr = mtlc_texture_new(mtlc.hdr_format, width, height, 1, true);
	if (p->texture == NULL || (mtlc.hdr_format != 0 && p->hdr == NULL))
	{
		WARN_LOG(RENDERER, "Metal: no memory for a picture of %u x %u\n", width, height);
		return false;
	}
	p->width = width;
	p->height = height;
	return true;
}

/* How far the frontend's sync index has gone round since it was last
 * looked at: no less than this. It stands still while the frontend skips
 * frames. */
static void turn_look(void)
{
	const u32 now = mtlc.iface->get_sync_index(mtlc.iface->handle);
	if (now >= mtlc.indexes)
		return;
	mtlc.turn += (now + mtlc.indexes - mtlc.index) % mtlc.indexes;
	mtlc.index = now;
}

/* A picture no frame of the frontend's still to be committed reads. When
 * its index comes to a value, the frontend has committed what it drew from
 * the picture handed over under it, and it draws from a picture until the
 * next takes its place: so one is free once the index has gone all the way
 * round since that. One replaced in the very turn it was given in was never
 * drawn from at all, and is taken where there is no other. The one handed
 * over last is the frontend's. */
static mtl_picture *picture_free(const mtl_picture *last)
{
	mtl_picture *sure = NULL, *skipped = NULL;
	u32 i;
	for (i = 0; i < mtlc.picture_count; i++)
	{
		mtl_picture *p = &mtlc.pictures[i];
		if (p == mtlc.shown || p == last)
			continue;
		if (!p->lent || mtlc.turn - p->taken >= mtlc.indexes)
		{
			p->lent = false;
			if (sure == NULL || (s32)(p->order - sure->order) < 0)
				sure = p;
		}
		else if (p->given == p->taken && (skipped == NULL || (s32)(p->order - skipped->order) < 0))
			skipped = p;
	}
	return sure != NULL ? sure : skipped;
}

mtl_picture *mtlc_next_picture(u32 width, u32 height, const mtl_picture *last)
{
	mtl_picture *p = mtlc.drawn;
	turn_look();
	/* (one drawn and not handed over is drawn over, but where it is what
	 * this one starts from, and there is another) */
	if (p == NULL || p == last)
		p = picture_free(last);
	if (p == NULL)
		p = mtlc.drawn;
	if (p == NULL || !picture_make(p, width, height))
		return NULL;
	mtlc.drawn = NULL;
	return p;
}

bool mtlc_pictures_make(u32 width, u32 height)
{
	bool made = true;
	u32 i;
	turn_look();
	for (i = 0; i < mtlc.picture_count; i++)
	{
		mtl_picture *p = &mtlc.pictures[i];
		/* (the frontend keeps a reference to one it has: another is made in
		 * its place. The last picture is what the next render starts from.) */
		if (p != mtlc.shown && p != mtlc.drawn)
			made = picture_make(p, width, height) && made;
	}
	return made;
}

void mtlc_set_drawn(mtl_picture *p)
{
	mtlc.drawn = p;
}

bool lr_mtl_present(void)
{
	mtl_picture *p = mtlc.drawn;
	if (mtlc.device == NULL || p == NULL)
		return false;
	turn_look();
	mtlc.iface->set_texture(mtlc.iface->handle, p->hdr != NULL ? p->hdr : p->texture);
	if (mtlc.shown != NULL)
	{
		mtlc.shown->taken = mtlc.turn;
		mtlc.shown->order = ++mtlc.order;
	}
	p->lent = true;
	p->given = p->taken = mtlc.turn;
	mtlc.shown = p;
	mtlc.drawn = NULL;
	return true;
}

/* ---- The context ---- */

static void device_look(void)
{
	id device = (id)mtlc.device;
	u32 n;
#if TARGET_OS_IPHONE
	/* of iOS 10, as textures in tile memory alone are */
	mtlc.tiled = objc_getClass("MTLHeapDescriptor") != NULL;
#else
	mtlc.tiled = answers(device, "supportsFamily:")
			&& ((BOOL (*)(id, SEL, long))mtl_message)(device, sel_registerName("supportsFamily:"), MTL_GPU_FAMILY_APPLE1) != 0;
#endif
	/* (the first GPUs of iOS have half of what every other has) */
	mtlc.side_most = 16384;
#if TARGET_OS_IPHONE
	if (!answers(device, "supportsFamily:")
			|| !((BOOL (*)(id, SEL, long))mtl_message)(device, sel_registerName("supportsFamily:"), MTL_GPU_FAMILY_APPLE1 + 2))
		mtlc.side_most = 8192;
#endif
	/* (asked of every system, and answered with no for a set it does not know) */
	mtlc.stores = answers(device, "supportsFeatureSet:")
			&& ((BOOL (*)(id, SEL, mtl_uint))mtl_message)(device, sel_registerName("supportsFeatureSet:"),
#if TARGET_OS_TV
				MTL_FEATURE_SET_TVOS2_V1
#elif TARGET_OS_IPHONE
				MTL_FEATURE_SET_IOS3_V2
#else
				MTL_FEATURE_SET_MACOS1_V2
#endif
				) != 0;
	mtlc.sample_counts = 1;
	for (n = 2; n <= 8; n *= 2)
		/* (before iOS 9 and macOS 10.11 there was no asking; 4 every device has) */
		if (answers(device, "supportsTextureSampleCount:")
				? ((BOOL (*)(id, SEL, mtl_uint))mtl_message)(device, sel_registerName("supportsTextureSampleCount:"), n) != 0 : n == 4)
			mtlc.sample_counts |= n;

	/* The most Metal says is well used at once, and what is used of it;
	 * or a fixed figure (rend/vram_budget.h) */
	mtlc.vram_budget.budget_kib = 512u << 10;
	mtlc.vram_budget.usage_kib = 0;
	mtlc.vram_budget.exact = false;
	if (answers(device, "recommendedMaxWorkingSetSize"))
	{
		const u64 most = ((uint64_t (*)(id, SEL))mtl_message)(device, sel_registerName("recommendedMaxWorkingSetSize"));
		if (most != 0)
		{
			mtlc.vram_budget.budget_kib = vram_kib(most);
			mtlc.vram_budget.exact = true;
			if (answers(device, "currentAllocatedSize"))
				mtlc.vram_budget.usage_kib = vram_kib(((mtl_uint (*)(id, SEL))mtl_message)(device,
							sel_registerName("currentAllocatedSize")));
		}
	}
	vram_budget_say("Metal", &mtlc.vram_budget);
}

bool lr_mtl_init(const void *render_if)
{
	const struct retro_hw_render_interface_metal *iface = (const struct retro_hw_render_interface_metal *)render_if;
	u32 i, mask;
	bool made;

	lr_mtl_term();
	memset(&mtlc, 0, sizeof(mtlc));
	mtlc.iface = iface;
	mtlc.device = iface->device;
	mtlc.queue = iface->command_queue;
	mtlc.samples = 1;
	mtlc.slice = -1;
	mtlc.serial = 1;
#define LOOK_UP(name, text) sel.name = sel_registerName(text);
	SELECTORS(LOOK_UP)
#undef LOOK_UP
	mtlc_pool_begin();
	device_look();
	mask = iface->get_sync_index_mask(iface->handle);
	for (i = 0; i < 32; i++)
		if (mask & (1u << i))
			mtlc.indexes = i + 1;
	if (mtlc.indexes == 0)
		mtlc.indexes = 1;
	if (mtlc.indexes > MTLC_MAX_INDEXES)
		mtlc.indexes = MTLC_MAX_INDEXES;
	/* (the one it holds, and one for the turn round) */
	mtlc.picture_count = mtlc.indexes + 2;
	mtlc.index = iface->get_sync_index(iface->handle);
	if (mtlc.index >= mtlc.indexes)
		mtlc.index = 0;

	mtlc.ring_size = MTLC_RING_BYTES;
	if (ta_data_size() / TA_DATA_SIZE > 1)
		mtlc.ring_size *= 2;
	mtlc.ring = mtlc_buffer_new(mtlc.ring_size, &mtlc.ring_cpu);
	/* what the frontend took, before the context was made (libretro.c) */
	mtlc.hdr_format = hdr_output.format == HDR_OUTPUT_SCRGB ? MTLC_RGBA16F : hdr_output.format == HDR_OUTPUT_HDR10 ? MTLC_RGB10A2 : 0;
	made = mtlc.ring != NULL && functions_make() && pipelines_make() && depth_states_make() && samplers_make();
	if (!made)
	{
		WARN_LOG(RENDERER, "Metal: the context could not be set up\n");
		lr_mtl_term();
	}
	else if (mtlc.hdr_format != 0)
	{
		if (mtl_hdr_init())
			NOTICE_LOG(RENDERER, "Metal: HDR output, %s\n", mtlc.hdr_format == MTLC_RGBA16F ? "scRGB (RGBA16F)" : "HDR10 (RGB10A2)");
		else
		{
			WARN_LOG(RENDERER, "Metal: the HDR output could not be set up; the picture goes out as 24-bit\n");
			mtlc.hdr_format = 0;
		}
	}
	if (made)
		NOTICE_LOG(RENDERER, "Metal: %u pipeline states, %u pictures, a ring of %u MB%s\n", mtlc.pipelines, mtlc.picture_count,
				mtlc.ring_size >> 20, mtlc.tiled ? ", depth in tile memory" : "");
	mtlc_pool_end();
	return made;
}

static void release_all(void **objects, size_t count)
{
	while (count != 0)
		mtlc_release(&objects[--count]);
}
#define RELEASE_ALL(array) release_all((void **)(void *)(array), sizeof(array) / sizeof(void *))

void lr_mtl_term(void)
{
	u32 i;
	if (mtlc.device == NULL)
		return;
	mtlc_pool_begin();
	mtlc_finish();
	if (mtlc.shown != NULL)
		mtlc.iface->set_texture(mtlc.iface->handle, NULL);
	mtl_hdr_term();
	for (i = 0; i < MTLC_MAX_PICTURES; i++)
	{
		mtlc_release(&mtlc.pictures[i].texture);
		mtlc_release(&mtlc.pictures[i].hdr);
	}
	mtlc_release(&mtlc.ring);
	RELEASE_ALL(mtlc.functions);
	RELEASE_ALL(mtlc.opaque);
	RELEASE_ALL(mtlc.polys);
	RELEASE_ALL(mtlc.prepass);
	RELEASE_ALL(mtlc.fixed);
	RELEASE_ALL(mtlc.lists);
	RELEASE_ALL(mtlc.depth_only);
	RELEASE_ALL(mtlc.depth_states);
	RELEASE_ALL(mtlc.samplers);
	NOTICE_LOG(RENDERER, "Metal: %u pipeline states made, %u of them in a frame; %u frames left out, %u buffers made in one, %u waits\n",
			mtlc.pipelines, mtlc.pipelines_late, mtlc.frames_left, mtlc.buffers_late, mtlc.waits);
	mtlc_pool_end();
	memset(&mtlc, 0, sizeof(mtlc));
}
