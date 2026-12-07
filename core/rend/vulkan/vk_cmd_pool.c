/* See vk_cmd_pool.h. */
#include <stdlib.h>
#include <string.h>
#include <retro_miscellaneous.h>
#include "vk_cmd_pool.h"

static void destroy_deferred(vk_cmd_slot *slot)
{
	const vk_cmd_deferred *d = (const vk_cmd_deferred *)slot->deferred.data;
	u32 i;
	for (i = 0; i < slot->deferredCount; i++)
	{
		if (d[i].destroy != NULL)
			d[i].destroy(d[i].object);
		else
			vkFreeDescriptorSets(vkc.device, d[i].setPool, 1, &d[i].set);
	}
	slot->deferredCount = 0;
}

/* Place @i taken down: what it deferred, its pool (and the buffers made
 * from it, with it), its fence */
static void free_slot(vk_cmd_pool *p, u32 i)
{
	vk_cmd_slot *slot = &p->slots[i];
	destroy_deferred(slot);
	grow_buf_free(&slot->deferred);
	grow_buf_free(&slot->buffers);
	if (slot->pool != VK_NULL_HANDLE)
		vkDestroyCommandPool(vkc.device, slot->pool, NULL);
	if (slot->fence != VK_NULL_HANDLE)
		vkDestroyFence(vkc.device, slot->fence, NULL);
	memset(slot, 0, sizeof(*slot));
}

static bool make_slots(vk_cmd_pool *p, u32 size)
{
	u32 i;
	bool made = true;
	/* (the places gone: their pools, and the buffers made from them, with them) */
	for (i = size; i < p->slotCount; i++)
		free_slot(p, i);
	if (size > p->slotCount)
	{
		vk_cmd_slot *grown = (vk_cmd_slot *)realloc(p->slots, size * sizeof(vk_cmd_slot));
		if (grown == NULL)
			return false;
		p->slots = grown;
		for (i = p->slotCount; i < size; i++)
		{
			VkCommandPoolCreateInfo poolInfo;
			VkFenceCreateInfo fenceInfo;
			vk_cmd_slot *slot = &grown[i];
			memset(slot, 0, sizeof(*slot));
			memset(&poolInfo, 0, sizeof(poolInfo));
			poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
			poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
			poolInfo.queueFamilyIndex = vkc.iface->queue_index;
			if (vkCreateCommandPool(vkc.device, &poolInfo, NULL, &slot->pool) != VK_SUCCESS)
			{
				slot->pool = VK_NULL_HANDLE;
				made = false;
			}
			memset(&fenceInfo, 0, sizeof(fenceInfo));
			fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
			if (vkCreateFence(vkc.device, &fenceInfo, NULL, &slot->fence) != VK_SUCCESS)
			{
				slot->fence = VK_NULL_HANDLE;
				made = false;
			}
			/* (the frames' command buffers made now, not while a game runs) */
			if (grow_buf_reserve_keep(&slot->buffers, 4 * VK_FRAME_RENDERS * sizeof(VkCommandBuffer)) == NULL
					|| grow_buf_reserve_keep(&slot->deferred, 64 * sizeof(vk_cmd_deferred)) == NULL)
				made = false;
		}
	}
	p->slotCount = size;
	if (p->index >= (int)size)
		p->index = 0;
	p->open = false;
	return made;
}

bool vk_cmd_pool_init(vk_cmd_pool *p)
{
	u32 i, room = ARRAY_SIZE(vkc.framePools);
	p->own = false;
	/* (sealed at the end of each frame: vkc_frame_end()) */
	for (i = 0; i < ARRAY_SIZE(vkc.framePools) && vkc.framePools[i] != p; i++)
		if (vkc.framePools[i] == NULL && room == ARRAY_SIZE(vkc.framePools))
			room = i;
	if (i == ARRAY_SIZE(vkc.framePools) && room < ARRAY_SIZE(vkc.framePools))
		vkc.framePools[room] = p;
	return make_slots(p, (u32)vkc.swapChainSize);
}

bool vk_cmd_pool_init_own(vk_cmd_pool *p)
{
	p->own = true;
	return make_slots(p, 1);
}

