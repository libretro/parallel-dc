#ifndef MTL_CONTEXT_H
#define MTL_CONTEXT_H
/* The Metal renderer's side of the frontend's device (libretro_metal.h):
 * the command buffers a frame is made of, the memory they read, the
 * pipeline states, what is bound, and the picture handed over.
 * docs/metal.md has the design.
 *
 * Metal's objects are void pointers here: only mtl_context.c sends them
 * messages. All of it is called on the thread that calls retro_run. */
#include <stddef.h>
#include "types.h"
#include <retro_common_api.h>
#include "rend/vram_budget.h"

RETRO_BEGIN_DECLS

/* The shaders (mtl_air.inc), in the order of tools/rend/kernels_air.sh's
 * PROGRAMS */
enum mtl_function
{
	MTL_VS_TRI, MTL_VS_MODVOL, MTL_VS_QUAD,
	/* an opaque polygon's: + what is fetched (0 to 2), + 3 with its colours
	 * interpolated, + 6 where it may discard */
	MTL_FS_POLY,
	/* any polygon's: + 1 where it may discard, + 2 * enum mtl_rate */
	MTL_FS_ANY = MTL_FS_POLY + 12,
	/* the depth prepass's: + 1 textured, + 2 * enum mtl_rate */
	MTL_FS_PREPASS = MTL_FS_ANY + 6,
	MTL_FS_MODVOL = MTL_FS_PREPASS + 6,
	MTL_FS_QUAD,
	MTL_FS_WRITEOUT,
	/* the HDR output's (mtl_hdr.c): a triangle over all that is drawn into */
	MTL_VS_SCREEN,
	MTL_FS_HDR_ENCODE,
	MTL_FS_HDR_LINEAR,
	MTL_FS_HDR_POST,
	MTL_FS_BLOOM,				/* + enum hdr_bloom_stage (rend/hdr/hdr_output.h) */
	/* the per-pixel renderer's (mtl_oit.c): + enum mtl_lists */
	MTL_FS_LISTS = MTL_FS_BLOOM + 5,
	/* a level of a texture made from its bytes (rend/texdecode.h) */
	MTL_FS_TEXDEC = MTL_FS_LISTS + 9,
	/* GPU-side TA processing's kernels (mtl_ta.c): rend/ta_gpu.h's, and one more */
	MTL_KS_TA,
	MTL_FUNCTIONS = MTL_KS_TA + 16
};

/* What is done with the lists of translucent fragments: one is kept, with
 * SSAA one of a sample; a volume toggles or sets a bit of those behind it,
 * and the sums of volumes; and the pixels put together, with SSAA from the
 * samples, or each of those into others */
enum mtl_lists
{
	MTL_LISTS_KEEP, MTL_LISTS_KEEP_EACH,
	MTL_LISTS_XOR, MTL_LISTS_OR, MTL_LISTS_INCLUSION, MTL_LISTS_EXCLUSION,
	MTL_LISTS_BLEND, MTL_LISTS_BLEND_SAMPLES, MTL_LISTS_BLEND_EACH,
	MTL_LISTS_COUNT
};

/* How often a fragment function is run: with SSAA at each sample, or once
 * a pixel (rend/ssaa_rate.h) */
enum mtl_rate { MTL_RATE_SINGLE, MTL_RATE_EACH, MTL_RATE_ONCE };

/* What a modifier volume or a polygon does to the stencil buffer */
enum mtl_stencil
{
	MTL_STENCIL_NONE, MTL_STENCIL_SHADOW, MTL_STENCIL_OR, MTL_STENCIL_XOR, MTL_STENCIL_INCLUSION,
	MTL_STENCIL_EXCLUSION, MTL_STENCIL_FINAL, MTL_STENCIL_LATER_WINS, MTL_STENCIL_EARLIER_WINS,
	/* where a polygon that takes shadows is out of the volumes, and in one */
	MTL_STENCIL_OUTSIDE, MTL_STENCIL_INSIDE,
	MTL_STENCILS
};

/* A polygon's blending: the source instruction * 8 + the destination's.
 * Source x 1 and destination x 0 is none. */
