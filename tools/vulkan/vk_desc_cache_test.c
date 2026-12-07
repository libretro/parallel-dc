/* The polygons' descriptor sets kept from one use of a frame slot to the
 * next (core/rend/vulkan/vk_desc_cache.c), with no GPU: the driver's
 * entry points are stubs that hand out numbers. Frames that each bind up
 * to 192 sets, most of them for textures the slot's last use did
 * not have (a screen full of explosions), must make no set and grow no
 * table after the drawer's start; and every set must be its key's alone
 * within a use, and found again by its key.
 *
 *   sh tools/vulkan/vk_desc_cache_test.sh */
#include <stdio.h>
#include <string.h>
#include "desc_cache.h"

vk_context vkc;
static unsigned long made, freed, next_handle = 1;

static VKAPI_ATTR VkResult VKAPI_CALL stub_allocate(VkDevice device, const VkDescriptorSetAllocateInfo *info,
		VkDescriptorSet *sets)
{
	u32 i;
	(void)device;
	for (i = 0; i < info->descriptorSetCount; i++)
		sets[i] = (VkDescriptorSet)(uintptr_t)next_handle++;
	made += info->descriptorSetCount;
	return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL stub_free(VkDevice device, VkDescriptorPool pool, uint32_t count,
		const VkDescriptorSet *sets)
{
	(void)device;
	(void)pool;
	(void)sets;
	freed += count;
	return VK_SUCCESS;
}

PFN_vkAllocateDescriptorSets vulkan_symbol_wrapper_vkAllocateDescriptorSets = stub_allocate;
PFN_vkFreeDescriptorSets vulkan_symbol_wrapper_vkFreeDescriptorSets = stub_free;

static u32 rng = 0x9E3779B9u;
static u32 rnd(void)
{
	rng ^= rng << 13;
	rng ^= rng >> 17;
	rng ^= rng << 5;
	return rng;
}

/* (a frame of a screen full of explosions binds some 160) */
#define MOST 192
static TexDescKey keys[MOST];
static VkDescriptorSet sets[MOST];

int main(void)
{
	vk_desc_cache c;
	unsigned long start;
	const vk_desc_entry *table;
	u32 cap, frame, fails = 0;
	u64 serial = 1;

	vk_desc_cache_construct(&c);
	vk_desc_cache_set_layout(&c, (VkDescriptorSetLayout)(uintptr_t)1);
	start = made;
	table = c.table;
	cap = c.cap;
	if (start < MOST)
	{
		printf("FAIL: %lu sets made with the drawer, fewer than %u\n", start, (unsigned)MOST);
		fails++;
	}
	for (frame = 0; frame < MOST; frame++)
	{
		memset(&keys[frame], 0, sizeof(keys[frame]));
		keys[frame].view0 = serial++;
	}
	for (frame = 0; frame < 2000 && !fails; frame++)
	{
		/* this use's textures: up to MOST, some of the last use's, the
		 * rest new (a new texture is a new view serial); the same one
		 * asked for again within the use, as each polygon asks */
		const u32 n = frame % 7 == 0 ? MOST : 1 + rnd() % MOST;
		const u32 keep = rnd() % (n + 1);
		u32 i, j, asks;
		for (i = keep; i < n; i++)
		{
			memset(&keys[i], 0, sizeof(keys[i]));
			keys[i].view0 = serial++;
			keys[i].view1 = rnd() % 3 == 0 ? serial++ : 0;
			keys[i].sampler0 = rnd() % 8;
			keys[i].sampler1 = rnd() % 2;
		}
		for (i = 0; i < n; i++)
			sets[i] = VK_NULL_HANDLE;
		for (asks = 0; asks < 3 * n; asks++)
		{
			VkDescriptorSet s;
			i = asks < n ? asks : rnd() % n;
			s = vk_desc_cache_find(&c, &keys[i]);
			if (s == VK_NULL_HANDLE)
			{
				if (sets[i] != VK_NULL_HANDLE)
				{
					printf("FAIL: frame %u: a set added this use is not found by its key\n", (unsigned)frame);
					fails++;
					break;
				}
				s = vk_desc_cache_add(&c, &keys[i]);
				if (s == VK_NULL_HANDLE)
				{
					printf("FAIL: frame %u: no set\n", (unsigned)frame);
					fails++;
					break;
				}
			}
			else if (sets[i] != VK_NULL_HANDLE && s != sets[i])
			{
				printf("FAIL: frame %u: a key's set changed within a use\n", (unsigned)frame);
				fails++;
				break;
			}
			sets[i] = s;
		}
		/* no set is two keys' within a use */
		for (i = 0; i < n && !fails; i++)
			for (j = i + 1; j < n; j++)
				if (sets[i] == sets[j])
				{
					printf("FAIL: frame %u: one set for two textures\n", (unsigned)frame);
					fails++;
					break;
				}
		/* the next use of the slot: what this one bound is kept, as
		 * it is in its place at the front for the next */
		vk_desc_cache_next_use(&c);
		for (i = 0; i < n && keep < n; i++)
		{
			const u32 to = rnd() % n;
			const TexDescKey k = keys[i];
			keys[i] = keys[to];
			keys[to] = k;
		}
	}
	if (!fails && (made != start || c.table != table || c.cap != cap))
	{
		printf("FAIL: while the frames ran, %lu sets made, the table %s (%u places, %u at the start)\n",
				made - start, c.table != table ? "made again" : "kept", (unsigned)c.cap, (unsigned)cap);
		fails++;
	}
	vk_desc_cache_term(&c);
	if (!fails && freed != made)
	{
		printf("FAIL: %lu sets made, %lu given back\n", made, freed);
		fails++;
	}
	if (fails)
		return 1;
	printf("vk_desc_cache_test: %u frames of up to %u sets, none made while they ran (%lu with the drawer)\n",
			(unsigned)frame, (unsigned)MOST, start);
	return 0;
}