void vk_cmd_pool_term(vk_cmd_pool *p)
{
	u32 i;
	for (i = 0; i < ARRAY_SIZE(vkc.framePools); i++)
		if (vkc.framePools[i] == p)
			vkc.framePools[i] = NULL;
	/* what was deferred first, while what it may need is still there */
	for (i = 0; i < p->slotCount; i++)
		destroy_deferred(&p->slots[i]);
	for (i = 0; i < p->slotCount; i++)
		free_slot(p, i);
	if (p->drains != 0 || p->late != 0)
		NOTICE_LOG(RENDERER, "Vulkan: %u frames with more than %u renders waited for their earlier ones; %u frame indices not done when the frontend said they were\n",
				p->drains, (u32)VK_FRAME_RENDERS, p->late);
	free(p->slots);
	p->slots = NULL;
	p->slotCount = 0;
	p->open = false;
	p->drains = p->late = 0;
}

void vk_cmd_pool_seal(vk_cmd_pool *p)
{
	vk_cmd_slot *slot;
	if (!p->open || p->slotCount == 0)
		return;
	p->open = false;
	slot = &p->slots[p->index];
	if (slot->submitted != 0 && !slot->live)
	{
		vkc_submit(0, NULL, slot->fence);
		slot->live = true;
	}
}

void vk_cmd_pool_end_frame(vk_cmd_pool *p)
{
	vk_cmd_slot *slot = &p->slots[p->index];
	const u32 count = slot->used - slot->submitted;
	if (p->own)
	{
		/* (its fence with its one submission, waited for by its caller) */
		vkc_submit(count, (const VkCommandBuffer *)slot->buffers.data + slot->submitted, slot->fence);
		slot->live = true;
	}
	else if (count != 0)
		vkc_submit(count, (const VkCommandBuffer *)slot->buffers.data + slot->submitted, VK_NULL_HANDLE);
	slot->submitted = slot->used;
}

/* Waits for the GPU to be done with @slot's last frame */
static void wait_slot(vk_cmd_slot *slot)
{
	if (!slot->live)
		return;
	if (vkWaitForFences(vkc.device, 1, &slot->fence, VK_TRUE, 1000000000ull) != VK_SUCCESS)
		vkc_wait_queue_idle();
	vkResetFences(vkc.device, 1, &slot->fence);
	slot->live = false;
}

static void recycle_slot(vk_cmd_pool *p, vk_cmd_slot *slot);

/* The place reset for a frame: the GPU done with its last */
static void reset_slot(vk_cmd_pool *p, vk_cmd_slot *slot)
{
	if (slot->live)
	{
		/* The frontend's wait for the index covers the place's last
		 * frame: its fence went in before the frontend's frame. Not
		 * signaled, the frontend said it was done when it was not; the
		 * fence is waited for, as nothing of the place can be reused
		 * before (counted). (A place of its own is its caller's read
		 * back, waited for already.) */
		if (vkGetFenceStatus(vkc.device, slot->fence) == VK_SUCCESS)
		{
			vkResetFences(vkc.device, 1, &slot->fence);
			slot->live = false;
		}
		else
		{
			if (!p->own)
				p->late++;
			wait_slot(slot);
		}
	}
	recycle_slot(p, slot);
}

/* ...what it had let go of, the GPU done with it */
static void recycle_slot(vk_cmd_pool *p, vk_cmd_slot *slot)
{
	if (++p->epoch == 0)
		p->epoch = 1;
	if (slot->serial > p->retired)
		p->retired = slot->serial;
	destroy_deferred(slot);
	slot->used = slot->submitted = 0;
	/* (the memory the commands were recorded in stays the pool's, for the
	 * next frame's: given back to the driver, it was taken again) */
	vkResetCommandPool(vkc.device, slot->pool, 0);
}

void vk_cmd_pool_begin_frame(vk_cmd_pool *p)
{
	vk_cmd_slot *slot;
	p->frames++;
	p->part = -1;
	if (p->own)
	{
		p->index = p->sub = 0;
		p->render = 0;
		reset_slot(p, &p->slots[0]);
		p->slots[0].serial = p->frames;
		return;
	}
	vkc_frame_begin();
	if (p->open && p->frame == vkc.frameSerial)
	{
		slot = &p->slots[p->index];
		p->render++;
		if (p->render % VK_FRAME_RENDERS == 0)
		{
			/* Every place of the frame's taken: the GPU done with the
			 * frame's renders so far before they are used again
			 * (counted), and the frame's place reset. The frame's fence
			 * goes in with what it has, and in again at its end. */
			vkc_submit(0, NULL, slot->fence);
			slot->live = true;
			wait_slot(slot);
			recycle_slot(p, slot);
			p->retired = p->frames - 1;
			if (p->render == VK_FRAME_RENDERS)
				p->drains++;
		}
	}
	else
	{
		/* (a frame not sealed: its fence in now, late, and waited for when
		 * its index comes round) */
		vk_cmd_pool_seal(p);
		p->frame = vkc.frameSerial;
		p->open = true;
		p->render = 0;
		p->screen = p->texture = false;
		p->index = (int)vkc.frameIndex < (int)p->slotCount ? (int)vkc.frameIndex : 0;
		slot = &p->slots[p->index];
		reset_slot(p, slot);
	}
	slot->serial = p->frames;
	p->sub = p->index * VK_FRAME_RENDERS + (int)(p->render % VK_FRAME_RENDERS);
}