#define MTL_BLENDS 64
#define MTL_BLEND_NONE 8

/* What is drawn that is no polygon: a pipeline state each, and one more
 * for SSAA's samples of those drawn into them */
enum mtl_fixed
{
	/* volumes, and what is drawn for its depth or stencil alone, from the
	 * volumes' vertices or the polygons'; and the darkening at the end */
	MTL_FIXED_VOLUME, MTL_FIXED_SHAPE, MTL_FIXED_SHADE,
	/* quads in a pass with a depth buffer, and in one without */
	MTL_FIXED_QUAD_DEPTH, MTL_FIXED_QUAD_ALPHA_DEPTH, MTL_FIXED_QUAD_CONSTANT_DEPTH,
	MTL_FIXED_QUAD, MTL_FIXED_QUAD_ALPHA, MTL_FIXED_QUAD_CONSTANT,
	MTL_FIXED_WRITEOUT,
	MTL_FIXED_COUNT
};
enum { MTL_QUAD_COPY, MTL_QUAD_ALPHA, MTL_QUAD_CONSTANT };

/* The constants of the shaders, as std140 has them
 * (vulkan/shaders/position.glsl, tri.frag, prepass.frag, modvol.frag) */
typedef struct mtl_vertex_constants
{
	float normal_matrix[16];
	float depth_scale;
	float depth_mul;
	float pad[2];
} mtl_vertex_constants;
typedef struct mtl_fragment_constants
{
	float color_clamp_min[4];
	float color_clamp_max[4];
	float fog_col_ram[4];
	float fog_col_vert[4];
	float alpha_test_value;
	float fog_density;
	float shade_scale_factor;
	float pad;
} mtl_fragment_constants;
typedef struct mtl_poly_constants
{
	float clip_test[4];		/* (the volumes' shade is clip_test[0]) */
	float trilinear_alpha;	/* (the prepass's flags) */
	float palette_index;
	s32 key;				/* pso_key.h's bits, and MTL_KEY_GOURAUD */
	float lod_bias;
	float texture_size[2];
	s32 number;				/* the lists' (metal/oit_keep.glsl): the polygon's, */
	s32 blend;				/* and its instructions, source + destination * 16 */
} mtl_poly_constants;
#define MTL_KEY_GOURAUD (1 << 15)	/* metal/inputs.glsl */

/* The textures' formats (MTLPixelFormat) */
#define MTLC_R8 10
#define MTLC_B5G6R5 40
#define MTLC_A1BGR5 41
#define MTLC_ABGR4 42
#define MTLC_RGBA8 70
#define MTLC_RGB10A2 90
#define MTLC_RG11B10F 92
#define MTLC_RGBA16F 115
#define MTLC_DEPTH_STENCIL 260

/* Memory the GPU reads where the processor has written it */
typedef struct mtl_span
{
	u8 *cpu;		/* NULL: none */
	void *buffer;
	size_t offset;
} mtl_span;

/* A picture for the frontend */
typedef struct mtl_picture
{
	void *texture;
	void *hdr;		/* the HDR output's, which is handed over in its place; or NULL */
	u32 width, height;
	/* the turn it was handed over in, and the one another took its place in */
	u32 given, taken, order;
	bool lent;
} mtl_picture;

/* What a pass starts from, and is drawn into */
enum { MTLC_LOAD_NOTHING, MTLC_LOAD_KEEP, MTLC_LOAD_CLEAR };
typedef struct mtl_target
{
	void *color;
	void *resolve;		/* SSAA: color is samples, brought together into this one */
	void *depth;		/* cleared, and gone after the pass; NULL: none */
	u32 level;			/* of the texture color */
	u32 width, height;
	int load;
	float clear[4];
	/* the depth is what the pass before left, not cleared; and is left for the next */
	bool depth_kept, depth_leave;
	/* (without resolve) color is samples, left as they are for the next */
	bool samples_leave;
} mtl_target;

/* The renderer's command buffers out at most, each a render or a
 * read back, and what they had of the memory above */
