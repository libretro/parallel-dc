#ifndef DK_CONTEXT_H
#define DK_CONTEXT_H
/* The deko3d renderer's side of the frontend's device (libretro_deko3d.h):
 * a queue of the core's own, the frames recorded for it, the memory they
 * read, the state that is bound, and the picture handed over.
 * docs/deko3d.md has the design.
 *
 * All of it is called on the thread that calls retro_run. */
#include "types.h"
#include <retro_common_api.h>
#include "dk_library.h"
#include "rend/vram_budget.h"

RETRO_BEGIN_DECLS

/* The shaders (dk_dksh.inc), in the order of kernels_dksh.sh's PROGRAMS.
 * A polygon's: DK_FS_PLAIN + what is fetched (0 to 2) + 3 with its colours
 * interpolated + 6 where it may discard. */
enum DkProgram
{
	DK_VS_TRI, DK_VS_MODVOL, DK_VS_QUAD,
	DK_FS_PLAIN,
	DK_FS_PREPASS = DK_FS_PLAIN + 12,	/* + 1 textured, + 2 interpolated */
	DK_FS_MODVOL = DK_FS_PREPASS + 4,
	DK_FS_QUAD,
	DK_FS_WRITEOUT,
	DK_PROGRAMS
};

/* The renderer's frames in flight at most: one more than the most sync
 * indexes a frontend has (its mask has 32 bits, and no use for more than
 * a few of them) */
#define DKC_MAX_SLOTS 9
#define DKC_MAX_TARGETS DKC_MAX_SLOTS

/* Memory the core allocated and the GPU sees. (deko3d would allocate it
 * itself, and end the process when there is none.) */
typedef struct dk_memory
{
	DkMemBlock block;
	void *storage;
	u8 *cpu;		/* NULL where the processor has no access */
	DkGpuAddr gpu;
	u32 size;
} dk_memory;

/* An image and its depth buffer's size, or a picture's */
typedef struct dk_picture
{
	DkImage image;
	dk_memory memory;
	u32 width, height;
	u32 descriptor;
	/* the sync index it was handed over under, plus one: it may be drawn
	 * into again once that index has come round, and it is not the last
	 * one handed over */
	u32 given;
} dk_picture;

/* A frame's commands, and what is let go of when they are done */
typedef struct dk_slot
{
	DkCmdBuf cmd;
	dk_memory commands;
	dk_memory quads;
	DkFence fence;
	bool pending;		/* handed to the GPU, its fence not seen passed */
	u32 used;			/* bytes of the commands' memory */
	u32 pieces;			/* of the list being recorded: dkc_barrier() */
	u32 quad_count;
	u64 ring_end;		/* what it took of the ring ends here */
	dk_memory *garbage;	/* memory it may still read, DKC_GARBAGE of them */
	u32 garbage_count;
} dk_slot;
#define DKC_GARBAGE 64

/* What a modifier volume or a polygon does to the stencil buffer */
enum DkStencil
{
	DK_STENCIL_NONE, DK_STENCIL_SHADOW, DK_STENCIL_OR, DK_STENCIL_XOR, DK_STENCIL_INCLUSION,
	DK_STENCIL_EXCLUSION, DK_STENCIL_FINAL, DK_STENCIL_LATER_WINS, DK_STENCIL_EARLIER_WINS
};
/* How what is drawn is blended: these, or DK_BLEND_PVR + the source
 * instruction * 8 + the destination's */
enum { DK_BLEND_OFF, DK_BLEND_ALPHA, DK_BLEND_CONSTANT, DK_BLEND_DEPTH_ONLY, DK_BLEND_PVR };

/* The constants in uniform buffers, as std140 has them
 * (vulkan/shaders/position.glsl, tri.frag, prepass.frag, modvol.frag) */