int vk_cmd_pool_part(vk_cmd_pool *p, bool rtt)
{
	bool *had = rtt ? &p->texture : &p->screen;
	p->part = -1;
	if (p->own || *had)
		return -1;
	*had = true;
	p->part = p->index * VK_FRAME_PARTS + (rtt ? 1 : 0);
	return p->part;
}

VkCommandBuffer vk_cmd_pool_allocate(vk_cmd_pool *p)
{
	vk_cmd_slot *slot = &p->slots[p->index];
	if (slot->used == slot->made)
	{
		VkCommandBufferAllocateInfo info;
		VkCommandBuffer *list = (VkCommandBuffer *)grow_buf_reserve_keep(&slot->buffers,
				(slot->made + 1) * sizeof(VkCommandBuffer));
		if (list == NULL)
			return VK_NULL_HANDLE;
		memset(&info, 0, sizeof(info));
		info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
		info.commandPool = slot->pool;
		info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
		info.commandBufferCount = 1;
		if (vkAllocateCommandBuffers(vkc.device, &info, &list[slot->made]) != VK_SUCCESS)
			return VK_NULL_HANDLE;
		slot->made++;
	}
	return ((const VkCommandBuffer *)slot->buffers.data)[slot->used++];
}

void vk_cmd_pool_wait_all(vk_cmd_pool *p)
{
	u32 i;
	vk_cmd_pool_seal(p);
	for (i = 0; i < p->slotCount; i++)
		wait_slot(&p->slots[i]);
	p->retired = p->frames;
}

void vk_cmd_pool_poll(vk_cmd_pool *p)
{
	u32 i;
	for (i = 0; i < p->slotCount; i++)
	{
		const vk_cmd_slot *s = &p->slots[i];
		/* (a fence is signalled once all submitted before it is done) */
		if ((int)i != p->index && s->live && s->serial > p->retired
				&& vkGetFenceStatus(vkc.device, s->fence) == VK_SUCCESS)
			p->retired = s->serial;
	}
}

bool vk_cmd_pool_is_done(const vk_cmd_pool *p, int slot)
{
	const vk_cmd_slot *s = &p->slots[slot];
	return !s->live || vkGetFenceStatus(vkc.device, s->fence) == VK_SUCCESS;
}

/* room for one more deferred, or NULL: the frames that may use it waited for */
static vk_cmd_deferred *defer_room(vk_cmd_pool *p)
{
	vk_cmd_slot *slot = &p->slots[p->index];
	vk_cmd_deferred *list = (vk_cmd_deferred *)grow_buf_reserve_keep(&slot->deferred,
			(slot->deferredCount + 1) * sizeof(vk_cmd_deferred));
	if (list == NULL)
	{
		vkc_wait_queue_idle();
		return NULL;
	}
	return &list[slot->deferredCount++];
}

void vk_cmd_pool_defer(vk_cmd_pool *p, void *object, void (*destroy)(void *object))
{
	vk_cmd_deferred *d;
	if (object == NULL)
		return;
	if (p->slotCount == 0)
	{
		/* (as a unique pointer let go of) */
		destroy(object);
		return;
	}
	d = defer_room(p);
	if (d == NULL)
	{
		destroy(object);
		return;
	}
	d->object = object;
	d->destroy = destroy;
}

void vk_cmd_pool_defer_set(vk_cmd_pool *p, VkDescriptorSet set, VkDescriptorPool pool)
{
	vk_cmd_deferred *d;
	if (set == VK_NULL_HANDLE)
		return;
	d = p->slotCount != 0 ? defer_room(p) : NULL;
	if (d == NULL)
	{
		vkFreeDescriptorSets(vkc.device, pool, 1, &set);
		return;
	}
	d->object = NULL;
	d->destroy = NULL;
	d->set = set;
	d->setPool = pool;
}