#define MTLC_FLIGHTS 32
typedef struct mtl_flight
{
	void *commands;
	u64 ring_end;
	u32 serial;
	int slice;			/* the parse arena's, or -1 */
	bool screen;		/* it ended a frame of the screen */
} mtl_flight;

#define MTLC_MAX_INDEXES 6
#define MTLC_MAX_PICTURES (MTLC_MAX_INDEXES + 2)
/* (textures' axes: clamp, flip, repeat; linear or not at 1 to 16) */
#define MTLC_POLY_SAMPLERS (9 * 6)
#define MTLC_SAMPLER_POINT MTLC_POLY_SAMPLERS
#define MTLC_SAMPLER_LINEAR (MTLC_POLY_SAMPLERS + 1)
#define MTLC_SAMPLER_WRAP (MTLC_POLY_SAMPLERS + 2)	/* linear, repeated */
#define MTLC_SAMPLERS (MTLC_POLY_SAMPLERS + 3)

/* The vertices drawn from */
enum { MTL_VERTICES_NONE, MTL_VERTICES_MAIN, MTL_VERTICES_MODVOL };

struct mtlc_context
{
	const struct retro_hw_render_interface_metal *iface;
	void *device;	/* NULL: no context */
	void *queue;
	bool tiled;		/* an Apple GPU: textures in tile memory alone, 16-bit formats */
	bool stores;	/* its fragment functions can write to buffers */
	bool lists_on;	/* the lists' pipeline states are wanted */
	u32 side_most;	/* a texture's largest side */
	VramBudget vram_budget;
	u32 hdr_format;	/* what the frontend took (rend/hdr/), 0: 24-bit */

	/* Every pipeline state there is, made with the context, and with SSAA
	 * its samples' (mtlc_samples_set()) */
	void *functions[MTL_FUNCTIONS];
	void *opaque[12];				/* one sample a pixel, not blended: by function */
	void *polys[3][2][MTL_BLENDS];	/* by rate, whether it may discard, blend */
	void *prepass[3][2];			/* by rate, textured */
	void *fixed[2][MTL_FIXED_COUNT];	/* one sample a pixel; SSAA's */
	void *lists[MTL_LISTS_COUNT];	/* mtlc_lists_set() */
	void *depth_only[3][2];			/* (with those) an opaque polygon's depth: by rate, whether it may discard */
	void *depth_states[8][2][MTL_STENCILS];	/* by compare, write, stencil */
	void *samplers[MTLC_SAMPLERS];
	u32 samples;
	u32 sample_counts;				/* those the device has, a bit each */

	/* The commands being recorded */
	void *commands;
	void *render, *blit, *compute;	/* the encoder open in them, one or none */
	bool pass_depth;				/* the pass has a depth buffer */
	bool pass_samples;				/* ...and more than one sample a pixel */
	mtl_flight flights[MTLC_FLIGHTS];
	u32 flight_first, flight_count;
	int slice;						/* the parse arena's this one has */
	/* commands are numbered from 1: the ones being recorded, and the last known to be done */
	u32 serial, done;

	/* Vertices, indices and texels go through a ring, in bytes ever taken
	 * and ever let go of */
	void *ring;
	u8 *ring_cpu;
	u32 ring_size;
	u64 ring_head, ring_tail;
	u64 ring_submitted;		/* the head as the last commands that let go of memory had it */

	/* the frontend's pictures: mtlc_next_picture() */
	mtl_picture pictures[MTLC_MAX_PICTURES];
	u32 indexes, picture_count;
	u32 index, turn, order;
	mtl_picture *shown;		/* the last one given to the frontend */
	mtl_picture *drawn;		/* drawn, and to be handed over */

	/* What is bound in the pass */
	struct
	{
		const void *pipeline, *depth_state, *texture, *sampler;
		int cull, vertices;
		bool shading, second;	/* the polygons' colours are there; the second volumes' */
		u32 stencil_ref;
		bool poly_valid;
		mtl_poly_constants poly;
		int scissor[4];
	} bound;
	u32 view_width, view_height;
	/* the render's */
	mtl_span vertices[3];	/* by MTL_VERTICES_*, */
	mtl_span indices;