typedef struct dk_vertex_constants
{
	float normal_matrix[16];
	float depth_scale;
	float depth_mul;
	float pad[2];
} dk_vertex_constants;
typedef struct dk_fragment_constants
{
	float color_clamp_min[4];
	float color_clamp_max[4];
	float fog_col_ram[4];
	float fog_col_vert[4];
	float alpha_test_value;
	float fog_density;
	float shade_scale_factor;
	float pad;
} dk_fragment_constants;
typedef struct dk_poly_constants
{
	float clip_test[4];
	float trilinear_alpha;	/* (the prepass's flags; the volumes' shade is clip_test[0]) */
	float palette_index;
	s32 key;
	float pad;
} dk_poly_constants;

/* The vertices drawn from */
enum { DK_VERTICES_NONE, DK_VERTICES_MAIN, DK_VERTICES_POSITION, DK_VERTICES_MODVOL, DK_VERTICES_QUAD };

#define DKC_NO_TEXTURE 0xffffffffu
/* The most image descriptors taken at once */
#define DKC_DESCRIPTORS_MOST 5

typedef struct dk_bound
{
	int vs, fs;
	int vertices;
	int cull;
	int blend;
	u32 depth;
	int stencil;
	u32 stencil_ref;
	bool poly_valid;
	dk_poly_constants poly;
	DkResHandle texture;
	DkScissor scissor;
} dk_bound;

struct dkc_context
{
	const struct retro_hw_render_interface_deko3d *iface;
	DkDevice device;	/* NULL: no context */
	DkQueue queue;
	VramBudget vram_budget;

	dk_memory code;
	DkShader shaders[DK_PROGRAMS];
	dk_memory uniforms;
	dk_memory descriptors;
	u32 descriptor_count;	/* the images' given out */
	u32 descriptors_free[DKC_DESCRIPTORS_MOST + 1];	/* the first given back, plus one, by how many it is of */
	bool descriptors_new;	/* since the GPU last dropped its copies */

	/* Vertices, indices and texels the GPU reads where they are written:
	 * a ring, in bytes ever taken and ever let go of */
	dk_memory ring;
	u64 ring_head, ring_tail;
	u64 ring_last;			/* where what was taken last begins */
	u64 geometry_at;		/* the vertices, volumes and indices drawn from: */
	bool geometry;			/* ...since the frame began */
	dk_memory large;		/* texels no ring has room for */

	dk_slot slots[DKC_MAX_SLOTS];
	u32 slot_count;
	u32 slot;				/* the one recorded, or recorded last */
	bool open;

	/* since the last barrier that ends it: copies to images, drawing */
	bool copied, drawn;

	/* the frontend's */
	u32 sync_mask;
	dk_picture targets[DKC_MAX_TARGETS];
	u32 target_count;
	dk_picture *handed;		/* the last one given to the frontend */
	dk_picture *frame;		/* drawn, and to be handed over: dkc_present() */
	DkFence frame_fence;

	u32 view_width, view_height;	/* of what is drawn into */
	dk_bound bound;
	DkGpuAddr vertices[2];	/* the frame's, and its modifier volumes' */
	u32 vertices_size[2];

	/* times a frame waited for the GPU because everything was in use */
	u32 waits;
	bool said_waits;
};
extern struct dkc_context dkc;

/* Whether the frontend has the library */
bool lr_dk_library_there(void);

/* What a list can be given at once: every command below asks for its own */
bool dkc_begin(void);			/* a frame's list open, if none is */
/* The list goes to the GPU; the frame goes on in another if @more */
void dkc_submit(bool more);
/* ...and everything given to the GPU so far is done when this returns */
void dkc_finish(void);

/* @size bytes the GPU reads at *@gpu, good until the frame is done - or
 * until the next that is taken, where the frame's own have filled the ring:
 * what is taken is recorded before more is. NULL if there is no memory at
 * all. */
u8 *dkc_ring_take(u32 size, u32 align, DkGpuAddr *gpu);

bool dkc_memory_make(dk_memory *m, u32 size, u32 flags);
void dkc_memory_free(dk_memory *m);
/* Freed when the frame being recorded is done */
void dkc_memory_retire(dk_memory *m);

