/* The frames' command pools, one for each of the frontend's frame indices
 * (get_sync_index), each with its fence. A frame - one retro_run - records
 * into its index's place: its command buffers, made from its pool as they
 * are first asked for and used again every time round (the pool reset
 * frees what they recorded, not them; destroying the pool frees them), and
 * what is to be destroyed once the GPU is done with the frame. The place is
 * reset when the frame first begins a render, after the frontend's
 * wait_sync_index for the index (vkc_frame_begin()): nothing else is waited
 * for. The renders of a frame are submitted as each ends, and the place's
 * fence goes in after the last (vkc_frame_end()).
 *
 * A frame's renders each have a place of their own under its index, for
 * what a render writes from the CPU that the next one of the frame would
 * otherwise overwrite while the GPU can still be reading it
 * (VK_FRAME_RENDERS: vk_cmd_pool.sub); the large things, two of them
 * (VK_FRAME_PARTS: vk_cmd_pool_part()). Memory only ever grown
 * (grow_buf.h). */
#ifndef VK_CMD_POOL_H
#define VK_CMD_POOL_H

#include "vk_context.h"
#include "rend/grow_buf.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A frame's renders with a place of their own; the frame's next render
 * after so many waits for the GPU to be done with the frame's earlier
 * ones first (counted: vk_cmd_pool.drains) */
#define VK_FRAME_RENDERS 8
/* ...and the places for the large things - the screen's, and the first
 * render to a texture's; the frame's other renders go without them: parsed
 * on the CPU into memory of their own and copied, and drawn by the raster
 * renderer where the compute renderer is on */
#define VK_FRAME_PARTS 2

typedef struct vk_cmd_deferred
{
	void *object;
	void (*destroy)(void *object);	/* none: a descriptor set, given back to its pool */
	VkDescriptorSet set;
	VkDescriptorPool setPool;
} vk_cmd_deferred;

typedef struct vk_cmd_slot
{
	VkCommandPool pool;
	grow_buf_t buffers;		/* VkCommandBuffer */
	u32 made;
	u32 used;
	u32 submitted;			/* of those used */
	grow_buf_t deferred;	/* vk_cmd_deferred */
	u32 deferredCount;
	VkFence fence;
	bool live;				/* its fence submitted, not yet seen signaled */
	u64 serial;				/* the last render begun in it */
} vk_cmd_slot;

typedef struct vk_cmd_pool
{
	vk_cmd_slot *slots;
	u32 slotCount;
	int index;			/* the frame's index: its place */
	u32 render;			/* the frame's renders begun before this one */
	int sub;			/* the render's place (VK_FRAME_RENDERS a frame index) */
	int part;			/* its place for a large thing, -1 none (vk_cmd_pool_part()) */
	bool screen;		/* the frame has had a render to the screen */
	bool texture;		/* ...and one to a texture */
	u64 frames;			/* renders begun: the one being recorded is the last of them */
	u64 retired;		/* renders the GPU is known to be done with */
	u32 frame;			/* vkc.frameSerial when it was begun last */
	u32 epoch;			/* how many times a place was reset: what a frame's renders share starts again */
	bool open;			/* begun in this frame, its fence not submitted */
	bool own;			/* one place, not the frames': its fence waited for (a read back) */
	u32 drains;			/* frames with more renders than VK_FRAME_RENDERS */
	u32 late;			/* places whose fence the frontend's wait did not cover */
} vk_cmd_pool;

/* As many places as the frontend has frame indices (vkc.swapChainSize),
 * made or taken down to that. False if one could not be made. */
bool vk_cmd_pool_init(vk_cmd_pool *p);
/* One place of its own, not the frames' (a read back, whose fence its
 * caller waits for) */
bool vk_cmd_pool_init_own(vk_cmd_pool *p);
void vk_cmd_pool_term(vk_cmd_pool *p);
/* A render begins: the frame's index's place, reset by the frame's first;
 * what it deferred destroyed */
void vk_cmd_pool_begin_frame(vk_cmd_pool *p);
/* its command buffers submitted, as they are: nothing copied or allocated */
void vk_cmd_pool_end_frame(vk_cmd_pool *p);
/* The frame's last render submitted: the place's fence after it */
void vk_cmd_pool_seal(vk_cmd_pool *p);
/* a command buffer of the place's; VK_NULL_HANDLE if none could be made */
VkCommandBuffer vk_cmd_pool_allocate(vk_cmd_pool *p);
/* Waits until the GPU is done with everything submitted through @p. For
 * before things those frames use are destroyed outright: when the renderer
 * is taken down or resized, between frames.
 *
 * It gives up on the fences after a second rather than hang on a frame
 * that was begun and never submitted, and waits for the queue instead: a
 * frame that takes longer than that on the GPU is still being drawn, and
 * what it uses is not to be destroyed under it. */
void vk_cmd_pool_wait_all(vk_cmd_pool *p);
/* Whether the GPU is done with what was last submitted for place @slot:
 * its fence, polled */
bool vk_cmd_pool_is_done(const vk_cmd_pool *p, int slot);
/* vk_cmd_pool.retired moved on by the other places' fences that have
 * signalled: polled, never waited for */
void vk_cmd_pool_poll(vk_cmd_pool *p);
/* The render's place for a large thing (VK_FRAME_PARTS an index), kept
 * in vk_cmd_pool.part: the frame's first render to the screen has one,
 * its first to a texture another; -1 for its others. Once a render, after
 * vk_cmd_pool_begin_frame(). */
int vk_cmd_pool_part(vk_cmd_pool *p, bool rtt);

static INLINE VkFence vk_cmd_pool_fence(const vk_cmd_pool *p)
{
	return p->slots[p->index].fence;
}

/* The places for what a render has of its own (vk_cmd_pool.sub) */
static INLINE u32 vk_cmd_pool_subs(const vk_cmd_pool *p)
{
	return p->own ? 1 : p->slotCount * VK_FRAME_RENDERS;
}

/* Retire a GPU resource so it is destroyed (@destroy(@object)) once the
 * GPU is done with the current frame, rather than stalling the whole device
 * with WaitIdle. Used when an attachment must be recreated (grown) while
 * previous frames may still reference the old one. Destroyed in
 * vk_cmd_pool_begin_frame() when this place's index comes round. */
void vk_cmd_pool_defer(vk_cmd_pool *p, void *object, void (*destroy)(void *object));
/* A descriptor set retired the same way, given back to @pool: nothing
 * allocated to hold it (the list keeps its room) */
void vk_cmd_pool_defer_set(vk_cmd_pool *p, VkDescriptorSet set, VkDescriptorPool pool);

#ifdef __cplusplus
}
#endif

#endif