	/* counted, and said when the context goes: nothing of these is made or
	 * waited for while a game runs, but in the cases mtl_context.c names */
	u32 pipelines, pipelines_late, buffers_late, frames_left, waits;
};
extern struct mtlc_context mtlc;

/* What the calls hand out without a reference goes with the outermost of
 * these. Around everything the renderer is asked to do. */
void mtlc_pool_begin(void);
void mtlc_pool_end(void);

/* ---- Objects ---- */

/* The caller's to release, at any time: the commands that use one keep it */
void *mtlc_texture_new(u32 format, u32 width, u32 height, u32 levels, bool target);
/* A 3D one of @side texels each way */
void *mtlc_texture_cube_new(u32 format, u32 side);
/* Samples, or depth: what is only of a pass, in tile memory alone where
 * the GPU has that */
void *mtlc_attachment_new(u32 format, u32 width, u32 height, u32 samples);
/* ...what another pass goes on with, or reads */
void *mtlc_attachment_kept_new(u32 format, u32 width, u32 height, u32 samples);
void *mtlc_buffer_new(size_t bytes, u8 **cpu);
/* ...one only the GPU has */
void *mtlc_buffer_private(size_t bytes);
void mtlc_release(void **object);

/* The samples a pixel SSAA has: their pipeline states made, the last
 * ones' let go of. False, and one, where they could not be. */
bool mtlc_samples_set(u32 samples);
/* The per-pixel renderer's pipeline states, for the samples there are, made
 * or let go of. False, and none, where they cannot be made. */
bool mtlc_lists_set(bool on);
/* One that draws MTL_VS_SCREEN's triangle with @fs into @format, added to
 * what is there or not; the caller's to release */
void *mtlc_screen_pipeline(int fs, u32 format, bool added);

/* ---- Commands ---- */

/* Whether a frame of the screen can be drawn now: false while the GPU has
 * as many as the frontend has indexes and one more, or there is little room
 * for one. Such a frame is left out. */
bool mtlc_frame_room(void);
/* ...and a render to a texture, which the game may read and so is never
 * left out: waits, where the GPU has everything there is */
void mtlc_render_room(void);
bool mtlc_begin(void);
/* What is recorded to the GPU; what comes next goes in other commands. */
void mtlc_submit(bool screen);
/* ...in the middle of a render, for what it copies to be read: the ring's
 * memory taken since the last commands is still theirs that come next */
void mtlc_submit_read(void);
/* Everything given to the GPU done */
void mtlc_finish(void);
/* The last commands submitted, kept, to be asked for (mtlc_commands_wait()) */
void *mtlc_commands_keep(void);
/* Until they are done: to read what they copied, and for nothing else.
 * Lets go of them. */
bool mtlc_commands_wait(void **commands);

/* @bytes the GPU reads, for what is recorded next */
mtl_span mtlc_ring_take(size_t bytes);
/* A slice of the @slices of the parse arena that no commands read, or -1;
 * and that those being recorded read it */
int mtlc_slice_free(u32 slices);
void mtlc_slice_use(int slice);

/* Rows of @pitch bytes to part of a texture */
void mtlc_copy_to_texture(void *texture, u32 level, u32 x, u32 y, u32 width, u32 height,
		const mtl_span *from, size_t at, u32 pitch, u32 rows);
/* ...all of a 3D one, tightly packed but for the rows */
void mtlc_copy_to_cube(void *texture, u32 side, const mtl_span *from, u32 pitch);
/* ...and part of a texture to rows of @width RGBA8 texels in a buffer */
void mtlc_copy_to_buffer(void *texture, u32 x, u32 y, u32 width, u32 height, void *buffer);

/* A buffer's first bytes from another, or all of one alike */
void mtlc_copy_buffer(void *from, size_t at, void *to, size_t to_at, size_t bytes);
void mtlc_fill_buffer(void *buffer, size_t at, size_t bytes, u8 value);
/* mtlc.done as it is now */
void mtlc_look(void);
/* Which of the MTLC_FLIGHTS what is recorded will be: no other out is */
u32 mtlc_flight_slot(void);

/* ---- Kernels ---- */