/* An image's layout and size, for memory found before it is made */
void dkc_image_layout(DkImageLayout *layout, DkImageFormat format, u32 width, u32 height, u32 levels, u32 flags,
		u32 *size, u32 *align);
/* The place of @count image descriptors, or DKC_NO_TEXTURE */
u32 dkc_descriptors_take(u32 count);
/* ...given back: nothing the GPU has still to do reads them */
void dkc_descriptors_give(u32 descriptor, u32 count);
void dkc_descriptor_write(u32 descriptor, const DkImage *image, DkImageFormat format, const DkImageSwizzle *swizzle);

/* Texels at @from, the rows one after another, copied to part of an image */
void dkc_copy_to_image(const DkImage *image, u32 level, u32 x, u32 y, u32 width, u32 height, DkGpuAddr from);
/* ...and from part of one, to memory */
void dkc_copy_from_image(const DkImage *image, u32 x, u32 y, u32 width, u32 height, DkGpuAddr to);

/* What is drawn into, whole: the viewport and scissor with it */
void dkc_set_target(const DkImage *color, u32 level, const DkImage *depth, u32 width, u32 height);
/* ...or the rest drawn in a part of it from the top left */
void dkc_set_view(u32 width, u32 height);
void dkc_clear_color(float r, float g, float b, float a);
void dkc_clear_depth(void);

/* Room made for one draw and all the state it can want: before the
 * dkc_set_* of it. False if nothing can be recorded. */
bool dkc_draw_room(void);
/* False if nothing is left of it */
bool dkc_set_scissor(const int *rect);	/* left, top, right, bottom */
void dkc_set_shaders(int vs, int fs);
void dkc_set_vertices(int kind);
/* Where the render's vertices, its volumes' and its indices are: what was
 * taken of the ring last */
void dkc_set_geometry(DkGpuAddr vertices, u32 vertex_bytes, DkGpuAddr modvols, u32 modvol_bytes, DkGpuAddr indices);
void dkc_set_cull(int mode);			/* the ISP's */
void dkc_set_blend(int blend);
/* @compare: the ISP's depth mode; @stencil: enum DkStencil */
void dkc_set_depth_stencil(bool test, bool write, u32 compare, int stencil, u32 reference);
void dkc_set_poly(const dk_poly_constants *constants);
void dkc_set_vertex_constants(const dk_vertex_constants *constants);
void dkc_set_fragment_constants(const dk_fragment_constants *constants);
void dkc_set_texture(u32 slot, u32 descriptor, u32 sampler);
void dkc_draw(bool strip, u32 first, u32 count);
void dkc_draw_indexed(bool strip, u32 first, u32 count);

/* The samplers: a polygon's by its words, and two of the quads' */
#define DKC_SAMPLER_POINT 0
#define DKC_SAMPLER_LINEAR 1
u32 dkc_poly_sampler(u32 tsp);

/* A quad of a texture over a rectangle of the target, in its pixels, the
 * texture's from (u0, v0) to (u1, v1) */
void dkc_draw_quad(u32 descriptor, u32 sampler, int blend, float alpha, float x, float y, float w, float h,
		float u0, float v0, float u1, float v1);

/* The whole of what is drawn into, from @descriptor through the chip's
 * write-out (deko3d/writeout.frag) with the frame's words for it
 * (compute_frame_write_out()) */
void dkc_draw_writeout(u32 descriptor, u32 flags);

/* A picture to draw the screen into, of this size: none the frontend may
 * still read, nor @last (which is drawn from). NULL if it cannot be made. */
dk_picture *dkc_next_picture(u32 width, u32 height, const dk_picture *last);
bool dkc_pictures_make(u32 width, u32 height);
/* @p drawn, its commands given to the GPU: dkc_present() hands it over */
void dkc_set_frame(dk_picture *p);

RETRO_END_DECLS

#endif