/* The state of one, whose workgroups have @threads; the caller's to release */
void *mtlc_kernel_new(int function, u32 threads);
/* Dispatches from here on run one after another, until something else is
 * recorded. Nothing is bound. */
bool mtlc_compute_begin(void);
void mtlc_set_kernel_buffer(u32 index, const mtl_span *span);
void mtlc_dispatch(const void *kernel, u32 groups, u32 threads);
/* ...as many workgroups as three words of a buffer say */
void mtlc_dispatch_indirect(const void *kernel, void *buffer, size_t at, u32 threads);

/* ---- A pass ---- */

bool mtlc_pass_begin(const mtl_target *target);
void mtlc_pass_end(void);
/* The rest drawn in a part of it, from the top left */
void mtlc_set_view(u32 width, u32 height);
/* False if nothing is left of it */
bool mtlc_set_scissor(const int *rect);	/* left, top, right, bottom */
/* The render's vertices, its volumes' and its indices, and what its
 * shaders read of the frame */
void mtlc_set_geometry(const mtl_span *vertices, const mtl_span *modvols, const mtl_span *indices);
void mtlc_set_frame(const mtl_vertex_constants *vertex, const mtl_fragment_constants *fragment,
		void *fog, void *palette);
void mtlc_set_pipeline(const void *pipeline);
void mtlc_set_vertices(int kind);
/* (after MTL_VERTICES_MAIN) the colours and coordinates of the polygons'
 * second volumes, or of their first as to begin with */
void mtlc_set_second(bool second);
void mtlc_set_cull(int mode);			/* the ISP's */
/* @compare: the ISP's depth mode; @stencil: enum mtl_stencil */
void mtlc_set_depth_stencil(bool write, u32 compare, int stencil, u32 reference);
#define MTL_DEPTH_ALWAYS 7
void mtlc_set_poly(const mtl_poly_constants *constants);
void mtlc_set_texture(void *texture, u32 sampler);
void mtlc_draw(u32 first, u32 count);
void mtlc_draw_indexed(bool strip, u32 first, u32 count);
/* Strips of an index buffer, by a command the GPU wrote; an index of all
 * ones ends one and begins the next */
void mtlc_draw_indirect(void *indices, void *commands, size_t at);
/* mtlc_set_frame()'s vertex constants, from a buffer in place of them */
void mtlc_set_vertex_constants(const mtl_span *span);

/* For the passes that are no frame of the game's: a fragment function's
 * uniforms, its push constants, a texture where it has it, and the triangle
 * over all of it */
void mtlc_set_uniforms(const void *data, size_t bytes);
void mtlc_set_push(const void *data, size_t bytes);
void mtlc_set_texture_at(u32 binding, void *texture, u32 sampler);
/* ...a buffer that it reads or writes */
void mtlc_set_fragment_buffer(u32 index, const mtl_span *span);
void mtlc_draw_screen(const void *pipeline);

/* A polygon's sampler by its words, and what is added to its level */
u32 mtlc_poly_sampler(u32 tsp);
float mtlc_poly_bias(u32 tsp);

/* A quad of a texture over a rectangle of the target, in its pixels, the
 * texture's from (u0, v0) to (u1, v1); @kind: MTL_QUAD_*, @alpha
 * MTL_QUAD_CONSTANT's */
void mtlc_draw_quad(void *texture, u32 sampler, int kind, float alpha, float x, float y, float w, float h,
		float u0, float v0, float u1, float v1);
/* The whole of what is drawn into, from @texture through the chip's
 * write-out (deko3d/writeout.frag) with the frame's words for it
 * (compute_frame_write_out()) */
void mtlc_draw_writeout(void *texture, u32 flags);

/* ---- The pictures ---- */

/* One to draw the screen into, of this size: none the frontend may still
 * read, nor, where there is another, @last (which is drawn from). NULL if
 * there is none. */
mtl_picture *mtlc_next_picture(u32 width, u32 height, const mtl_picture *last);
bool mtlc_pictures_make(u32 width, u32 height);
/* @p drawn, its commands submitted: lr_mtl_present() hands it over */
void mtlc_set_drawn(mtl_picture *p);

RETRO_END_DECLS

#endif
